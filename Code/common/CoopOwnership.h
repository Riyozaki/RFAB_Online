#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace CoopOwnership
{
struct PolicyConfig
{
    // Minimum hold window before another peer can voluntarily claim a calm world actor.
    // Forced handoffs occur ONLY when the current owner disconnects or leaves cell/grid range.
    // Simulation Authority != Combat Target: a player entering bleedout/downed state while still
    // connected and in range keeps full simulation continuity for active encounters and bosses.
    uint64_t MinVoluntaryHoldMs{1500};
};

enum class ClaimDecision : uint8_t
{
    kAccept = 0,
    kAlreadyOwner = 1,
    kRejectPlayerAvatar = 2,
    kRejectSummonPinned = 3,
    kRejectChallengerDowned = 4,
    kRejectHoldWindowActive = 5,
    kRejectOwnerActiveInCombatOrNonLeader = 6
};

inline ClaimDecision EvaluateVoluntaryClaim(
    uint32_t aCurrentOwnerPlayerId,
    uint32_t aChallengerPlayerId,
    uint64_t aLastChangedAtMs,
    uint64_t aNowMs,
    bool aIsPlayerAvatar,
    bool aIsPlayerSummon,
    bool aCurrentOwnerValidAndInRange,
    bool aCurrentOwnerDowned,
    bool aChallengerDowned,
    const PolicyConfig& acConfig = {},
    bool aChallengerIsCalmPartyLeader = false) noexcept
{
    (void)aCurrentOwnerDowned;

    if (aIsPlayerAvatar)
        return ClaimDecision::kRejectPlayerAvatar;

    if (aIsPlayerSummon)
        return ClaimDecision::kRejectSummonPinned;

    if (aChallengerPlayerId != 0 && aCurrentOwnerPlayerId == aChallengerPlayerId)
        return ClaimDecision::kAlreadyOwner;

    // Never hand simulation of an actor away from a connected, in-range owner to a downed challenger.
    if (aChallengerDowned && aCurrentOwnerPlayerId != 0 && aCurrentOwnerValidAndInRange)
        return ClaimDecision::kRejectChallengerDowned;

    // v3.2.10 — "Sticky Host Cell Authority" is GONE. Field evidence (07.12 logs): with it enabled the
    // party leader stole a live, in-range guest's bandit on cell entry ("received local actor 36CE2" on
    // BOTH clients), each client simulated its own copy and the second one ended up with a weapon-sheathed
    // NPC that never swung. Ownership is simulation authority, not a privilege of the party leader.
    // Ownership now only moves when the current owner is gone (disconnected / out of range) or hands it
    // over explicitly; the hold window stays as the anti-flap floor for orphaned actors.
    (void)aChallengerIsCalmPartyLeader;

    if (aCurrentOwnerPlayerId != 0 && aCurrentOwnerValidAndInRange)
    {
        // Live, connected, in-range owner: only the hold window decides, and after it ownership still
        // stays (a calm actor is NOT up for grabs). Use EvaluateStickyOwnerClaim for that decision.
        if (aNowMs >= aLastChangedAtMs && (aNowMs - aLastChangedAtMs) < acConfig.MinVoluntaryHoldMs)
            return ClaimDecision::kRejectHoldWindowActive;
        return ClaimDecision::kRejectOwnerActiveInCombatOrNonLeader;
    }

    return ClaimDecision::kAccept;
}

/**
 * v3.2.10 — deterministic ownership of a world actor (the "two owners" fix).
 *
 * Simulation authority for an actor must be unique at every instant. The only legitimate reasons to move
 * it are:
 *   - the current owner disconnected;
 *   - the current owner is out of range of the actor (by REPLICATED coordinates, not a stale cell cache);
 *   - the current actor is mid-combat and the challenger is not taking over a corpse.
 *
 * Party leadership is deliberately NOT a reason: it is social authority, not simulation authority. Using
 * it as one produced the 07.12 defect where a live guest-owned bandit was reassigned to the host on cell
 * entry, leaving two simulators and one weapon-sheathed NPC.
 *
 * @param aCurrentOwnerPlayerId      0 when the actor is unowned (orphan).
 * @param aChallengerPlayerId        0 for server-initiated adoption.
 * @param aCurrentOwnerConnected     the owner still has a live connection.
 * @param aCurrentOwnerInRange       owner is within the actor's replicated range.
 * @param aCurrentOwnerInCombat      the actor is in combat on the owner's side (never steal a live fight).
 * @param aChallengerDowned          a downed player may not take over simulation.
 * @param aExplicitOwnerHandoff      the current owner sent RequestOwnershipTransfer for this actor.
 */
struct StickyOwnerInput
{
    uint32_t CurrentOwnerPlayerId{0};
    uint32_t ChallengerPlayerId{0};
    bool CurrentOwnerConnected{false};
    bool CurrentOwnerInRange{false};
    bool CurrentOwnerInCombat{false};
    bool ChallengerDowned{false};
    bool ExplicitOwnerHandoff{false};
    bool IsMount{false};
    bool IsPlayerAvatar{false};
    bool IsPlayerSummon{false};
};

[[nodiscard]] constexpr ClaimDecision EvaluateStickyOwnerClaim(
    const StickyOwnerInput& acInput) noexcept
{
    // Player avatars and summons are pinned to their player for the whole session.
    if (acInput.IsPlayerAvatar)
        return ClaimDecision::kRejectPlayerAvatar;
    if (acInput.IsPlayerSummon)
        return ClaimDecision::kRejectSummonPinned;

    // Already ours: idempotent refresh, never a second handoff.
    if (acInput.ChallengerPlayerId != 0 && acInput.CurrentOwnerPlayerId == acInput.ChallengerPlayerId)
        return ClaimDecision::kAlreadyOwner;

    if (acInput.ChallengerDowned)
        return ClaimDecision::kRejectChallengerDowned;

    // Orphan (nobody owns it, or the owner object is gone): first connected challenger adopts it.
    if (acInput.CurrentOwnerPlayerId == 0)
        return ClaimDecision::kAccept;

    // Owner explicitly handed it over (unload/unassign): accept unconditionally.
    if (acInput.ExplicitOwnerHandoff)
        return ClaimDecision::kAccept;

    // Owner still connected and in range: the fight belongs to them. This is the branch that used to be
    // bypassed for the party leader, which is exactly what produced two simulators.
    if (acInput.CurrentOwnerConnected && acInput.CurrentOwnerInRange)
    {
        if (acInput.CurrentOwnerInCombat && !acInput.IsMount)
            return ClaimDecision::kRejectOwnerActiveInCombatOrNonLeader;
        return ClaimDecision::kRejectOwnerActiveInCombatOrNonLeader;
    }

    // Owner disconnected or left the area: transfer, including mounts.
    return ClaimDecision::kAccept;
}

// Validates voluntary handoff (RequestOwnershipTransfer) sent when a client unloads an actor.
// Rejects stale packets sent by a former owner after ownership already moved to another peer
// (prevents TiltedEvolution-rwf bug where a late RequestOwnershipTransfer wiped InvalidOwners and deleted live bosses).
inline bool ValidateHandoffFromOwner(
    uint32_t aAuthoritativeOwnerPlayerId,
    uint64_t aAuthoritativeEpoch,
    uint32_t aSenderPlayerId,
    uint64_t aPacketEpoch) noexcept
{
    if (aSenderPlayerId == 0 || aAuthoritativeOwnerPlayerId != aSenderPlayerId)
        return false;

    if (aPacketEpoch != 0 && aPacketEpoch != aAuthoritativeEpoch)
        return false;

    return true;
}

// Monotonic death & authoritative damage guard on ownership claim:
// 1. A dead actor on the server must NEVER be resurrected by a new owner's stale local snapshot.
// 2. If the server already tracks wounded health > 0 and < claimedHealth on a live actor, preserve the server's wounded HP
//    so a party leader walking into a boss room never heals a half-dead boss back to full HP.
inline void ReconcileClaimedState(
    bool aServerIsDead,
    float aServerCurrentHealth,
    bool aHasAuthoritativeHealth,
    bool& aInOutClaimedIsDead,
    float& aInOutClaimedHealth) noexcept
{
    if (aServerIsDead)
    {
        aInOutClaimedIsDead = true;
        aInOutClaimedHealth = 0.0f;
        return;
    }

    if (aHasAuthoritativeHealth && !aInOutClaimedIsDead && aServerCurrentHealth > 0.0f && aServerCurrentHealth < aInOutClaimedHealth)
    {
        aInOutClaimedHealth = aServerCurrentHealth;
    }
}

// Ratio- and RFAB-armor-aware ownership health reconciliation:
// - If the server shows the actor is dead -> enforce dead (0 HP).
// - If the server shows the actor was UNWOUNDED (Current >= Max - 0.5f) and the claiming peer reports
//   higher Max & Current HP (e.g. RFAB OnLoad script finished equipping Fortify-Health guard armor or
//   HealthMultiplier scaled max HP), preserve the claimer's full HP instead of clamping down to pre-armor base HP!
// - If the server shows genuine combat damage (Current < Max - 0.5f), preserve the wounded health ratio
//   against effectiveMax while strictly keeping living actors at >= 1.0f HP.
inline void ReconcileClaimedStateWithMax(
    bool aServerIsDead,
    float aServerCurrentHealth,
    float aServerMaxHealth,
    bool aHasAuthoritativeHealth,
    bool& aInOutClaimedIsDead,
    float& aInOutClaimedHealth,
    float& aInOutClaimedMaxHealth) noexcept
{
    if (aServerIsDead)
    {
        aInOutClaimedIsDead = true;
        aInOutClaimedHealth = 0.0f;
        return;
    }

    if (!aHasAuthoritativeHealth || aInOutClaimedIsDead || aServerCurrentHealth <= 0.0f)
        return;

    if (aServerMaxHealth > 0.0f)
    {
        const bool serverUnwounded = (aServerCurrentHealth >= aServerMaxHealth - 0.5f);
        if (serverUnwounded && aInOutClaimedMaxHealth >= aServerMaxHealth && aInOutClaimedHealth >= aInOutClaimedMaxHealth - 0.5f)
        {
            return;
        }

        const float effectiveMax = std::max(aServerMaxHealth, aInOutClaimedMaxHealth);
        aInOutClaimedMaxHealth = effectiveMax;

        const float ratio = std::clamp(aServerCurrentHealth / aServerMaxHealth, 0.0f, 1.0f);
        const float targetWoundedHp = std::max(1.0f, ratio * effectiveMax);
        if (targetWoundedHp < aInOutClaimedHealth)
            aInOutClaimedHealth = targetWoundedHp;
    }
    else if (aServerCurrentHealth < aInOutClaimedHealth)
    {
        aInOutClaimedHealth = std::max(1.0f, aServerCurrentHealth);
    }

    if (aInOutClaimedHealth <= 0.0f)
        aInOutClaimedHealth = 1.0f;
}

struct SafeHealthStepPlan
{
    bool AdjustDamageBeforePermanent{false};
    float DamageModeTarget{0.0f};
    float PermanentModeTarget{0.0f};
};

// Computes the exact non-lethal two-step ForceActorValue(PERMANENT / DAMAGE) sequence so scaling down
// MaxHealth (or applying pre-armor snapshots) NEVER transiently drives GetActorValue(kHealth) <= 0 on a live actor.
[[nodiscard]] inline SafeHealthStepPlan ComputeSafeHealthStepPlan(
    float aCurrentPermanentMax,
    float aDesiredPermanentMax,
    float aDesiredCurrentHealth,
    bool aKeepActorAlive) noexcept
{
    SafeHealthStepPlan plan{};
    const float safeDesiredMax = (std::isfinite(aDesiredPermanentMax) && aDesiredPermanentMax > 0.0f)
        ? aDesiredPermanentMax
        : std::max(1.0f, aCurrentPermanentMax);
    float safeDesiredHealth = std::isfinite(aDesiredCurrentHealth) ? aDesiredCurrentHealth : safeDesiredMax;
    if (aKeepActorAlive && safeDesiredHealth < 1.0f)
        safeDesiredHealth = 1.0f;

    plan.PermanentModeTarget = safeDesiredMax;
    if (safeDesiredMax >= aCurrentPermanentMax)
    {
        plan.AdjustDamageBeforePermanent = false;
        plan.DamageModeTarget = safeDesiredHealth;
    }
    else
    {
        plan.AdjustDamageBeforePermanent = true;
        plan.DamageModeTarget = aCurrentPermanentMax + (safeDesiredHealth - safeDesiredMax);
    }
    return plan;
}

[[nodiscard]] inline bool IsValidHandoffCoordinates(float aPosX, float aPosY, float aPosZ) noexcept
{
    if (!std::isfinite(aPosX) || !std::isfinite(aPosY) || !std::isfinite(aPosZ))
        return false;
    return std::fabs(aPosX) < 4000000.0f && std::fabs(aPosY) < 4000000.0f && std::fabs(aPosZ) < 4000000.0f;
}

// Rejects bogus (0, 0, 0) coordinates sent when an already-unloaded actor form is cancelled,
// preventing exterior persistent/city NPCs from being warped to world origin (0, 0, 0) and falling to death.
[[nodiscard]] inline bool IsValidHandoffCoordinates(
    bool aHasWorldOrCell,
    bool aIsExterior,
    float aPosX,
    float aPosY,
    float aPosZ,
    bool aHasPriorServerPos,
    float aPriorX,
    float aPriorY,
    float aPriorZ) noexcept
{
    if (!aHasWorldOrCell)
        return false;
    if (!std::isfinite(aPosX) || !std::isfinite(aPosY) || !std::isfinite(aPosZ))
        return false;

    const bool isExactOrigin = (std::fabs(aPosX) < 0.01f && std::fabs(aPosY) < 0.01f && std::fabs(aPosZ) < 0.01f);
    if (isExactOrigin && aIsExterior && aHasPriorServerPos)
    {
        const float dx = aPriorX - aPosX;
        const float dy = aPriorY - aPosY;
        const float dz = aPriorZ - aPosZ;
        if ((dx * dx + dy * dy + dz * dz) > (2048.0f * 2048.0f))
            return false;
    }

    return true;
}

// Client-side per-actor monotonic epoch tracker preventing out-of-order Grant/Relinquish packets
// from leaving TWO simultaneous owners or ZERO owners on the wire.
class ClientEpochTracker
{
public:
    bool AcceptGrant(uint32_t aServerId, uint64_t aEpoch) noexcept
    {
        if (aEpoch == 0)
            return true;

        auto& known = m_knownEpochs[aServerId];
        if (aEpoch < known)
            return false;

        known = aEpoch;
        return true;
    }

    bool AcceptRelinquish(uint32_t aServerId, uint64_t aEpoch) noexcept
    {
        if (aEpoch == 0)
            return true;

        auto& known = m_knownEpochs[aServerId];
        if (aEpoch < known)
            return false;

        known = aEpoch;
        return true;
    }

    [[nodiscard]] uint64_t GetEpoch(uint32_t aServerId) const noexcept
    {
        const auto it = m_knownEpochs.find(aServerId);
        return it != m_knownEpochs.end() ? it->second : 0;
    }

    void Forget(uint32_t aServerId) noexcept { m_knownEpochs.erase(aServerId); }
    void Clear() noexcept { m_knownEpochs.clear(); }

private:
    std::unordered_map<uint32_t, uint64_t> m_knownEpochs;
};
} // namespace CoopOwnership
