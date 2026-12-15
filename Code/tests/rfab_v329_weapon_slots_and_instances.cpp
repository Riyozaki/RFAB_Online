// v3.2.9 — the two defects behind "враги агрят, но не бьют", pinned as pure functions
// (Code/common/CoopWorldStabilizer.h).
//
// A) Handedness. `Actor::GetEquippedWeapon` (Actor.cpp:651) defines slot 0 as the LEFT hand and slot 1
//    as the RIGHT hand. The 3.2.8 naked-check restore in InventoryService read them the other way round,
//    so a sword+shield bandit came back with the shield in the right hand and a two-hander came back in
//    the left slot. The field report matches exactly: mages (no weapon, path not taken) always worked,
//    melee and sword+shield never did.
//
// B) Instances. 254 of 341 weapon equips in the 06.12 logs carried `count 0`: the form was placed in the
//    slot, the container never held an instance, nothing could be swung. That is also why `equipitem` of
//    the *same* item did nothing while any other weapon fixed it instantly.

#include <catch2/catch.hpp>

#include <CoopWorldStabilizer.h>

using CoopWorldStabilizer::NeedsWeaponInstanceRepair;
using CoopWorldStabilizer::NormalizedEquipCount;
using CoopWorldStabilizer::PreferredWeaponSlotIndex;

TEST_CASE("v329: melee weapons are restored to the right hand, shields to the left", "[rfab][equip][v329]")
{
    CHECK(PreferredWeaponSlotIndex(false) == 1u); // sword, axe, mace, bow, staff, two-hander
    CHECK(PreferredWeaponSlotIndex(true) == 0u);  // shield
}

TEST_CASE("v329: a non-positive equip count becomes exactly one instance", "[rfab][equip][v329]")
{
    CHECK(NormalizedEquipCount(0) == 1);
    CHECK(NormalizedEquipCount(-3) == 1);
    CHECK(NormalizedEquipCount(1) == 1);
    CHECK(NormalizedEquipCount(5) == 5); // queued arrows stay a stack, never become 5 swords
}

TEST_CASE("v329: only a weapon form of a local actor with no container entry needs an instance", "[rfab][equip][v329]")
{
    CHECK(NeedsWeaponInstanceRepair(true, true, 0));
    CHECK(NeedsWeaponInstanceRepair(true, true, -1));
    // A hand-written instance already present: nothing to repair.
    CHECK_FALSE(NeedsWeaponInstanceRepair(true, true, 1));
    // Armour, ammo and everything else is out of scope.
    CHECK_FALSE(NeedsWeaponInstanceRepair(false, true, 0));
    // A remote-owned actor belongs to its owner; this client must not conjure items into it.
    CHECK_FALSE(NeedsWeaponInstanceRepair(true, false, 0));
}
