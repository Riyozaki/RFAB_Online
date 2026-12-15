// Behaviour of the outfit sweep loop breaker (Code/common/CoopOutfitSweepGuard.h).
//
// The engine's outfit sweep (SkyrimSE.exe+0x28DBD0) has no iteration limit: it calls RemoveItem for an inventory entry
// whose extra list carries ExtraOutfitItem, rebuilds the inventory list and starts over, until no entry has the marker.
// A sweep that makes progress never asks for the same extra list twice in a row. The cases pin that the first calls of a
// burst are left alone, that an entry the engine cannot remove is given up on, and that two sweeps of the same actor do
// not add up.

#include <catch2/catch.hpp>

#include <CoopOutfitSweepGuard.h>

#include <cstdint>

using namespace CoopOutfitSweepGuard;

namespace
{
constexpr uint32_t kReference = 0x000B6FEC;
constexpr uint32_t kOtherReference = 0x0001A692;
constexpr uint32_t kItem = 0x00013986;
constexpr uint32_t kOtherItem = 0x0001397D;
constexpr uintptr_t kExtraList = 0x00000210A1B2C3D0;
constexpr uintptr_t kOtherExtraList = 0x00000210A1B2C3D8;
} // namespace

TEST_CASE("Outfit sweep guard: the first calls of a burst are left to the engine", "[rfab][outfit]")
{
    OutfitSweepGuard guard;

    for (uint32_t i = 1; i <= OutfitSweepGuard::kNormalRepeats; ++i)
    {
        const auto decision = guard.Evaluate(kReference, kItem, kExtraList, 1000 + i);
        CHECK_FALSE(decision.StripMarker);
        CHECK(decision.Repeats == i);
    }
}

TEST_CASE("Outfit sweep guard: an entry the engine cannot remove is given up on", "[rfab][outfit]")
{
    OutfitSweepGuard guard;

    for (uint32_t i = 0; i < OutfitSweepGuard::kNormalRepeats; ++i)
        REQUIRE_FALSE(guard.Evaluate(kReference, kItem, kExtraList, 1000 + i).StripMarker);

    // The call after the normal ones: the marker goes, the sweep walks past the entry and returns
    const auto stalled = guard.Evaluate(kReference, kItem, kExtraList, 1000 + OutfitSweepGuard::kNormalRepeats);
    CHECK(stalled.StripMarker);
    CHECK(stalled.Repeats == OutfitSweepGuard::kNormalRepeats + 1);

    // The marker is gone afterwards, so the hook is not asked again; a caller that kept asking would get the same answer
    CHECK(guard.Evaluate(kReference, kItem, kExtraList, 1001 + OutfitSweepGuard::kNormalRepeats).StripMarker);
}

TEST_CASE("Outfit sweep guard: a sweep that makes progress is never touched", "[rfab][outfit]")
{
    OutfitSweepGuard guard;

    // Ten outfit entries of one item, each with its own extra list: the engine removes them one after the other
    for (uint32_t i = 0; i < 10; ++i)
    {
        const auto decision = guard.Evaluate(kReference, kItem, kExtraList + i * 0x18, 1000 + i);
        CHECK_FALSE(decision.StripMarker);
        CHECK(decision.Repeats == 1);
    }
}

TEST_CASE("Outfit sweep guard: another reference, another item, another extra list or a pause starts a new burst", "[rfab][outfit]")
{
    OutfitSweepGuard guard;

    for (uint32_t i = 0; i < 5; ++i)
        (void)guard.Evaluate(kReference, kItem, kExtraList, 1000 + i);
    REQUIRE(guard.Repeats() == 5);

    CHECK_FALSE(guard.Evaluate(kReference, kOtherItem, kExtraList, 1005).StripMarker);
    REQUIRE(guard.Repeats() == 1);
    CHECK_FALSE(guard.Evaluate(kOtherReference, kOtherItem, kExtraList, 1005).StripMarker);
    REQUIRE(guard.Repeats() == 1);
    CHECK_FALSE(guard.Evaluate(kOtherReference, kOtherItem, kOtherExtraList, 1005).StripMarker);
    REQUIRE(guard.Repeats() == 1);

    // The window is measured from the previous call: exactly the window apart is still the same burst, one millisecond more is not
    OutfitSweepGuard timed;
    (void)timed.Evaluate(kReference, kItem, kExtraList, 1000);
    (void)timed.Evaluate(kReference, kItem, kExtraList, 1000 + OutfitSweepGuard::kBurstWindowMs);
    REQUIRE(timed.Repeats() == 2);
    (void)timed.Evaluate(kReference, kItem, kExtraList, 1000 + 2 * OutfitSweepGuard::kBurstWindowMs + 1);
    REQUIRE(timed.Repeats() == 1);
}

TEST_CASE("Outfit sweep guard: two sweeps of the same actor minutes apart do not add up", "[rfab][outfit]")
{
    OutfitSweepGuard guard;

    // The first sweep gives up after kNormalRepeats + 1 calls ...
    for (uint32_t i = 0; i <= OutfitSweepGuard::kNormalRepeats; ++i)
        (void)guard.Evaluate(kReference, kItem, kExtraList, 1000 + i);
    REQUIRE(guard.Repeats() == OutfitSweepGuard::kNormalRepeats + 1);

    // ... and a later sweep of the same entry starts from one again
    const auto later = guard.Evaluate(kReference, kItem, kExtraList, 1000 + 60000);
    CHECK_FALSE(later.StripMarker);
    CHECK(later.Repeats == 1);
}

TEST_CASE("Outfit sweep guard: a zero id or a missing extra list is never counted", "[rfab][outfit]")
{
    OutfitSweepGuard guard;

    for (uint32_t i = 0; i < 5; ++i)
    {
        CHECK_FALSE(guard.Evaluate(0, kItem, kExtraList, 6000 + i).StripMarker);
        CHECK_FALSE(guard.Evaluate(kReference, 0, kExtraList, 6000 + i).StripMarker);
        CHECK_FALSE(guard.Evaluate(kReference, kItem, 0, 6000 + i).StripMarker);
    }
    CHECK(guard.Repeats() == 0);
}

TEST_CASE("Outfit sweep guard: a clock that goes backwards starts a new burst", "[rfab][outfit]")
{
    OutfitSweepGuard guard;

    for (uint32_t i = 0; i < 3; ++i)
        (void)guard.Evaluate(kReference, kItem, kExtraList, 1000 + i);
    REQUIRE(guard.Repeats() == 3);

    const auto decision = guard.Evaluate(kReference, kItem, kExtraList, 900);
    CHECK_FALSE(decision.StripMarker);
    CHECK(guard.Repeats() == 1);
}

TEST_CASE("Outfit sweep guard: a million calls in a row are given up on after the normal ones", "[rfab][outfit]")
{
    constexpr uint32_t kCalls = 1000000;

    // The engine asked at about 650000 calls a second on 15.11; time moves on by a millisecond per thousand calls here.
    OutfitSweepGuard guard;
    uint32_t stripped = 0;
    for (uint32_t i = 0; i < kCalls; ++i)
    {
        const auto decision = guard.Evaluate(kReference, kItem, kExtraList, 5000 + i / 1000);
        stripped += decision.StripMarker ? 1u : 0u;
    }

    // The hook drops the marker on the first stripped call and the sweep ends there; a caller that kept asking is told
    // to strip on every call after the normal ones.
    CHECK(stripped == kCalls - OutfitSweepGuard::kNormalRepeats);
    CHECK(guard.Repeats() == kCalls);
}
