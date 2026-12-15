#include <catch2/catch.hpp>

#include <common/RfabModpackCompat.h>

// v3.2.6: Engage-gate contract — the anti-churn rules behind CombatService::EngageCoopCombatTarget.
// The 04.12.2026 04:23 session log recorded 296 raw Engage calls (HitEvent storms up to 100+/s)
// and engine-target flips every 1-3 s between two live players; each re-issued StartCombat reset
// the native attack windup, so bandits "ran at the player but never swung". These checks pin the
// cadence rules as pure values in / values out — no running game required.
TEST_CASE("v3.2.6 Engage gate is idempotent, debounced and flip-windowed", "[rfab][v326][contracts]")
{
    using RfabCompat::EngageGateDecision;
    using RfabCompat::EngageGateInput;
    using RfabCompat::EvaluateCoopEngageGate;

    SECTION("already fighting exactly this target: lock refresh only, no engine calls")
    {
        EngageGateInput in{};
        in.SameTargetInCombat = true;
        in.NowMs = 10000;
        const EngageGateDecision d = EvaluateCoopEngageGate(in);
        CHECK(d.RefreshLockOnly);
        CHECK_FALSE(d.AllowEngineCalls);
        CHECK_FALSE(d.BlockedFlip);
    }

    SECTION("HitEvent storm inside the 750 ms debounce: lock refresh only")
    {
        EngageGateInput in{};
        in.NowMs = 10700; // 700 ms after the last full Engage: inside the 750 ms debounce
        in.LastEngageMs = 10000;
        in.LastEngageTarget = 0x200;
        in.RequestedTarget = 0x200;
        const EngageGateDecision d = EvaluateCoopEngageGate(in);
        CHECK(d.RefreshLockOnly);
        CHECK_FALSE(d.AllowEngineCalls);
        CHECK_FALSE(d.BlockedFlip);
    }

    SECTION("flip to a different live standing actor inside the 5 s window is blocked")
    {
        EngageGateInput in{};
        in.NowMs = 12000; // 2 s after our last change: past debounce, inside flip window
        in.LastEngageMs = 10000;
        in.LastEngageTarget = 0x200;
        in.RequestedTarget = 0x300;
        in.EngineTargetAliveStanding = true;
        const EngageGateDecision d = EvaluateCoopEngageGate(in);
        CHECK(d.BlockedFlip);
        CHECK_FALSE(d.AllowEngineCalls);
        CHECK_FALSE(d.RefreshLockOnly);
    }

    SECTION("the same flip after the 5 s window: allowed (bounded retarget cadence)")
    {
        EngageGateInput in{};
        in.NowMs = 15001;
        in.LastEngageMs = 10000;
        in.LastEngageTarget = 0x200;
        in.RequestedTarget = 0x300;
        in.EngineTargetAliveStanding = true;
        const EngageGateDecision d = EvaluateCoopEngageGate(in);
        CHECK(d.AllowEngineCalls);
        CHECK_FALSE(d.BlockedFlip);
        CHECK_FALSE(d.RefreshLockOnly);
    }

    SECTION("first engage for this NPC (no stamp) is always allowed")
    {
        EngageGateInput in{};
        in.NowMs = 500000;
        in.LastEngageMs = 0;
        in.LastEngageTarget = 0;
        in.RequestedTarget = 0x444;
        in.EngineTargetAliveStanding = true;
        const EngageGateDecision d = EvaluateCoopEngageGate(in);
        CHECK(d.AllowEngineCalls);
        CHECK_FALSE(d.BlockedFlip);
    }

    SECTION("downed/lost current target bypasses the flip window (emergency retarget lands now)")
    {
        EngageGateInput in{};
        in.NowMs = 11000;
        in.LastEngageMs = 10000;
        in.LastEngageTarget = 0x200;
        in.RequestedTarget = 0x300;
        in.EngineTargetAliveStanding = false;
        const EngageGateDecision d = EvaluateCoopEngageGate(in);
        CHECK(d.AllowEngineCalls);
        CHECK_FALSE(d.BlockedFlip);
    }

    SECTION("returning to the target we last set is not a flip")
    {
        EngageGateInput in{};
        in.NowMs = 12000;
        in.LastEngageMs = 10000;
        in.LastEngageTarget = 0x300;
        in.RequestedTarget = 0x300; // same as our last change — engine drifted away on its own
        in.EngineTargetAliveStanding = true;
        const EngageGateDecision d = EvaluateCoopEngageGate(in);
        CHECK(d.AllowEngineCalls);
        CHECK_FALSE(d.BlockedFlip);
    }

    SECTION("clock going backwards never wedges the gate")
    {
        EngageGateInput in{};
        in.NowMs = 9000;
        in.LastEngageMs = 10000; // NowMs < LastEngageMs: stamp treated as absent
        in.LastEngageTarget = 0x200;
        in.RequestedTarget = 0x300;
        in.EngineTargetAliveStanding = true;
        const EngageGateDecision d = EvaluateCoopEngageGate(in);
        CHECK(d.AllowEngineCalls);
        CHECK_FALSE(d.BlockedFlip);
        CHECK_FALSE(d.RefreshLockOnly);
    }
}
