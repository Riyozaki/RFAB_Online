// Behaviour of the v3.2.8 mid-fight equipment repair gate (Code/common/CoopWorldStabilizer.h).
//
// A mid-fight ownership grant skips EvaluatePackage() (v3.2.7: re-running packages cancels the attack
// run-up) — and that also stopped re-applying the weapon the actor arrived with. The NPC keeps a valid
// combat target, walks, and never produces a CombatAction: the "hands down" bandit. The repair is an
// EquipManager re-assert of the worn item, which must never fire on the local player, on a corpse, on a
// calm actor, or while a swing is in flight.
//
// Field evidence (06.12 tp_client.log, npc 36CE1): "reported equip: item 13984 (type 41) count 0", then
// after re-materialization a bare "reported unequip: item 13984 (type 41) count 1" and no further equip;
// 7 of 103 actors ended with the weapon unequipped and never re-equipped. `equipitem 13987` from the
// console made that bandit fight immediately.

#include <catch2/catch.hpp>

#include <CoopWorldStabilizer.h>

namespace
{
using CoopWorldStabilizer::ShouldReassertNpcWeaponAfterGrant;

// isPlayer, isDead, engaged, midSwing, hasRightWeapon, drawn, allowDrawFlagRefresh
constexpr bool Gate(bool aPlayer, bool aDead, bool aEngaged, bool aMidSwing, bool aHasWeapon, bool aDrawn, bool aAllowDraw)
{
    return ShouldReassertNpcWeaponAfterGrant(aPlayer, aDead, aEngaged, aMidSwing, aHasWeapon, aDrawn, aAllowDraw);
}
} // namespace

TEST_CASE("Weapon re-assert: an unarmed fighter is always repaired, never mid-swing", "[rfab][equip][v328]")
{
    // Empty right hand while engaged -> re-dress through the outfit path.
    CHECK(Gate(false, false, true, false, false, false, false));
    CHECK(Gate(false, false, true, false, false, true, false));
    // A swing is in flight: the re-equip would cancel it (the v3.2.6 regression this gate exists to avoid).
    CHECK_FALSE(Gate(false, false, true, true, false, true, true));
}

TEST_CASE("Weapon re-assert: the stale draw flag is refreshed on grant only", "[rfab][equip][v328]")
{
    // The 36CE1 case: weapon worn, draw flag set, engine never armed the actor on this client.
    CHECK(Gate(false, false, true, false, true, true, true));
    // Same actor reached from the 750 ms aggro scan: leave it alone, healthy fighters are not poked.
    CHECK_FALSE(Gate(false, false, true, false, true, true, false));
    // Weapon worn and no draw flag: the actor simply has not drawn yet.
    CHECK_FALSE(Gate(false, false, true, false, true, false, true));
}

TEST_CASE("Weapon re-assert: player, corpse and calm actors are never touched", "[rfab][equip][v328]")
{
    CHECK_FALSE(Gate(true, false, true, false, false, true, true));   // the local player (0x14)
    CHECK_FALSE(Gate(false, true, true, false, false, true, true));   // dead
    CHECK_FALSE(Gate(false, false, false, false, false, false, true)); // not engaged
}

TEST_CASE("Weapon re-assert: every early bail wins over the unarmed repair", "[rfab][equip][v328]")
{
    // Unarmed would normally refresh, but the guards have priority in this exact order.
    CHECK_FALSE(Gate(true, false, true, false, false, false, true));
    CHECK_FALSE(Gate(false, true, true, false, false, false, true));
    CHECK_FALSE(Gate(false, false, false, false, false, false, true));
    CHECK(Gate(false, false, true, false, false, false, false));
}
