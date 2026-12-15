#pragma once

#include <cstdint>

namespace RfabCombatPolicy
{
    enum class ActorKind : uint8_t
    {
        HumanPlayer,
        PlayerSummon,
        OrdinaryNpc,
    };

    // Summon identity takes precedence over a stale or overly broad player marker. The local
    // PlayerCharacter form ID remains authoritative for the one actual human on this client.
    [[nodiscard]] constexpr ActorKind ClassifyActor(
        bool aIsLocalPlayer,
        bool aExtensionMarksPlayer,
        bool aIsPlayerSummon,
        bool aIsCommandedByPlayer) noexcept
    {
        if (aIsLocalPlayer)
            return ActorKind::HumanPlayer;
        if (aIsPlayerSummon || aIsCommandedByPlayer)
            return ActorKind::PlayerSummon;
        if (aExtensionMarksPlayer)
            return ActorKind::HumanPlayer;
        return ActorKind::OrdinaryNpc;
    }

    [[nodiscard]] constexpr bool IsHumanPartyPeer(
        ActorKind aKind,
        bool aHasPlayerComponent,
        uint32_t aPlayerId,
        bool aIsPartyMember) noexcept
    {
        return aKind == ActorKind::HumanPlayer && aHasPlayerComponent && aPlayerId != 0 && aIsPartyMember;
    }

    [[nodiscard]] constexpr bool IsStandingTargetKind(ActorKind aKind) noexcept
    {
        return aKind == ActorKind::HumanPlayer || aKind == ActorKind::PlayerSummon;
    }

    struct TargetChoice
    {
        uint32_t FormId{0};
        uint32_t HandleBits{0};
        float DistanceSquared{0.0f};
        bool Valid{false};
    };

    // Called only after resolving the candidate actor. `aIsHostileToTarget` must describe the
    // NPC's relationship to this exact candidate, never a different party member.
    [[nodiscard]] constexpr bool ConsiderStandingTarget(
        TargetChoice& aBest,
        ActorKind aKind,
        uint32_t aFormId,
        uint32_t aHandleBits,
        float aDistanceSquared,
        bool aIsStanding,
        bool aIsHostileToTarget,
        float aMaxDistanceSquared) noexcept
    {
        if (!IsStandingTargetKind(aKind) || aFormId == 0 || !aIsStanding || !aIsHostileToTarget ||
            !(aDistanceSquared < aMaxDistanceSquared))
        {
            return false;
        }
        if (aBest.Valid && !(aDistanceSquared < aBest.DistanceSquared))
            return false;

        aBest.FormId = aFormId;
        aBest.HandleBits = aHandleBits;
        aBest.DistanceSquared = aDistanceSquared;
        aBest.Valid = true;
        return true;
    }
} // namespace RfabCombatPolicy
