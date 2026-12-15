#include <catch2/catch.hpp>

#include <common/RfabCombatPolicy.h>
#include <common/CoopWorldStabilizer.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace
{
std::filesystem::path FindV319RepoRoot()
{
    namespace fs = std::filesystem;
    fs::path cur = fs::current_path();
    for (int i = 0; i < 8; ++i)
    {
        if (fs::exists(cur / "Code" / "common" / "RfabCombatPolicy.h") &&
            fs::exists(cur / "Code" / "client" / "Services" / "Rfab" / "RfabCombatRules.cpp"))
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

std::string LoadV319RepoFile(const std::filesystem::path& aRoot, const char* apRelPath)
{
    std::ifstream in(aRoot / apRelPath, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}
} // namespace

TEST_CASE("v3.1.9 human players, ordinary NPCs and player summons have distinct co-op identities", "[rfab][v319][combat]")
{
    using RfabCombatPolicy::ActorKind;

    SECTION("A non-human summon remains a summon even when it carries its owner's PlayerId / stale player marker")
    {
        const auto summon = RfabCombatPolicy::ClassifyActor(false, true, true, true);
        CHECK(summon == ActorKind::PlayerSummon);
        CHECK_FALSE(RfabCombatPolicy::IsHumanPartyPeer(summon, true, 42u, true));
    }

    SECTION("Only an actual human player with a PlayerComponent and party membership is a human peer")
    {
        const auto human = RfabCombatPolicy::ClassifyActor(false, true, false, false);
        CHECK(human == ActorKind::HumanPlayer);
        CHECK(RfabCombatPolicy::IsHumanPartyPeer(human, true, 42u, true));
        CHECK_FALSE(RfabCombatPolicy::IsHumanPartyPeer(human, false, 42u, true));
        CHECK_FALSE(RfabCombatPolicy::IsHumanPartyPeer(human, true, 0u, true));
        CHECK_FALSE(RfabCombatPolicy::IsHumanPartyPeer(human, true, 42u, false));
    }

    SECTION("The local player is human; an unmarked actor is an ordinary NPC, never a peer or replacement target")
    {
        CHECK(RfabCombatPolicy::ClassifyActor(true, true, true, true) == ActorKind::HumanPlayer);
        const auto npc = RfabCombatPolicy::ClassifyActor(false, false, false, false);
        CHECK(npc == ActorKind::OrdinaryNpc);
        CHECK_FALSE(RfabCombatPolicy::IsHumanPartyPeer(npc, true, 42u, true));

        RfabCombatPolicy::TargetChoice best{};
        CHECK_FALSE(RfabCombatPolicy::ConsiderStandingTarget(
            best, npc, 0x123u, 1u, 1.0f, true, true, 10000.0f));
        CHECK_FALSE(best.Valid);
    }
}

TEST_CASE("v3.1.9 standing-target selection compares humans and summons by actual hostility and distance", "[rfab][v319][combat]")
{
    using RfabCombatPolicy::ActorKind;
    using RfabCombatPolicy::TargetChoice;

    SECTION("A nearby hostile summon can be selected ahead of a farther human, without becoming a peer")
    {
        TargetChoice best{};
        CHECK(RfabCombatPolicy::ConsiderStandingTarget(
            best, ActorKind::HumanPlayer, 0x101u, 11u, 900.0f, true, true, 10000.0f));
        CHECK(RfabCombatPolicy::ConsiderStandingTarget(
            best, ActorKind::PlayerSummon, 0x202u, 22u, 25.0f, true, true, 10000.0f));
        CHECK(best.Valid);
        CHECK(best.FormId == 0x202u);
        CHECK(best.HandleBits == 22u);
        CHECK(best.DistanceSquared == 25.0f);
    }

    SECTION("A non-hostile or downed closer candidate cannot steal the target from a valid hostile peer")
    {
        TargetChoice best{};
        CHECK_FALSE(RfabCombatPolicy::ConsiderStandingTarget(
            best, ActorKind::PlayerSummon, 0x202u, 22u, 1.0f, true, false, 10000.0f));
        CHECK_FALSE(RfabCombatPolicy::ConsiderStandingTarget(
            best, ActorKind::PlayerSummon, 0x203u, 23u, 2.0f, false, true, 10000.0f));
        CHECK(RfabCombatPolicy::ConsiderStandingTarget(
            best, ActorKind::HumanPlayer, 0x101u, 11u, 100.0f, true, true, 10000.0f));
        CHECK(best.FormId == 0x101u);
        CHECK_FALSE(RfabCombatPolicy::ConsiderStandingTarget(
            best, ActorKind::HumanPlayer, 0x102u, 12u, 20000.0f, true, true, 10000.0f));
    }

    SECTION("Co-op wake requires hostility to the actual peer, not merely to the local owner")
    {
        // This input is the exact peer hostility value. Host-only hostility is intentionally not OR-ed in.
        CHECK_FALSE(CoopWorldStabilizer::ShouldWakeLocalHostileNpcForPeer(
            false, false, false, false, false, false, false, false, false, false, false, 100.0f, 0.0f));
        CHECK(CoopWorldStabilizer::ShouldWakeLocalHostileNpcForPeer(
            false, false, false, false, false, false, false, true, false, false, false, 100.0f, 0.0f));
    }
}

TEST_CASE("v3.1.9 production paths keep summons out of human peers and refresh their separate target list", "[rfab][v319][contracts]")
{
    const auto root = FindV319RepoRoot();
    REQUIRE_FALSE(root.empty());

    const std::string characterCpp = LoadV319RepoFile(root, "Code/client/Services/Generic/CharacterService.cpp");
    CHECK(characterCpp.find("const bool isHumanPlayerActor = pActor->formID == 0x14;") != std::string::npos);
    CHECK(characterCpp.find("if (acMessage.PlayerId != 0 && isHumanPlayerActor)") != std::string::npos);
    CHECK(characterCpp.find("SpawnRequest.IsPlayerSummon") != std::string::npos);
    CHECK(characterCpp.find("AssignRemoteSummonOwner(m_world, pActor, acMessage.PlayerId);") != std::string::npos);

    const std::string rulesCpp = LoadV319RepoFile(root, "Code/client/Services/Rfab/RfabCombatRules.cpp");
    CHECK(rulesCpp.find("RfabCombatPolicy::ClassifyActor(") != std::string::npos);
    CHECK(rulesCpp.find("RfabCombatPolicy::IsHumanPartyPeer(") != std::string::npos);
    CHECK(rulesCpp.find("aOutSnapshot.StandingSummons.push_back(entry);") != std::string::npos);
    CHECK(rulesCpp.find("void RfabCombatRules::CollectPartyAggroTargetActorFormIds(") != std::string::npos);
    CHECK(rulesCpp.find("for (const auto& summon : acSnapshot.StandingSummons)") != std::string::npos);
    CHECK(rulesCpp.find("pickNearestFrom(acSnapshot.StandingPlayers);") != std::string::npos);
    CHECK(rulesCpp.find("pickNearestFrom(acSnapshot.StandingSummons);") != std::string::npos);
    CHECK(rulesCpp.find("apAttacker->IsHostileToActor(spCandidate.Get())") != std::string::npos);

    const std::string adapterCpp = LoadV319RepoFile(root, "Code/client/Services/RfabAdapterService.cpp");
    CHECK(adapterCpp.find("RfabCombatRules::CollectPartyAggroTargetActorFormIds(m_coopCombatSnapshot, aOutFormIds);") != std::string::npos);

    const std::string combatCpp = LoadV319RepoFile(root, "Code/client/Services/Generic/CombatService.cpp");
    CHECK(combatCpp.find("CollectPartyAggroTargetActorFormIds(aggroTargetFormIds)") != std::string::npos);
    CHECK(combatCpp.find("const bool isPlayerSummon =") != std::string::npos);
    CHECK(combatCpp.find("const bool isRemoteHumanPlayer = pTargetExt && pTargetExt->IsRemotePlayer() && !isPlayerSummon;") != std::string::npos);
    CHECK(combatCpp.find("if (!isPlayerSummon && !isRemoteHumanPlayer)") != std::string::npos);
    CHECK(combatCpp.find("const bool hostileToTarget = pNpc->IsHostileToActor(pTarget);") != std::string::npos);
    CHECK(combatCpp.find("if (!hostileToTarget)") != std::string::npos);
    CHECK(combatCpp.find("pNpc->IsHostileToActor(pLocalPlayer)") == std::string::npos);
}
