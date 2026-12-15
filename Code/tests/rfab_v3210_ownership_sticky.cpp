// v3.2.10 — deterministic world-actor ownership ("sticky owner").
//
// Field evidence (07.12, host + guest logs of the same session):
//   [host] received local actor, form id: 36CE2
//   [guest] received local actor, form id: 36CE2      <- same form, same seconds
//   [guest] relinquished control of actor 36CE2 ...
//   [guest] DrawSync remote id 200041 applied drawn=true   <- flag applied, hands empty
// With the old "Sticky Host Cell Authority" the party leader could take a live, in-range guest's actor on
// cell entry, so both clients simulated it and the demoted one kept a weapon it had instanced itself.
// Ownership is simulation authority: it moves only on disconnect, out-of-range, or an explicit handoff.

#include <catch2/catch.hpp>

#include <CoopOwnership.h>

using CoopOwnership::ClaimDecision;
using CoopOwnership::EvaluateStickyOwnerClaim;
using CoopOwnership::StickyOwnerInput;

namespace
{
StickyOwnerInput LiveInRange()
{
    StickyOwnerInput in{};
    in.CurrentOwnerPlayerId = 2;
    in.ChallengerPlayerId = 1; // the party leader
    in.CurrentOwnerConnected = true;
    in.CurrentOwnerInRange = true;
    return in;
}
} // namespace

TEST_CASE("v3210: a live, in-range owner keeps the actor even against the party leader", "[rfab][ownership][v3210]")
{
    // The exact 07.12 scenario: guest loaded the cell first, host walks in and claims.
    CHECK(EvaluateStickyOwnerClaim(LiveInRange()) == ClaimDecision::kRejectOwnerActiveInCombatOrNonLeader);

    auto inCombat = LiveInRange();
    inCombat.CurrentOwnerInCombat = true;
    CHECK(EvaluateStickyOwnerClaim(inCombat) == ClaimDecision::kRejectOwnerActiveInCombatOrNonLeader);
}

TEST_CASE("v3210: ownership moves only on disconnect, out-of-range or explicit handoff", "[rfab][ownership][v3210]")
{
    auto disconnected = LiveInRange();
    disconnected.CurrentOwnerConnected = false;
    disconnected.CurrentOwnerInRange = false;
    CHECK(EvaluateStickyOwnerClaim(disconnected) == ClaimDecision::kAccept);

    auto outOfRange = LiveInRange();
    outOfRange.CurrentOwnerInRange = false;
    CHECK(EvaluateStickyOwnerClaim(outOfRange) == ClaimDecision::kAccept);

    auto handedOver = LiveInRange();
    handedOver.ExplicitOwnerHandoff = true;
    CHECK(EvaluateStickyOwnerClaim(handedOver) == ClaimDecision::kAccept);

    // Orphan actor: first connected challenger adopts it.
    StickyOwnerInput orphan{};
    orphan.ChallengerPlayerId = 1;
    CHECK(EvaluateStickyOwnerClaim(orphan) == ClaimDecision::kAccept);
}

TEST_CASE("v3210: pinned actors, downed challengers and repeat claims never churn", "[rfab][ownership][v3210]")
{
    auto avatar = LiveInRange();
    avatar.IsPlayerAvatar = true;
    CHECK(EvaluateStickyOwnerClaim(avatar) == ClaimDecision::kRejectPlayerAvatar);

    auto summon = LiveInRange();
    summon.IsPlayerSummon = true;
    CHECK(EvaluateStickyOwnerClaim(summon) == ClaimDecision::kRejectSummonPinned);

    auto downed = LiveInRange();
    downed.ChallengerDowned = true;
    CHECK(EvaluateStickyOwnerClaim(downed) == ClaimDecision::kRejectChallengerDowned);

    // The same player asking again is an idempotent refresh, not a transfer (no epoch bump, no re-sanitize).
    auto same = LiveInRange();
    same.ChallengerPlayerId = same.CurrentOwnerPlayerId;
    CHECK(EvaluateStickyOwnerClaim(same) == ClaimDecision::kAlreadyOwner);
}

TEST_CASE("v3210: a mount abandoned by its owner is still adoptable", "[rfab][ownership][v3210]")
{
    auto mount = LiveInRange();
    mount.IsMount = true;
    mount.CurrentOwnerConnected = false;
    mount.CurrentOwnerInRange = false;
    CHECK(EvaluateStickyOwnerClaim(mount) == ClaimDecision::kAccept);
}
