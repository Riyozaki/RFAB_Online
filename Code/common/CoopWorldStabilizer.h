#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <unordered_map>

#include <encoding/Opcodes.h>

namespace CoopWorldStabilizer
{
    /**
     * Thread-safe registry mapping placed reference FormIDs (`0x00..0xFE`) to their
     * server-authoritative resolved `TESNPC` base FormIDs.
     *
     * Queried inside `HookSpawnActorInWorld` (`TESObjectREFR::UpdateReference3D`) BEFORE
     * Skyrim constructs the actor's 3D `NiNode` and `BShkbAnimationGraph`, ensuring
     * `TESLevCharacter` wildlife/bandit spawns materialize as the exact same variant/species
     * on every client with zero `NiNode` teardown and zero Havok/TBB worker-thread races.
     */
    class AuthoritativePlacedActorRegistry
    {
    public:
        void Record(uint32_t aPlacedRefFormId, uint32_t aAuthoritativeBaseFormId) noexcept
        {
            if (aPlacedRefFormId == 0 || aPlacedRefFormId == 0x14 ||
                (aPlacedRefFormId & 0xFF000000u) == 0xFF000000u ||
                aAuthoritativeBaseFormId == 0 ||
                (aAuthoritativeBaseFormId & 0xFF000000u) == 0xFF000000u)
            {
                return;
            }

            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_baseByPlacedRef.size() > 4096)
                m_baseByPlacedRef.clear();
            m_baseByPlacedRef[aPlacedRefFormId] = aAuthoritativeBaseFormId;
        }

        [[nodiscard]] uint32_t Lookup(uint32_t aPlacedRefFormId) const noexcept
        {
            if (aPlacedRefFormId == 0 || (aPlacedRefFormId & 0xFF000000u) == 0xFF000000u)
                return 0;

            std::lock_guard<std::mutex> lock(m_mutex);
            const auto it = m_baseByPlacedRef.find(aPlacedRefFormId);
            return (it != m_baseByPlacedRef.end()) ? it->second : 0u;
        }

        [[nodiscard]] uint32_t LookupBaseFormId(uint32_t aPlacedRefFormId) const noexcept
        {
            return Lookup(aPlacedRefFormId);
        }

        void Erase(uint32_t aPlacedRefFormId) noexcept
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_baseByPlacedRef.erase(aPlacedRefFormId);
        }

        void Clear() noexcept
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_baseByPlacedRef.clear();
        }

    private:
        mutable std::mutex m_mutex{};
        std::unordered_map<uint32_t, uint32_t> m_baseByPlacedRef{};
    };

    /**
     * Hysteresis tracker for `DiscoveryService::VisitForms()`.
     *
     * Skyrim's `ProcessLists::highActorHandleArray` drops actors the instant they step across
     * the `High <-> Middle-High` AI process boundary (~45-60m), even while the actor remains
     * alive and enabled in an attached loaded cell. Immediately emitting `ActorRemovedEvent`
     * caused both continuous `8433C` server re-assignment storms and `RIP=0x0` teardown crashes
     * when the actor stepped back into `High` 50-150ms later.
     *
     * - Genuine removals (deleted, disabled, or cell detached/unloaded) fire IMMEDIATELY (0ms).
     * - Temporary `High -> Middle-High` demotions and explicit 3D species-rebuild holds retain
     *   discovery membership up to `kDefaultDemotionHoldMs` (`3500ms`).
     */
    class ActorDemotionHoldTracker
    {
    public:
        static constexpr uint64_t kDefaultDemotionHoldMs = 3500ULL;

        void NotifyPresentInHigh(uint32_t aFormId) noexcept
        {
            m_holdUntilMs.erase(aFormId);
        }

        void ArmExplicitHold(uint32_t aFormId, uint64_t aNowMs, uint64_t aDurationMs = kDefaultDemotionHoldMs) noexcept
        {
            if (aFormId == 0)
                return;
            if (m_holdUntilMs.size() > 2048)
                m_holdUntilMs.clear();
            const uint64_t deadline = aNowMs + aDurationMs;
            auto& slot = m_holdUntilMs[aFormId];
            if (deadline > slot)
                slot = deadline;
        }

        [[nodiscard]] bool ShouldRetainMissingFromHigh(
            uint32_t aFormId,
            bool aExistsInAttachedLoadedCell,
            bool aIsDisabledOrDeleted,
            uint64_t aNowMs,
            uint64_t aHoldDurationMs = kDefaultDemotionHoldMs) noexcept
        {
            if (aFormId == 0 || !aExistsInAttachedLoadedCell || aIsDisabledOrDeleted)
            {
                m_holdUntilMs.erase(aFormId);
                return false;
            }

            const auto it = m_holdUntilMs.find(aFormId);
            if (it == m_holdUntilMs.end())
            {
                if (m_holdUntilMs.size() > 2048)
                    m_holdUntilMs.clear();
                m_holdUntilMs[aFormId] = aNowMs + aHoldDurationMs;
                return true;
            }

            if (aNowMs < it->second)
                return true;

            m_holdUntilMs.erase(it);
            return false;
        }

        void Clear() noexcept
        {
            m_holdUntilMs.clear();
        }

    private:
        std::unordered_map<uint32_t, uint64_t> m_holdUntilMs{};
    };

    /**
     * Suppresses redundant non-leader local `0xFF00xxxx` dynamic ambush/wildlife spawns when
     * the Party Leader is co-located in the same interior cell or within 2 exterior cells,
     * while ALWAYS preserving player summons, followers/teammates, players, and solo exploration.
     */
    [[nodiscard]] constexpr bool ShouldSuppressCoLocatedGuestDynamicSpawn(
        bool aIsInParty,
        bool aIsPartyLeader,
        bool aIsTemporaryFormId,
        bool aIsRemoteActor,
        bool aIsPlayerOrClone,
        bool aIsPlayerSummonOrCommanded,
        bool aIsPlayerTeammate,
        bool aIsMount,
        bool aLeaderInSameSpace,
        float aDistToLeaderSq,
        float aCoLocatedRadiusUnits = 8192.0f) noexcept
    {
        if (!aIsInParty || aIsPartyLeader || !aIsTemporaryFormId)
            return false;
        if (aIsRemoteActor || aIsPlayerOrClone || aIsPlayerSummonOrCommanded || aIsPlayerTeammate || aIsMount)
            return false;
        if (!aLeaderInSameSpace)
            return false;
        return aDistToLeaderSq <= (aCoLocatedRadiusUnits * aCoLocatedRadiusUnits);
    }

    /**
     * Evaluates whether a loaded remote placed actor (`0x00..0xFE`) whose 3D already streamed in
     * before `CharacterSpawnRequest` arrived must undergo a protected post-3D species swap
     * (e.g. Wolf -> Mudcrab / Fox) while keeping `DiscoveryService` held across `QueueUpdate()`.
     */
    [[nodiscard]] constexpr bool ShouldForcePost3DSpeciesSwap(
        bool aIsTemporaryActor,
        bool aIsPlayerOrClone,
        bool aHasLocalComponent,
        bool aIsDead,
        bool aIsInCombat,
        uint32_t aCurrentRaceFormId,
        uint32_t aExpectedRaceFormId,
        bool aForceRaceMismatch = false) noexcept
    {
        if (aIsTemporaryActor || aIsPlayerOrClone || aHasLocalComponent || aIsDead || aIsInCombat)
            return false;
        if (aExpectedRaceFormId == 0)
            return false;
        // v3.2.12: a dynamic 0xFF clone is a divergent roll by construction (even a same-race
        // match can hide a different variant) — the caller forces the swap; the gates above
        // (dead / in-combat / owner-side / network temp) still apply unchanged.
        if (aForceRaceMismatch)
            return true;
        if (aCurrentRaceFormId == 0)
            return false;
        return aCurrentRaceFormId != aExpectedRaceFormId;
    }

    /**
     * Suppresses non-leader local `0xFF00xxxx` wild encounter spawns when a party peer is nearby
     * in the same space, while preserving summons, teammates, mounts, network actors, and solo play.
     */
    [[nodiscard]] constexpr bool ShouldSuppressNonLeaderTempWildSpawn(
        bool aIsTemporaryFormId,
        bool aIsLocalPlayer,
        bool aIsInParty,
        bool aIsPartyLeader,
        bool aIsRemoteNetworkCreated,
        bool aIsPlayerSummonOrTeammate,
        bool aIsMount,
        bool aHasNearbyPartyPeer) noexcept
    {
        if (!aIsTemporaryFormId || aIsLocalPlayer || !aIsInParty || aIsPartyLeader)
            return false;
        if (aIsRemoteNetworkCreated || aIsPlayerSummonOrTeammate || aIsMount)
            return false;
        return aHasNearbyPartyPeer;
    }

    /**
     * Preserves `kUseFactions` (`npcTemplate`) and `BGSRefAlias` dynamic quest factions on world NPCs
     * by never calling `RemoveFromAllFactions()` during `Actor::SetFactions` on non-player actors.
     * Remote Player Clones DO clear stale template factions and always receive `PlayerFaction` (`0xDB1`).
     */
    [[nodiscard]] constexpr bool ShouldPreserveExistingNpcFactionsOnSync(
        bool aIsRemotePlayerClone,
        bool aIsLocalPlayer) noexcept
    {
        return !aIsRemotePlayerClone && !aIsLocalPlayer;
    }

    /**
     * Symmetric co-op proximity aggro check for a locally-owned enemy and one specific remote-player target.
     * Hostility must be true for that exact target; do not borrow it from the local owner.
     * Never wakes ethereal/statue actors (`IsGhost`) or scripted scenes. Furniture-seated hostiles
     * DO wake (v3.2.6): hostility + proximity is exactly the vanilla "bandit leaves the seat and
     * fights" trigger — the old furniture block hid chair-locked bandits for entire fights.
     */
    [[nodiscard]] constexpr bool ShouldWakeLocalHostileNpcForPeer(
        bool aNpcIsDead,
        bool aNpcIsInCombat,
        bool aNpcIsPlayerOrClone,
        bool aNpcIsTeammateOrCommanded,
        bool aNpcIsGhost,
        [[maybe_unused]] bool aNpcHasFurniture, // no longer blocks the wake (v3.2.6); kept for call-site stability
        bool aNpcIsInScene,
        bool aNpcIsHostileToTarget,
        bool aPeerIsDeadOrDowned,
        bool aPeerIsSneaking,
        bool aPeerIsGhost,
        float aPlanarDistSq,
        float aAbsDeltaZ,
        float aMaxPlanarRadiusUnits = 570.0f,
        float aMaxVerticalDeltaUnits = 220.0f) noexcept
    {
        if (aNpcIsDead || aNpcIsInCombat || aNpcIsPlayerOrClone || aNpcIsTeammateOrCommanded)
            return false;
        if (aNpcIsGhost || aNpcIsInScene || !aNpcIsHostileToTarget)
            return false;
        if (aPeerIsDeadOrDowned || aPeerIsSneaking || aPeerIsGhost)
            return false;
        if (aAbsDeltaZ > aMaxVerticalDeltaUnits)
            return false;
        return aPlanarDistSq <= (aMaxPlanarRadiusUnits * aMaxPlanarRadiusUnits);
    }

    /**
     * Freezes continuous `ForcePosition` / `SetRotation` / `LoadAnimationVariables` on dead ragdolls
     * so the `TESObjectREFR` loot-activation bounding box stays 1:1 aligned with the local Havok
     * ragdoll mesh and `BShkbAnimationGraph` is never mutated during ragdoll teardown.
     */
    [[nodiscard]] constexpr bool ShouldFreezeCorpseInterpolation(bool aIsDead) noexcept
    {
        return aIsDead;
    }

    /**
     * v3.2.7 - corpse LOOT ACTIVATOR alignment. The freeze above stops remote interpolation from
     * yanking the reference, but the visible Havok ragdoll still settles away from the now-static
     * ref (live interpolation may also have left the ref behind a sprinting actor), so the loot
     * bounding box sits metres from the body (field: loot hitboxes crooked, pixel hunting).
     * While dead, InterpolationSystem throttled-snaps the ref to the visual skeleton; this
     * predicate gates sane, small corrections only.
     */
    [[nodiscard]] constexpr bool ShouldAlignCorpseActivatorToRagdoll(
        bool aIsDeadCorpse, float aRefToVisualDistSq) noexcept
    {
        if (!aIsDeadCorpse)
            return false;
        // > 0.5 u filters the settled/no-op case; < 4000 u rejects teleports and scripted Moves.
        return aRefToVisualDistSq > (0.5f * 0.5f) && aRefToVisualDistSq < (4000.0f * 4000.0f);
    }

    /**
     * Filters `ObjectService` activation packets:
     * 1) Actors/corpses (`aIsActor`) sync loot via `InventoryService` (`ServerId`), never `ObjectService`.
     * 2) Temporary `0xFF00xxxx` forms (`aIsTempFormId`) have no static plugin `ModId` across clients.
     * 3) Load Doors (`aIsTeleportLoadDoor`, `ExtraDataType::Teleport`) teleport their activator to
     *    another cell — broadcasting `Activate` to peers yanked peers into adjacent cells!
     */
    [[nodiscard]] constexpr bool ShouldBroadcastObjectActivation(
        bool aIsActor,
        bool aIsTempFormId,
        bool aIsTeleportLoadDoor) noexcept
    {
        return !aIsActor && !aIsTempFormId && !aIsTeleportLoadDoor;
    }

    [[nodiscard]] constexpr bool ShouldExecuteRemoteObjectActivate(
        bool aIsActor,
        bool aIsTeleportLoadDoor) noexcept
    {
        return !aIsActor && !aIsTeleportLoadDoor;
    }

    /**
     * Skyrim SE `BGSSaveLoadManager::QueueSaveLoadTask` bitmask classifier for Quickload (`F9`).
     * Covers vanilla `0x20` (`kQuickload`), `0x80` (`kLoadMostRecent`), and EngineFixes custom masks
     * (`0xD0000100`, `0xD0000200`) even when no vanilla `Quicksave0_*.ess` exists on disk.
     */
    [[nodiscard]] constexpr bool IsQuickloadTaskMask(uint32_t aTaskMask) noexcept
    {
        if (aTaskMask == 0xD0000100u || aTaskMask == 0xD0000200u)
            return true;
        // Vanilla BGSSaveLoadManager task flags have top nibble 0 (unlike SkyrimSoulsRE 0xF0004000).
        if ((aTaskMask & 0xF0000000u) == 0u && (aTaskMask & (0x20u | 0x80u)) != 0u)
            return true;
        return false;
    }

    [[nodiscard]] constexpr bool ShouldRetryTransientRejectedSave(
        uint32_t aCompletedAttempts,
        uint32_t aMaxAttempts = 8u) noexcept
    {
        return aCompletedAttempts < aMaxAttempts;
    }

    /**
     * Ensures lethal blows dealt on a non-owner client carry a bounded overkill margin past Skyrim's
     * `0.0f` health clamp so 50-250ms of combat health regeneration on the authoritative owner never
     * leaves an enemy alive at `0.5-2.0` HP on one screen while dead on the attacker's screen.
     */
    [[nodiscard]] inline float EnsureLethalOverkillDelta(
        float aClampedActualDelta,
        float aintendedNegativeDelta,
        float aHealthBeforeHit,
        bool aTargetDiedOrReachedZeroHp) noexcept
    {
        if (!std::isfinite(aClampedActualDelta))
            return 0.0f;
        if (!aTargetDiedOrReachedZeroHp || aClampedActualDelta >= 0.0f)
            return aClampedActualDelta;

        const float regenSafetyMargin = std::clamp(aHealthBeforeHit * 0.20f, 6.0f, 35.0f);
        float lethalDelta = aClampedActualDelta - regenSafetyMargin;
        if (std::isfinite(aintendedNegativeDelta) && aintendedNegativeDelta < lethalDelta)
            lethalDelta = aintendedNegativeDelta;
        return lethalDelta;
    }

    /**
     * Reconciles premature local death on a non-owner client (e.g. local physics rockfall/trap)
     * when the authoritative owner reports the NPC is alive with substantial HP outside any recent
     * local player predicted-hit window.
     */
    [[nodiscard]] constexpr bool ShouldResurrectPrematureLocalRemoteDeath(
        bool aIsRemoteNonPlayer,
        bool aLocalIsDead,
        bool aServerIsDead,
        float aAuthoritativeHp,
        uint64_t aNowMs,
        uint64_t aLastLocalPredictedHitMs,
        uint64_t aPredictedHitGraceMs = 3000ULL) noexcept
    {
        if (!aIsRemoteNonPlayer || !aLocalIsDead || aServerIsDead)
            return false;
        if (!(aAuthoritativeHp > 5.0f))
            return false;
        if (aLastLocalPredictedHitMs != 0 && aNowMs >= aLastLocalPredictedHitMs &&
            (aNowMs - aLastLocalPredictedHitMs) < aPredictedHitGraceMs)
        {
            return false;
        }
        return true;
    }
    /**
     * Prevents 100ms exterior cell-border ownership ping-pong (`DC568` Wolf / `105A3C` Rabbit):
     * after a client relinquishes a locally owned actor (`CancelServerAssignment` -> `RequestOwnershipTransfer`),
     * suppress automatic party-leader ownership re-claims on that FormID for `kDefaultCooldownMs` so an actor
     * straddling the 5x5 `uGridsToLoad` seam cannot bounce `Local -> Remote -> Claim -> Drop` 10x/sec.
     */
    class RelinquishClaimCooldownTracker
    {
    public:
        static constexpr uint64_t kDefaultCooldownMs = 3000ULL;

        void RecordRelinquished(uint32_t aFormId, uint64_t aNowMs, uint64_t aCooldownMs = kDefaultCooldownMs) noexcept
        {
            if (aFormId == 0 || aFormId == 0x14)
                return;
            if (m_cooldownUntilMs.size() > 2048)
                m_cooldownUntilMs.clear();
            m_cooldownUntilMs[aFormId] = aNowMs + aCooldownMs;
        }

        [[nodiscard]] bool IsInCooldown(uint32_t aFormId, uint64_t aNowMs) noexcept
        {
            if (aFormId == 0)
                return false;
            const auto it = m_cooldownUntilMs.find(aFormId);
            if (it == m_cooldownUntilMs.end())
                return false;
            if (aNowMs >= it->second)
            {
                m_cooldownUntilMs.erase(it);
                return false;
            }
            return true;
        }

        void Clear() noexcept
        {
            m_cooldownUntilMs.clear();
        }

    private:
        std::unordered_map<uint32_t, uint64_t> m_cooldownUntilMs{};
    };

    /**
     * Pure predicate deciding whether a materialized remote world actor is safe to detached-sanitize
     * (`SendAnimationEvent("attackStop")` + `EvaluatePackage()`) during `DematerializeRemoteView` or
     * `CancelServerAssignment`. Unloading/detached cells or actors without live 3D must NEVER receive
     * `BShkbAnimationGraph` notifications or AI package evaluations while `TES::PurgeExteriorCells` runs.
     */
    [[nodiscard]] constexpr bool CanTouchActorGraphDuringDetach(
        bool aCellAttachedAndLoaded,
        bool aHasNiNode3D,
        bool aIsStillLoading,
        bool aIsDisabled,
        bool aIsDeleted) noexcept
    {
        return aCellAttachedAndLoaded &&
               aHasNiNode3D &&
               !aIsStillLoading &&
               !aIsDisabled &&
               !aIsDeleted;
    }

    /**
     * Maximum number of reliable world-mutating packets buffered in FIFO order while Skyrim's
     * simulation is paused (`Main::freezeTime == true`, e.g. reading RFAB perk trees in `StatsMenu`,
     * viewing `MapMenu`, or pausing in `Journal Menu`).
     */
    inline constexpr size_t kMaxPausedInboundQueueSize = 4096;

    enum class MainLoopUpdateMode : uint8_t
    {
        kSkip = 0,
        kFullSimulationUpdate,
        kPausedNetworkAndSavePump,
    };

    /**
     * Selects how `HookMainLoop` (`WinMain`) should drive client updates on the current frame:
     * - `kSkip`: engine shutting down/resetting, or on `Main Menu` / `Loading Menu`, or world not loaded yet.
     * - `kFullSimulationUpdate`: world simulation is unpaused (`!freezeTime`) and `SkyrimVM` ticked normally.
     * - `kPausedNetworkAndSavePump`: player is in a loaded world (`StatsMenu` RFAB perks, `MapMenu`,
     *   `Journal Menu` ESC, or `Console`), keeping GNS socket heartbeats, connection handshakes, party/chat UI,
     *   and coordinated save/load barriers alive without touching paused 3D actors, Havok, or `Sky`.
     */
    [[nodiscard]] constexpr MainLoopUpdateMode SelectMainLoopUpdateMode(
        bool aQuitGame,
        bool aResetGame,
        bool aFullReset,
        bool aReloadContent,
        bool aMainOrLoadingMenuOpen,
        bool aSimulationUnpaused,
        bool aVmWasActive,
        bool aHasLoadedPlayerWorld) noexcept
    {
        if (aQuitGame || aResetGame || aFullReset || aReloadContent || aMainOrLoadingMenuOpen || !aHasLoadedPlayerWorld)
            return MainLoopUpdateMode::kSkip;

        if (!aSimulationUnpaused)
            return MainLoopUpdateMode::kPausedNetworkAndSavePump;

        if (aVmWasActive)
            return MainLoopUpdateMode::kFullSimulationUpdate;

        return MainLoopUpdateMode::kSkip;
    }

    enum class PausedInboundPacketAction : uint8_t
    {
        kRejectOutOfRange = 0,
        kDropStaleUnreliable,
        kDispatchImmediately,
        kQueueUntilUnpaused,
    };

    /**
     * Classifies inbound server packets received while local Skyrim simulation is paused (`freezeTime == true`):
     * - `kRejectOutOfRange`: corrupted/unknown opcode `>= kServerOpcodeMax`.
     * - `kDropStaleUnreliable`: 30 Hz unreliable movement frames (`kServerReferencesMoveRequest`) that would
     *   otherwise pile up thousands of stale snapshots during multi-minute RFAB `StatsMenu` perk planning.
     * - `kDispatchImmediately`: pure overlay chat and coordinated save/load barrier control messages that have
     *   zero ordering coupling to player join/leave or world entity lifecycles.
     * - `kQueueUntilUnpaused`: ALL other reliable packets (`AuthenticationResponse`, `StringCacheUpdate`,
     *   `NotifyPlayerList`, `NotifyPlayerJoined`, `NotifyPlayerLeft`, `NotifyParty*`, `NotifySpawnData`, etc.)
     *   queued in strict single-stream causal FIFO order so `PlayerJoined` can never overtake `PlayerLeft`
     *   and `ConnectedEvent` never mutates cells/globals while `freezeTime == true`.
     */
    [[nodiscard]] constexpr PausedInboundPacketAction ClassifyPausedInboundPacket(uint32_t aOpcode) noexcept
    {
        if (aOpcode >= static_cast<uint32_t>(kServerOpcodeMax))
            return PausedInboundPacketAction::kRejectOutOfRange;

        switch (static_cast<ServerOpcode>(aOpcode))
        {
        case kServerReferencesMoveRequest:
            return PausedInboundPacketAction::kDropStaleUnreliable;

        case kNotifyChatMessageBroadcast:
        case kNotifyPrepareSave:
        case kNotifyCommitSave:
        case kNotifyExecuteLoad:
            return PausedInboundPacketAction::kDispatchImmediately;

        default:
            return PausedInboundPacketAction::kQueueUntilUnpaused;
        }
    }

    /**
     * Bounds check for `BGSSaveFormBuffer::WriteId`: writing two `uint32_t` VarInts (`modId` + `baseId`)
     * requires up to `5 + 5 = 10` bytes remaining in `[aPosition, aCapacity)`.
     */
    [[nodiscard]] constexpr bool CanWriteFormIdVarIntsToSaveBuffer(
        const void* apBuffer,
        uint32_t aPosition,
        uint32_t aCapacity) noexcept
    {
        return apBuffer != nullptr && aPosition < aCapacity && (aCapacity - aPosition) >= 10u;
    }

    /**
     * `ActorMagicCaster::HookSpellCast` execution policy:
     * Organic AI/input spell casts on remote-owned actors (`aIsRemoteActor && !aIsSpellCastOverridden`)
     * must be suppressed, whereas programmatic remote casts initiated inside `ScopedSpellCastOverride`
     * (`MagicService::OnNotifySpellCast -> CastSpellImmediate`) MUST run `RealSpellCast` so release FX,
     * sound, and concentration channel state initialize properly.
     */
    [[nodiscard]] constexpr bool ShouldAllowHookSpellCastExecution(
        bool aIsRemoteActor,
        bool aIsSpellCastOverridden) noexcept
    {
        return !aIsRemoteActor || aIsSpellCastOverridden;
    }

    [[nodiscard]] constexpr bool ShouldTriggerLocalSpellCastEvent(
        bool aIsLocalActor,
        bool aIsSpellCastOverridden,
        bool aHasResolvedSpell) noexcept
    {
        return aIsLocalActor && !aIsSpellCastOverridden && aHasResolvedSpell;
    }

    /**
     * `SubtitleManager::HookShowSubtitle` sync filter:
     * Only broadcast subtitles spoken by locally owned non-player NPCs while connected — never echo
     * subtitles originating from remote-owned puppets (`aIsRemoteActor == true`) or local/remote players.
     */
    [[nodiscard]] constexpr bool ShouldTriggerSubtitleSync(
        bool aWorldReadyAndConnected,
        bool aHasActorAndExtension,
        bool aIsRemoteActor,
        bool aIsPlayerActor) noexcept
    {
        return aWorldReadyAndConnected && aHasActorAndExtension && !aIsRemoteActor && !aIsPlayerActor;
    }

    /**
     * Gate for `Actor::ReassertEquippedWeapon` (v3.2.8). A mid-fight ownership grant skips
     * `EvaluatePackage()` on purpose (v3.2.7: re-running packages cancels the attack run-up), and that
     * also stopped the equipment the actor arrived with from ever being applied on the new owner: the
     * NPC keeps a valid combat target and walks, but no CombatAction is produced — the hands-down
     * bandit of the 06.12 field log (npc 36CE1: "reported equip 13984 (type 41) count 0", then a bare
     * unequip and no attack for the rest of the fight; 7 of 103 actors ended unarmed).
     *
     * Never refresh on the local player, on a corpse, or for an actor that is not engaged; never while a
     * swing is in flight (`aInMidSwing` = meleeAttackState, ActorState::flags1 bits 28..31 — a re-equip
     * cancels it, which is the v3.2.6 regression this whole path is built around). An empty right hand is
     * always repaired (the outfit path now restores the weapon too). The "draw flag is set but this client
     * never armed the actor" repair is opt-in per call site (`aAllowDrawFlagRefresh`): the ownership grant
     * fires once, while the 750 ms aggro scan must not keep poking healthy fighters.
     */
    [[nodiscard]] constexpr bool ShouldReassertNpcWeaponAfterGrant(
        bool aIsLocalPlayerForm,
        bool aIsDead,
        bool aIsEngagedInCombat,
        bool aInMidSwing,
        bool aHasRightHandWeapon,
        bool aWeaponStateMarkedDrawn,
        bool aAllowDrawFlagRefresh) noexcept
    {
        if (aIsLocalPlayerForm || aIsDead || !aIsEngagedInCombat)
            return false;
        if (aInMidSwing)
            return false;
        if (!aHasRightHandWeapon)
            return true;
        return aAllowDrawFlagRefresh && aWeaponStateMarkedDrawn;
    }

    /**
     * v3.2.9 — slot index convention, copied from `Actor::GetEquippedWeapon` (Actor.cpp:651):
     * slot 0 is `middleProcess->leftEquippedObject`, slot 1 is `rightEquippedObject`. The 06.12 logs
     * showed the naked-check restore in InventoryService reading them the other way round, so a
     * sword+shield bandit came back with the shield in the right hand and a two-hander came back in
     * the LEFT slot — which cannot swing. Melee weapons, bows and staves therefore always go to the
     * right hand; only a shield (a light-armour/armour item occupying the left slot) may sit on the left.
     */
    [[nodiscard]] constexpr uint32_t PreferredWeaponSlotIndex(bool aIsShield) noexcept
    {
        return aIsShield ? 0u : 1u;
    }

    /**
     * v3.2.9 — equip counts. 254 of 341 weapon equips in the 06.12 logs carried `count 0`: the *form* is
     * placed in the slot but the container never holds an instance, so the engine has nothing to swing
     * with — and `equipitem <same id>` from the console does nothing, while any other weapon works
     * immediately (it brings a real instance with it). Non-positive counts are replaced by exactly one
     * instance, never by the requested amount (a queue-equip of 5 arrows is not 5 swords).
     */
    [[nodiscard]] constexpr int NormalizedEquipCount(int aRequestedCount) noexcept
    {
        return aRequestedCount > 0 ? aRequestedCount : 1;
    }

    /**
     * v3.2.9 — a weapon form that is worn but has no instance in the container needs repair (EquipManager
     * hook writes the instance back). `aContainerCount` is the matching entry of ExtraContainerChanges,
     * 0 when the weapon is absent from the inventory.
     */
    [[nodiscard]] constexpr bool NeedsWeaponInstanceRepair(
        bool aIsWeaponForm,
        bool aIsLocalActor,
        int aContainerCount) noexcept
    {
        return aIsWeaponForm && aIsLocalActor && aContainerCount <= 0;
    }

    // ---- v3.2.12 apply-chain guards ----

    /** Pre-3D template-swap skip: an already-static base is a no-op; a dynamic 0xFF clone whose
     *  template merely resolves to the expected static must still be swapped — the clone carries
     *  its own independent roll (the 07.12 field divergences: DC561 sabrecat vs bear, 847B5
     *  sabrecat vs "flying troll"). */
    [[nodiscard]] constexpr bool ShouldSkipPre3DTemplateSwap(
        bool aBaseIsTemporary,
        bool aBaseMatchesExpected,
        bool aResolvedMatchesExpected) noexcept
    {
        return aBaseMatchesExpected || (!aBaseIsTemporary && aResolvedMatchesExpected);
    }

    /** Second-tier unequip guard window: the 1 s fresh window does not cover the 6-9 s
     *  sword <-> shield / mace <-> crossbow reversal cycle measured in the 07.12 field log.
     *  An item received within this window may not be engine-stripped by a local NPC; RFAB
     *  scoped paths bypass the hook branch entirely (override checks upstream). */
    static constexpr uint64_t kSwapGuardUnequipWindowMs = 10000;

    [[nodiscard]] constexpr bool WithinSwapGuardUnequipWindow(uint64_t aNowMs, uint64_t aEquippedAtMs) noexcept
    {
        return aNowMs >= aEquippedAtMs && (aNowMs - aEquippedAtMs) <= kSwapGuardUnequipWindowMs;
    }

    /** True when any coordinate is non-zero — a (0,0,0) transform means "unknown". */
    [[nodiscard]] constexpr bool HasNonZeroPosition(float aX, float aY, float aZ) noexcept
    {
        return aX != 0.f || aY != 0.f || aZ != 0.f;
    }
} // namespace CoopWorldStabilizer
