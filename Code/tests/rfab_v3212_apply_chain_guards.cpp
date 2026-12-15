// v3.2.12 — apply-chain guards: pure logic + source-structure checks.
// Covers A1/A2/A3 (template parity apply chain), B2 (swap-guard window), E1 (transform
// fallback) and the presence of C1/C2/D1/F2 field markers.

#include <catch2/catch.hpp>

#include <common/CoopWorldStabilizer.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace
{
std::filesystem::path FindV3212RepoRoot()
{
    namespace fs = std::filesystem;
    fs::path cur = fs::current_path();
    for (int i = 0; i < 8; ++i)
    {
        if (fs::exists(cur / "Code" / "common" / "CoopWorldStabilizer.h") &&
            fs::exists(cur / "Code" / "client" / "Games" / "Skyrim" / "Actor.cpp"))
        {
            return cur;
        }
        if (!cur.has_parent_path())
            break;
        fs::path parent = cur.parent_path();
        if (parent == cur)
            break;
        cur = std::move(parent);
    }
    return {};
}

std::string LoadV3212RepoFile(const std::filesystem::path& aRoot, const char* acRelPath)
{
    std::ifstream ifs(aRoot / acRelPath, std::ios::binary);
    REQUIRE(ifs.is_open());
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}
} // namespace

TEST_CASE("v3.2.12 ShouldSkipPre3DTemplateSwap only skips static matches, never FF clones", "[rfab][v3212]")
{
    using CoopWorldStabilizer::ShouldSkipPre3DTemplateSwap;
    // static base already equals expected -> skip (no-op)
    CHECK(ShouldSkipPre3DTemplateSwap(false, true, false));
    // static base differs but resolves to expected -> skip (legit placed template)
    CHECK(ShouldSkipPre3DTemplateSwap(false, false, true));
    // FF clone resolving to expected -> DO swap (the 07.12 divergence root cause)
    CHECK_FALSE(ShouldSkipPre3DTemplateSwap(true, false, true));
    // FF clone that already equals expected (cannot happen for 0xFF, but be explicit)
    CHECK(ShouldSkipPre3DTemplateSwap(true, true, false));
    // nothing matches -> do not skip
    CHECK_FALSE(ShouldSkipPre3DTemplateSwap(false, false, false));
    CHECK_FALSE(ShouldSkipPre3DTemplateSwap(true, false, false));
}

TEST_CASE("v3.2.12 ShouldForcePost3DSpeciesSwap force flag bypasses race equality only", "[rfab][v3212]")
{
    using CoopWorldStabilizer::ShouldForcePost3DSpeciesSwap;
    // legacy 7-arg behaviour unchanged
    CHECK_FALSE(ShouldForcePost3DSpeciesSwap(false, false, false, false, false, 0, 0));
    CHECK_FALSE(ShouldForcePost3DSpeciesSwap(false, false, false, false, false, 0, 42));
    CHECK_FALSE(ShouldForcePost3DSpeciesSwap(false, false, false, false, false, 42, 42));
    CHECK(ShouldForcePost3DSpeciesSwap(false, false, false, false, false, 42, 43));
    // state gates still win over the force flag
    CHECK_FALSE(ShouldForcePost3DSpeciesSwap(false, false, false, true, false, 42, 42, true));
    CHECK_FALSE(ShouldForcePost3DSpeciesSwap(false, false, false, false, true, 42, 42, true));
    CHECK_FALSE(ShouldForcePost3DSpeciesSwap(false, false, true, false, false, 42, 42, true));
    CHECK_FALSE(ShouldForcePost3DSpeciesSwap(true, false, false, false, false, 42, 42, true));
    CHECK_FALSE(ShouldForcePost3DSpeciesSwap(false, true, false, false, false, 42, 42, true));
    // force with a live gate and a zero expected race stays off
    CHECK_FALSE(ShouldForcePost3DSpeciesSwap(false, false, false, false, false, 42, 0, true));
    // force with a live gate swaps even when the resolved races match
    CHECK(ShouldForcePost3DSpeciesSwap(false, false, false, false, false, 42, 42, true));
    CHECK(ShouldForcePost3DSpeciesSwap(false, false, false, false, false, 0, 42, true));
}

TEST_CASE("v3.2.12 swap-guard unequip window covers the 6-9 s reversal cycle", "[rfab][v3212]")
{
    using CoopWorldStabilizer::WithinSwapGuardUnequipWindow;
    CHECK(WithinSwapGuardUnequipWindow(1000, 1000));
    CHECK(WithinSwapGuardUnequipWindow(9000, 1000));    // 8 s — inside the measured cycle
    CHECK(WithinSwapGuardUnequipWindow(11000, 1000));   // exactly 10 s
    CHECK_FALSE(WithinSwapGuardUnequipWindow(11001, 1000));
    CHECK_FALSE(WithinSwapGuardUnequipWindow(500, 1000)); // clock skew guard
}

TEST_CASE("v3.2.12 HasNonZeroPosition flags the (0,0,0) relinquish", "[rfab][v3212]")
{
    using CoopWorldStabilizer::HasNonZeroPosition;
    CHECK_FALSE(HasNonZeroPosition(0.f, 0.f, 0.f));
    CHECK(HasNonZeroPosition(0.001f, 0.f, 0.f));
    CHECK(HasNonZeroPosition(0.f, -12.f, 0.f));
    CHECK(HasNonZeroPosition(0.f, 0.f, 3.5f));
}

TEST_CASE("v3.2.12 field patches are present in the sources", "[rfab][v3212]")
{
    const auto root = FindV3212RepoRoot();
    REQUIRE_FALSE(root.empty());

    const auto characterService =
        LoadV3212RepoFile(root, "Code/client/Services/Generic/CharacterService.cpp");
    CHECK(characterService.find("v3.2.12 (A1)") != std::string::npos);
    CHECK(characterService.find("v3.2.12 (A2)") != std::string::npos);
    CHECK(characterService.find("RecordAuthoritativePlacedBase(acMessage.FormId") != std::string::npos);
    CHECK(characterService.find("ShouldSkipPre3DTemplateSwap") != std::string::npos);
    CHECK(characterService.find("CoopHandoffTransform.h") != std::string::npos);
    // v3.2.12 (E1x): the transform cache moved to its own header (line-budget guard).
    const auto handoffHeader =
        LoadV3212RepoFile(root, "Code/client/Services/CoopHandoffTransform.h");
    CHECK(handoffHeader.find("RfabHandoffTransforms") != std::string::npos);
    CHECK(handoffHeader.find("[RFAB handoff] relinquish") != std::string::npos);
    CHECK(handoffHeader.find("RfabApplyHandoffTransformFallback") != std::string::npos);

    const auto movementSub =
        LoadV3212RepoFile(root, "Code/client/Services/Generic/CharacterMovementAndAssignmentSubservice.cpp");
    CHECK(movementSub.find("v3.2.12 (A3)") != std::string::npos);
    CHECK(movementSub.find("baseIsTemporary))") != std::string::npos);

    const auto equipManager = LoadV3212RepoFile(root, "Code/client/Games/Skyrim/EquipManager.cpp");
    CHECK(equipManager.find("v3.2.12 (B1)") != std::string::npos);
    CHECK(equipManager.find("v3.2.12 (B2)") != std::string::npos);
    CHECK(equipManager.find("swap-guard unequip") != std::string::npos);
    CHECK(equipManager.find("RfabWeaponPreference.h") != std::string::npos);

    const auto actorCpp = LoadV3212RepoFile(root, "Code/client/Games/Skyrim/Actor.cpp");
    CHECK(actorCpp.find("v3.2.12 (C2)") != std::string::npos);
    CHECK(actorCpp.find("preferred-restore") != std::string::npos);
    CHECK(actorCpp.find("v3.2.12 (D1)") != std::string::npos);
    CHECK(actorCpp.find("weapon={:X} src={}") != std::string::npos);
    CHECK(actorCpp.find("RfabWeaponPreference.h") != std::string::npos);

    const auto inventoryService =
        LoadV3212RepoFile(root, "Code/client/Services/Generic/InventoryService.cpp");
    CHECK(inventoryService.find("v3.2.12 (C1)") != std::string::npos);
    CHECK(inventoryService.find("skip equipment change for non-owner") != std::string::npos);
    CHECK(inventoryService.find("v3.2.12 (F2)") != std::string::npos);
    CHECK(inventoryService.find("seeded redress") != std::string::npos);
    CHECK(inventoryService.find("spell: {}") != std::string::npos);

    const auto actorExt = LoadV3212RepoFile(root, "Code/client/Games/ActorExtension.h");
    CHECK(actorExt.find("redressDeadline") != std::string::npos);

    CHECK(std::filesystem::exists(root / "Code/client/Games/Skyrim/RfabWeaponPreference.h"));

    const auto stabilizer = LoadV3212RepoFile(root, "Code/common/CoopWorldStabilizer.h");
    CHECK(stabilizer.find("ShouldSkipPre3DTemplateSwap") != std::string::npos);
    CHECK(stabilizer.find("kSwapGuardUnequipWindowMs") != std::string::npos);
    CHECK(stabilizer.find("aForceRaceMismatch") != std::string::npos);
}
