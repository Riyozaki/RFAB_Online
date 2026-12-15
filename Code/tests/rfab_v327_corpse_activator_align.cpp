#include <catch2/catch.hpp>

#include <common/CoopWorldStabilizer.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

// v3.2.7 contracts:
//  - F1/F2/F3: combat-safe ownership grants (no attackStop mid-fight), wake radius 2000 u and
//    the fight= scan telemetry are wired in;
//  - F4: the corpse loot-activator alignment predicate gates sane dead-corpse corrections only.
namespace
{
std::filesystem::path FindV327RepoRoot()
{
    namespace fs = std::filesystem;
    fs::path cur = fs::current_path();
    for (int i = 0; i < 8; ++i)
    {
        if (fs::exists(cur / "Code" / "common" / "CoopWorldStabilizer.h") &&
            fs::exists(cur / "Code" / "client" / "Systems" / "InterpolationSystem.cpp"))
        {
            return cur;
        }
        if (!cur.has_parent_path())
            break;
        const fs::path parent = cur.parent_path();
        if (parent == cur)
            break;
        cur = parent;
    }
    return {};
}

std::string LoadV327RepoFile(const std::filesystem::path& aRoot, const char* apRelPath)
{
    std::ifstream in(aRoot / apRelPath, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}
} // namespace

TEST_CASE("v3.2.7 corpse activator alignment only snaps sane dead-corpse offsets", "[rfab][v327][contracts]")
{
    using CoopWorldStabilizer::ShouldAlignCorpseActivatorToRagdoll;

    SECTION("a small ref-to-visual offset on a corpse is aligned")
    {
        CHECK(ShouldAlignCorpseActivatorToRagdoll(true, 25.0f));   // 5 u
        CHECK(ShouldAlignCorpseActivatorToRagdoll(true, 100.0f));  // 10 u
    }

    SECTION("the settled no-op case never moves the reference")
    {
        CHECK_FALSE(ShouldAlignCorpseActivatorToRagdoll(true, 0.01f));
        CHECK_FALSE(ShouldAlignCorpseActivatorToRagdoll(true, 0.0f));
    }

    SECTION("living actors are never re-aligned by the corpse path")
    {
        CHECK_FALSE(ShouldAlignCorpseActivatorToRagdoll(false, 25.0f));
    }

    SECTION("teleport-sized offsets are rejected")
    {
        CHECK_FALSE(ShouldAlignCorpseActivatorToRagdoll(true, 5000.0f * 5000.0f));
        CHECK(ShouldAlignCorpseActivatorToRagdoll(true, 3999.0f * 3999.0f));
    }
}

TEST_CASE("v3.2.7 combat-safe grants, aggro radius and corpse align are wired in", "[rfab][v327][contracts]")
{
    const auto root = FindV327RepoRoot();
    REQUIRE_FALSE(root.empty());

    const std::string charSvc = LoadV327RepoFile(root, "Code/client/Services/Generic/CharacterService.cpp");
    CHECK(charSvc.find("const bool inCombatNow = apActor->IsInCombat();") != std::string::npos);
    CHECK(charSvc.find("!inCombatNow && apActor->animationGraphHolder.IsReady()") != std::string::npos);
    CHECK(charSvc.find("formID != 0x14 && !pActor->IsInCombat()") != std::string::npos);
    CHECK(charSvc.find("formID != 0x14 && !pLocalActor->IsInCombat()") != std::string::npos);
    // the hardening-audit contract string must survive
    CHECK(charSvc.find("SanitizeActorCombatStateForLocalOwnership(pActor);") != std::string::npos);

    const std::string combatSvc = LoadV327RepoFile(root, "Code/client/Services/Generic/CombatService.cpp");
    CHECK(combatSvc.find("(2000.0f * 2000.0f)") != std::string::npos);
    CHECK(combatSvc.find("fight={}") != std::string::npos);
    CHECK(combatSvc.find("GetMeleeAttackState(pNpc->actorState.flags1)") != std::string::npos);
    CHECK(combatSvc.find("ShouldWakeLocalHostileNpcForPeer(") != std::string::npos);

    const std::string stab = LoadV327RepoFile(root, "Code/common/CoopWorldStabilizer.h");
    CHECK(stab.find("ShouldAlignCorpseActivatorToRagdoll") != std::string::npos);

    const std::string interp = LoadV327RepoFile(root, "Code/client/Systems/InterpolationSystem.cpp");
    CHECK(interp.find("ShouldAlignCorpseActivatorToRagdoll") != std::string::npos);
    CHECK(interp.find("[RFAB CorpseAlign]") != std::string::npos);
    CHECK(interp.find("NPC Pelvis [Pelv]") != std::string::npos);
}
