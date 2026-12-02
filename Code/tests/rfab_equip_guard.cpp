// Behaviour of the unequip loop breaker (Code/common/CoopEquipGuard.h).
//
// The 4.x line froze on 15.11 when the engine retried an unequip hundreds of thousands of times in a row (a carriage ride, 262144 queued
// equipment events in 0.4 s). The cases pin what the hook still does for the first calls of a burst, and that a burst can neither go on
// refusing nor go on reporting.
//
// Evaluate(actor, item, now, refuse, report): an actor of another player is (refuse = true, report = false), a local actor is
// (refuse = false, report = true), a call under one of the mod's own overrides is (false, false).

#include <catch2/catch.hpp>

#include <CoopEquipGuard.h>

#include <cstdint>

using namespace CoopEquipGuard;

namespace
{
constexpr uint32_t kActor = 0x000B6FEC;
constexpr uint32_t kOtherActor = 0x0001A692;
constexpr uint32_t kItem = 0x00013986;
constexpr uint32_t kOtherItem = 0x0001397D;
} // namespace

TEST_CASE("Equip guard: the first calls of a burst behave as the hook did without the guard", "[rfab][equip]")
{
    UnequipRetryGuard guard;

    // An actor of another player: refused, never reported
    for (uint32_t i = 1; i <= UnequipRetryGuard::kNormalAttempts; ++i)
    {
        const auto decision = guard.Evaluate(kActor, kItem, 1000 + i, true, false);
        CHECK_FALSE(decision.AllowEngineCall);
        CHECK_FALSE(decision.EmitNetworkEvent);
        CHECK_FALSE(decision.LoopBroken);
    }

    // A local actor: goes through and is reported
    guard.Reset();
    for (uint32_t i = 1; i <= UnequipRetryGuard::kNormalAttempts; ++i)
    {
        const auto decision = guard.Evaluate(kActor, kItem, 2000 + i, false, true);
        CHECK(decision.AllowEngineCall);
        CHECK(decision.EmitNetworkEvent);
        CHECK_FALSE(decision.LoopBroken);
    }
}

TEST_CASE("Equip guard: a refused unequip is let through once the engine keeps asking", "[rfab][equip]")
{
    UnequipRetryGuard guard;

    for (uint32_t i = 0; i < UnequipRetryGuard::kNormalAttempts; ++i)
        REQUIRE_FALSE(guard.Evaluate(kActor, kItem, 1000 + i, true, false).AllowEngineCall);

    // The call after the normal ones: the real unequip runs, so ExtraWorn goes away and the engine's loop ends
    const auto broken = guard.Evaluate(kActor, kItem, 1002, true, false);
    CHECK(broken.AllowEngineCall);
    CHECK_FALSE(broken.EmitNetworkEvent);
    CHECK(broken.LoopBroken);

    // The rest of the burst stays quiet: no second log line, still no event for an actor of another player
    const auto after = guard.Evaluate(kActor, kItem, 1003, true, false);
    CHECK(after.AllowEngineCall);
    CHECK_FALSE(after.EmitNetworkEvent);
    CHECK_FALSE(after.LoopBroken);
}

TEST_CASE("Equip guard: a local actor stops reporting after the second call of a burst", "[rfab][equip]")
{
    UnequipRetryGuard guard;

    CHECK(guard.Evaluate(kActor, kItem, 2000, false, true).EmitNetworkEvent);
    CHECK(guard.Evaluate(kActor, kItem, 2000, false, true).EmitNetworkEvent);

    const auto third = guard.Evaluate(kActor, kItem, 2001, false, true);
    CHECK(third.AllowEngineCall);
    CHECK_FALSE(third.EmitNetworkEvent);
    CHECK(third.LoopBroken);

    const auto fourth = guard.Evaluate(kActor, kItem, 2001, false, true);
    CHECK(fourth.AllowEngineCall);
    CHECK_FALSE(fourth.EmitNetworkEvent);
    CHECK_FALSE(fourth.LoopBroken);
}

TEST_CASE("Equip guard: another actor, another item or a pause starts a new burst", "[rfab][equip]")
{
    UnequipRetryGuard guard;

    for (uint32_t i = 0; i < 5; ++i)
        (void)guard.Evaluate(kActor, kItem, 1000 + i, true, false);
    REQUIRE(guard.Attempts() == 5);

    // Another item, another actor: counted from one again, so the normal rule applies
    CHECK_FALSE(guard.Evaluate(kActor, kOtherItem, 1005, true, false).AllowEngineCall);
    REQUIRE(guard.Attempts() == 1);
    CHECK_FALSE(guard.Evaluate(kOtherActor, kOtherItem, 1005, true, false).AllowEngineCall);
    REQUIRE(guard.Attempts() == 1);

    // The window is measured from the previous call: exactly the window apart is still the same burst, one millisecond more is not
    UnequipRetryGuard timed;
    (void)timed.Evaluate(kActor, kItem, 1000, true, false);
    (void)timed.Evaluate(kActor, kItem, 1000 + UnequipRetryGuard::kBurstWindowMs, true, false);
    REQUIRE(timed.Attempts() == 2);
    (void)timed.Evaluate(kActor, kItem, 1000 + 2 * UnequipRetryGuard::kBurstWindowMs + 1, true, false);
    REQUIRE(timed.Attempts() == 1);

    // A slow retry (200 ms apart) is still a burst: the window follows the last call, not the first
    UnequipRetryGuard slow;
    for (uint32_t i = 0; i < 4; ++i)
        (void)slow.Evaluate(kActor, kItem, 1000 + 200 * i, true, false);
    CHECK(slow.Attempts() == 4);
}

TEST_CASE("Equip guard: an equip in between ends the burst", "[rfab][equip]")
{
    UnequipRetryGuard guard;

    // Equipped and unequipped in turns, faster than a person can: every unequip is the first of its burst and is reported
    for (uint32_t i = 0; i < 6; ++i)
    {
        guard.NoteEquip();
        const auto decision = guard.Evaluate(kActor, kItem, 3000 + i, false, true);
        CHECK(decision.AllowEngineCall);
        CHECK(decision.EmitNetworkEvent);
        CHECK_FALSE(decision.LoopBroken);
    }
}

TEST_CASE("Equip guard: a call that would be neither refused nor reported is not logged", "[rfab][equip]")
{
    // An unequip the mod does itself, under an override: allowed, no event, so there is nothing to break and nothing to say
    UnequipRetryGuard guard;
    for (uint32_t i = 0; i < 10; ++i)
    {
        const auto decision = guard.Evaluate(kActor, kItem, 4000 + i, false, false);
        CHECK(decision.AllowEngineCall);
        CHECK_FALSE(decision.EmitNetworkEvent);
        CHECK_FALSE(decision.LoopBroken);
    }
}

TEST_CASE("Equip guard: a million calls in a row refuse twice or report twice, and are logged once", "[rfab][equip]")
{
    constexpr uint32_t kCalls = 1000000;

    // 15.11: the engine asked at about 650000 calls a second. Time moves on by a millisecond per thousand calls here.
    UnequipRetryGuard remote;
    uint32_t refused = 0;
    uint32_t reported = 0;
    uint32_t logged = 0;
    for (uint32_t i = 0; i < kCalls; ++i)
    {
        const auto decision = remote.Evaluate(kActor, kItem, 5000 + i / 1000, true, false);
        refused += decision.AllowEngineCall ? 0u : 1u;
        reported += decision.EmitNetworkEvent ? 1u : 0u;
        logged += decision.LoopBroken ? 1u : 0u;
    }
    CHECK(refused == UnequipRetryGuard::kNormalAttempts);
    CHECK(reported == 0);
    CHECK(logged == 1);

    UnequipRetryGuard local;
    refused = 0;
    reported = 0;
    logged = 0;
    for (uint32_t i = 0; i < kCalls; ++i)
    {
        const auto decision = local.Evaluate(kActor, kItem, 5000 + i / 1000, false, true);
        refused += decision.AllowEngineCall ? 0u : 1u;
        reported += decision.EmitNetworkEvent ? 1u : 0u;
        logged += decision.LoopBroken ? 1u : 0u;
    }
    CHECK(refused == 0);
    CHECK(reported == UnequipRetryGuard::kNormalAttempts);
    CHECK(logged == 1);
}

TEST_CASE("Equip guard: a zero id is never counted and keeps the plain decision", "[rfab][equip]")
{
    UnequipRetryGuard guard;

    for (uint32_t i = 0; i < 5; ++i)
    {
        const auto refused = guard.Evaluate(0, kItem, 6000 + i, true, false);
        CHECK_FALSE(refused.AllowEngineCall);
        CHECK_FALSE(refused.LoopBroken);

        const auto reported = guard.Evaluate(kActor, 0, 6000 + i, false, true);
        CHECK(reported.AllowEngineCall);
        CHECK(reported.EmitNetworkEvent);
        CHECK_FALSE(reported.LoopBroken);
    }
    CHECK(guard.Attempts() == 0);
}

TEST_CASE("Equip guard: a clock that goes backwards starts a new burst", "[rfab][equip]")
{
    UnequipRetryGuard guard;

    for (uint32_t i = 0; i < 3; ++i)
        (void)guard.Evaluate(kActor, kItem, 1000 + i, true, false);
    REQUIRE(guard.Attempts() == 3);

    CHECK_FALSE(guard.Evaluate(kActor, kItem, 900, true, false).AllowEngineCall);
    CHECK(guard.Attempts() == 1);
}
