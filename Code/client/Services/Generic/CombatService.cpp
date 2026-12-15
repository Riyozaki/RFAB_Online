#include <Services/CombatService.h>
#include <Services/TransportService.h>

#include <Events/UpdateEvent.h>
#include <Events/ProjectileLaunchedEvent.h>
#include <Events/HitEvent.h>

#include <Messages/ProjectileLaunchRequest.h>
#include <Messages/NotifyProjectileLaunch.h>

#include <Systems/ModSystem.h>
#include <World.h>

#include <Projectiles/Projectile.h>
#include <Forms/TESObjectCELL.h>
#include <Forms/TESObjectWEAP.h>
#include <Forms/TESAmmo.h>
#include <Games/ActorExtension.h>
#include <PlayerCharacter.h>
#include <Combat/CombatController.h>
#include <Services/DownedStateService.h>
#include <Services/RfabAdapterService.h>
#include <common/CoopWorldStabilizer.h>
#include <common/RfabModpackCompat.h>
#include <common/CoopAnimationState.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <unordered_map>

CombatService::CombatService(World& aWorld, TransportService& aTransport, entt::dispatcher& aDispatcher)
    : m_world(aWorld)
    , m_transport(aTransport)
{
    m_updateConnection = aDispatcher.sink<UpdateEvent>().connect<&CombatService::OnUpdate>(this);
    m_hitConnection = aDispatcher.sink<HitEvent>().connect<&CombatService::OnHitEvent>(this);
    m_localComponentRemoved = m_world.on_destroy<LocalComponent>().connect<&CombatService::OnLocalComponentRemoved>(this);
    m_combatComponentRemoved = m_world.on_destroy<CombatComponent>().connect<&CombatService::OnCombatComponentRemoved>(this);
    m_projectileLaunchedConnection = aDispatcher.sink<ProjectileLaunchedEvent>().connect<&CombatService::OnProjectileLaunchedEvent>(this);
    m_projectileLaunchConnection = aDispatcher.sink<NotifyProjectileLaunch>().connect<&CombatService::OnNotifyProjectileLaunch>(this);
}

void CombatService::OnUpdate(const UpdateEvent& acEvent) const noexcept
{
    RunTargetUpdates(static_cast<float>(acEvent.Delta));
}

void CombatService::OnLocalComponentRemoved(entt::registry& aRegistry, entt::entity aEntity) const noexcept
{
    if (const auto* pFormComp = aRegistry.try_get<FormIdComponent>(aEntity); pFormComp && pFormComp->Id != 0)
        spdlog::info("[RFAB ecs] LocalComponent removed npc={:X} (left the local co-op world view)",
                     pFormComp->Id);
    m_world.remove<CombatComponent>(aEntity);
}

void CombatService::OnCombatComponentRemoved(entt::registry& aRegistry, entt::entity aEntity) const noexcept
{
    if (const auto* pFormComp = aRegistry.try_get<FormIdComponent>(aEntity); pFormComp && pFormComp->Id != 0)
    {
        if (Actor* pActor = Cast<Actor>(TESForm::GetById(pFormComp->Id)))
        {
            if (auto* pExt = pActor->GetExtension())
                pExt->SetCombatTargetLock(false);
        }
    }
}

void CombatService::OnProjectileLaunchedEvent(const ProjectileLaunchedEvent& acEvent) const noexcept
{
    if (!RfabCompat::AreProjectileLaunchParamsSafe(
            acEvent.Origin.x,
            acEvent.Origin.y,
            acEvent.Origin.z,
            acEvent.XAngle,
            acEvent.YAngle,
            acEvent.ZAngle,
            acEvent.Power,
            acEvent.Scale))
    {
        return;
    }

    ModSystem& modSystem = m_world.Get().GetModSystem();

    uint32_t shooterFormId = acEvent.ShooterID;
    const entt::entity shooterEntity = m_world.GetCharacterService().FindActorEntityByFormId(shooterFormId);
    if (shooterEntity == entt::null || !m_world.all_of<LocalComponent>(shooterEntity))
        return;

    LocalComponent& localComponent = m_world.get<LocalComponent>(shooterEntity);

    ProjectileLaunchRequest request{};

    request.OriginX = acEvent.Origin.x;
    request.OriginY = acEvent.Origin.y;
    request.OriginZ = acEvent.Origin.z;

    modSystem.GetServerModId(acEvent.ProjectileBaseID, request.ProjectileBaseID);
    modSystem.GetServerModId(acEvent.WeaponID, request.WeaponID);
    modSystem.GetServerModId(acEvent.AmmoID, request.AmmoID);

    request.ShooterID = localComponent.Id;

    request.ZAngle = acEvent.ZAngle;
    request.XAngle = acEvent.XAngle;
    request.YAngle = acEvent.YAngle;

    modSystem.GetServerModId(acEvent.ParentCellID, request.ParentCellID);
    modSystem.GetServerModId(acEvent.SpellID, request.SpellID);

    request.CastingSource = acEvent.CastingSource;

    request.Area = acEvent.Area;
    request.Power = acEvent.Power;
    request.Scale = acEvent.Scale;

    request.AlwaysHit = acEvent.AlwaysHit;
    request.NoDamageOutsideCombat = acEvent.NoDamageOutsideCombat;
    request.AutoAim = acEvent.AutoAim;
    request.DeferInitialization = acEvent.DeferInitialization;
    request.ForceConeOfFire = acEvent.ForceConeOfFire;

    request.UnkBool1 = acEvent.UnkBool1;
    request.UnkBool2 = acEvent.UnkBool2;

    m_transport.Send(request);
}

void CombatService::OnNotifyProjectileLaunch(const NotifyProjectileLaunch& acMessage) const noexcept
{
    if (!RfabCompat::AreProjectileLaunchParamsSafe(
            acMessage.OriginX,
            acMessage.OriginY,
            acMessage.OriginZ,
            acMessage.XAngle,
            acMessage.YAngle,
            acMessage.ZAngle,
            acMessage.Power,
            acMessage.Scale))
    {
        spdlog::warn("Rejected projectile launch with non-finite/out-of-range coordinates or angles.");
        return;
    }

    ModSystem& modSystem = World::Get().GetModSystem();

    const entt::entity remoteEntity = m_world.GetCharacterService().FindEntityByServerId(acMessage.ShooterID);
    if (remoteEntity == entt::null || !m_world.all_of<RemoteComponent, FormIdComponent>(remoteEntity))
    {
        spdlog::warn("Shooter with remote id {:X} not found.", acMessage.ShooterID);
        return;
    }

    FormIdComponent formIdComponent = m_world.get<FormIdComponent>(remoteEntity);

    Projectile::LaunchData launchData{};

    launchData.pShooter = Cast<TESObjectREFR>(TESForm::GetById(formIdComponent.Id));
    if (!launchData.pShooter || !launchData.pShooter->GetNiNode() || launchData.pShooter->IsStillLoading() || launchData.pShooter->IsDeleted())
    {
        spdlog::warn("Cannot launch projectile, invalid shooter form id: {:X}", formIdComponent.Id);
        return;
    }

    // Projectile::Launch relies on pParentCell being valid and attached to Havok (`IsAttachedAndLoaded()`).
    // Exterior wilderness cells have dynamic 0xFFxxxxxx FormIDs that differ across clients;
    // fall back to the remote shooter's active local parentCell (or local player's parentCell) when lookup returns null or detached.
    if (acMessage.ParentCellID && acMessage.ParentCellID.ModId != 0xFFFFFFFF)
    {
        const uint32_t cParentCellId = modSystem.GetGameId(acMessage.ParentCellID);
        TESObjectCELL* pCandidateCell = Cast<TESObjectCELL>(TESForm::GetById(cParentCellId));
        if (pCandidateCell && pCandidateCell->IsAttachedAndLoaded())
            launchData.pParentCell = pCandidateCell;
    }
    if (!launchData.pParentCell && launchData.pShooter->parentCell && launchData.pShooter->parentCell->IsAttachedAndLoaded())
    {
        launchData.pParentCell = launchData.pShooter->parentCell;
    }
    if (!launchData.pParentCell)
    {
        if (PlayerCharacter* pPlayer = PlayerCharacter::Get();
            pPlayer && pPlayer->parentCell && pPlayer->parentCell->IsAttachedAndLoaded())
        {
            launchData.pParentCell = pPlayer->parentCell;
        }
    }

    if (!launchData.pParentCell)
    {
        spdlog::warn("Cannot launch projectile, invalid or detached parent cell for shooter {:X}", formIdComponent.Id);
        return;
    }

    launchData.Origin.x = acMessage.OriginX;
    launchData.Origin.y = acMessage.OriginY;
    launchData.Origin.z = acMessage.OriginZ;

    if (!acMessage.ProjectileBaseID || acMessage.ProjectileBaseID.ModId == 0xFFFFFFFF)
        return;

    const uint32_t cProjectileBaseId = modSystem.GetGameId(acMessage.ProjectileBaseID);
    launchData.pProjectileBase = TESForm::GetById(cProjectileBaseId);
    if (!launchData.pProjectileBase)
    {
        spdlog::warn("Cannot launch projectile, invalid projectile base id: {:X}", cProjectileBaseId);
        return;
    }

    if (acMessage.WeaponID && acMessage.WeaponID.ModId != 0xFFFFFFFF)
    {
        const uint32_t cFromWeaponId = modSystem.GetGameId(acMessage.WeaponID);
        launchData.pFromWeapon = Cast<TESObjectWEAP>(TESForm::GetById(cFromWeaponId));
    }

    if (acMessage.AmmoID && acMessage.AmmoID.ModId != 0xFFFFFFFF)
    {
        const uint32_t cFromAmmoId = modSystem.GetGameId(acMessage.AmmoID);
        launchData.pFromAmmo = Cast<TESAmmo>(TESForm::GetById(cFromAmmoId));
    }

    launchData.fZAngle = acMessage.ZAngle;
    launchData.fXAngle = acMessage.XAngle;
    launchData.fYAngle = acMessage.YAngle;

    // Never resolve runtime 0xFFxxxxxx custom player enchantments on remote clients (their magic effects sync via MagicService).
    if (acMessage.SpellID && acMessage.SpellID.ModId != 0xFFFFFFFF)
    {
        const uint32_t cSpellId = modSystem.GetGameId(acMessage.SpellID);
        launchData.pSpell = Cast<MagicItem>(TESForm::GetById(cSpellId));
    }

    launchData.eCastingSource = (MagicSystem::CastingSource)acMessage.CastingSource;

    launchData.iArea = acMessage.Area;
    launchData.fPower = acMessage.Power;
    launchData.fScale = acMessage.Scale;

    launchData.bAlwaysHit = acMessage.AlwaysHit;
    launchData.bNoDamageOutsideCombat = acMessage.NoDamageOutsideCombat;
    launchData.bAutoAim = acMessage.AutoAim;

    launchData.bForceConeOfFire = acMessage.ForceConeOfFire;

    // always use origin, or it'll recalculate it and it desyncs
    launchData.bUseOrigin = true;

    launchData.bUnkBool1 = acMessage.UnkBool1;
    launchData.bUnkBool2 = acMessage.UnkBool2;

    BSPointerHandle<Projectile> result;

    Projectile::Launch(&result, launchData);
}

void CombatService::OnHitEvent(const HitEvent& acEvent) const noexcept
{
    if (!m_transport.IsConnected())
        return;

    auto* pHittee = Cast<Actor>(TESForm::GetById(acEvent.HitteeId));
    if (!pHittee || !pHittee->GetExtension())
        return;

    auto* pHitter = Cast<Actor>(TESForm::GetById(acEvent.HitterId));
    if (!pHitter || !pHitter->GetExtension())
        return;

    const entt::entity hitteeEntity = m_world.GetCharacterService().FindActorEntityByFormId(acEvent.HitteeId);
    if (hitteeEntity == entt::null || !m_world.all_of<LocalComponent>(hitteeEntity))
        return;

    const auto& downedService = m_world.GetDownedStateService();

    // The controller handle is the target read by the AI hook; prefer it over a possibly stale Papyrus query.
    Actor* pCurrentTarget = nullptr;
    if (pHittee->pCombatController && pHittee->pCombatController->targetHandle != 0)
        pCurrentTarget = Cast<Actor>(TESObjectREFR::GetByHandle(pHittee->pCombatController->targetHandle));
    if (!pCurrentTarget)
        pCurrentTarget = pHittee->GetCombatTarget();

    if (pCurrentTarget == pHitter && pHittee->IsInCombat())
        return;

    auto calcDist = [](const Actor* a, const Actor* b) noexcept -> float
    {
        if (!a || !b)
            return 0.0f;
        const float dx = a->position.x - b->position.x;
        const float dy = a->position.y - b->position.y;
        const float dz = a->position.z - b->position.z;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    };

    RfabCompat::CoopAggroDecisionInput decision{};
    const auto* pHitterExt = pHitter->GetExtension();
    const bool isPlayerSummon = pHitter->IsPlayerSummon() || pHitterExt->IsPlayerSummonFlag();
    const bool currentTargetDeadOrDowned =
        !pCurrentTarget || pCurrentTarget->IsDeleted() || pCurrentTarget->IsStillLoading() || pCurrentTarget->IsDead() ||
        pCurrentTarget->actorState.IsBleedingOut() || downedService.IsActorDowned(pCurrentTarget->formID);
    if (currentTargetDeadOrDowned)
        pCurrentTarget = nullptr;

    decision.IsHitteeValidNpc = !pHittee->GetExtension()->IsPlayer();
    decision.IsHitteeRemote = pHittee->GetExtension()->IsRemote();
    decision.IsHitteeDead = pHittee->IsDead();
    decision.IsHitterPlayer = pHitterExt->IsPlayer() || isPlayerSummon;
    decision.IsHitterDowned =
        pHitter->IsDead() || pHitter->actorState.IsBleedingOut() || downedService.IsActorDowned(pHitter->formID);
    decision.HasActiveTargetLock = m_world.any_of<CombatComponent>(hitteeEntity);
    decision.IsHitteeInCombat = pHittee->IsInCombat();
    decision.HasValidCurrentTarget = (pCurrentTarget != nullptr);
    decision.IsCurrentTargetDeadOrDowned = currentTargetDeadOrDowned;
    decision.DistToCurrentTarget = calcDist(pHittee, pCurrentTarget);
    decision.DistToAttacker = calcDist(pHittee, pHitter);

    if (!RfabCompat::ShouldSwitchCoopCombatTarget(decision))
        return;
    EngageCoopCombatTarget(pHittee, pHitter, hitteeEntity, "hit");
}

// v3.2.6: Engage anti-churn state shared with the 30 s scan summary. g_engageStamps remembers the
// last target change we caused per NPC; g_engageFlipBlockedTotal counts flip-guard rejections.
namespace
{
struct RfabEngageStamp
{
    uint64_t Ms{0};
    uint32_t Target{0};
};
std::unordered_map<uint32_t, RfabEngageStamp> g_engageStamps;
uint32_t g_engageFlipBlockedTotal = 0;
} // namespace

void CombatService::EngageCoopCombatTarget(Actor* apNpc, Actor* apTarget, entt::entity aNpcEntity, const char* apReason) const noexcept
{
    if (!apNpc || !apTarget || aNpcEntity == entt::null)
        return;

    // v3.2.6 anti-churn — the root fix for "the bandit chased but never swung". Gate first
    // (pure function, unit-tested): idempotent same-target refresh, 750 ms storm debounce, and a
    // 5 s flip-window against moving onto a different live standing actor.
    const uint64_t nowMs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
    auto& stamp = g_engageStamps[apNpc->formID];

    Actor* pEngineTarget = nullptr;
    if (apNpc->pCombatController && apNpc->pCombatController->targetHandle != 0)
        pEngineTarget = Cast<Actor>(TESObjectREFR::GetByHandle(apNpc->pCombatController->targetHandle));
    if (!pEngineTarget)
        pEngineTarget = apNpc->GetCombatTarget();
    if (pEngineTarget && (pEngineTarget->IsDeleted() || pEngineTarget->IsStillLoading()))
        pEngineTarget = nullptr;

    RfabCompat::EngageGateInput gateIn{};
    gateIn.SameTargetInCombat = pEngineTarget == apTarget && apNpc->IsInCombat() && !apNpc->IsDead();
    gateIn.NowMs = nowMs;
    gateIn.LastEngageMs = stamp.Ms;
    gateIn.LastEngageTarget = stamp.Target;
    gateIn.RequestedTarget = apTarget->formID;
    gateIn.EngineTargetAliveStanding =
        pEngineTarget != nullptr && pEngineTarget != apTarget && !pEngineTarget->IsDead() &&
        !pEngineTarget->actorState.IsBleedingOut() &&
        !m_world.GetDownedStateService().IsActorDowned(pEngineTarget->formID);

    const auto gate = RfabCompat::EvaluateCoopEngageGate(gateIn);
    if (gate.BlockedFlip)
    {
        ++g_engageFlipBlockedTotal;
        spdlog::debug("[coop-aggro] flip-block npc={:X} keep={:X} skip={:X} ageMs={}", apNpc->formID,
                      pEngineTarget ? pEngineTarget->formID : 0u, apTarget->formID, nowMs - stamp.Ms);
        return;
    }
    if (gate.RefreshLockOnly)
    {
        auto& refreshComp = m_world.emplace_or_replace<CombatComponent>(aNpcEntity, apTarget->formID);
        refreshComp.Timer = 4.0f;
        return;
    }

    stamp.Ms = nowMs;
    stamp.Target = apTarget->formID;

    auto& combatComp = m_world.emplace_or_replace<CombatComponent>(aNpcEntity, apTarget->formID);
    combatComp.Timer = 4.0f;
    if (auto* pExt = apNpc->GetExtension())
        pExt->SetCombatTargetLock(true);
    apNpc->SetCombatTargetEx(apTarget);
    const bool wasInCombat = apNpc->IsInCombat();
    // Also re-issue the native combat start when the engine still tracks a different target: with only a
    // controller-level SetCombatTargetEx the native combatTarget stayed stale and the NPC chased without
    // ever swinging its weapon.
    if (!wasInCombat || apNpc->GetCombatTarget() != apTarget)
        apNpc->StartCombat(apTarget);
    const auto* pTargetExt = apTarget->GetExtension();
    const bool isPlayerSummon = apTarget->IsPlayerSummon() || (pTargetExt && pTargetExt->IsPlayerSummonFlag());
    const char* targetKind = "npc";
    if (pTargetExt && pTargetExt->IsRemotePlayer())
        targetKind = "remote-player";
    else if (pTargetExt && pTargetExt->IsLocalPlayer())
        targetKind = "local-player";
    else if (isPlayerSummon)
        targetKind = "player-summon";
    const float dx = apNpc->position.x - apTarget->position.x;
    const float dy = apNpc->position.y - apTarget->position.y;
    const float dz = apNpc->position.z - apTarget->position.z;
    const bool npcDrawn = apNpc->actorState.IsWeaponDrawn();
    const TESForm* pWeapR = apNpc->GetEquippedWeapon(1);
    const TESForm* pWeapL = apNpc->GetEquippedWeapon(0);
    spdlog::info("[coop-aggro] {} npc={:X} was={} -> target={:X} ({}) dist={:.0f} drawn={} weapR={:X} weapL={:X}",
                 apReason, apNpc->formID, wasInCombat ? "in-combat" : "calm", apTarget->formID, targetKind,
                 std::sqrt(dx * dx + dy * dy + dz * dz), npcDrawn,
                 pWeapR ? pWeapR->formID : 0u, pWeapL ? pWeapL->formID : 0u);

    // v3.2.8: an engaged NPC with nothing to swing at (weapR/weapL == 0 in the line above) produces no
    // CombatAction, so it walks at the player forever — that is what the weapR field was added for, and
    // here it finally gets an action. Only the unarmed case is repaired from this 750 ms scan; the
    // draw-flag refresh stays on the ownership grant so healthy fighters are never poked.
    apNpc->ReassertEquippedWeapon("coop-aggro", true, false);
}
void CombatService::RunTargetUpdates(const float acDelta) const noexcept
{
    if (!m_transport.IsConnected() || acDelta <= 0.0f)
        return;

    const auto view = m_world.view<FormIdComponent, CombatComponent>();
    const auto& downedService = m_world.GetDownedStateService();

    Vector<entt::entity> toRemove{};

    for (const auto entity : view)
    {
        auto& combatComponent = view.get<CombatComponent>(entity);
        combatComponent.Timer -= acDelta;

        if (combatComponent.Timer <= 0.f)
        {
            toRemove.push_back(entity);
            continue;
        }

        auto* pTarget = Cast<Actor>(TESForm::GetById(combatComponent.TargetFormId));
        if (!pTarget || pTarget->IsDead() || downedService.IsActorDowned(combatComponent.TargetFormId))
        {
            toRemove.push_back(entity);
            continue;
        }

        const auto& formIdComponent = view.get<FormIdComponent>(entity);
        auto* pActor = Cast<Actor>(TESForm::GetById(formIdComponent.Id));
        if (!pActor || pActor->IsDead() || !pActor->IsInCombat())
        {
            toRemove.push_back(entity);
            continue;
        }
    }

    for (const auto entity : toRemove)
        m_world.remove<CombatComponent>(entity);

    // Symmetric co-op proximity aggro wakeup + in-combat threat re-evaluation (every 750 ms):
    // Skyrim's native Aggro Radius Behavior primarily evaluates 0x14 rather than 0xFF00xxxx clones, so a
    // locally-owned hostile never notices a party peer walking right up to it on its own. Two blind spots made
    // peers effectively invisible to enemies:
    //  1) Calm NPCs were woken, but NPCs already `IsInCombat()` (fighting the local player 40 m away, a follower,
    //     a summon, another NPC, or stuck in a lost-target search) were skipped forever.
    //  2) Remote-peer damage never reached CombatService::OnHitEvent on the owner's client: it is applied via
    //     ActorValueService (ForceActorValue), not Actor::DamageActor. ActorValueService now routes player-sourced
    //     health deltas through HitEvent so the same smart threat policy runs for peer hits.
    // The in-combat branch applies RfabCompat::ShouldSwitchCoopCombatTarget exactly like hits: pull aggro onto a
    // nearby human peer or player summon when the current target is lost/dead/downed or significantly farther (220u margin), while still
    // skipping sleeping/furniture Draugr, ethereal/statue actors (`IsGhost`), scenes, sneaking and downed targets.
    static float s_peerProximityScanAccumSec = 0.0f;
    s_peerProximityScanAccumSec += acDelta;
    if (s_peerProximityScanAccumSec < 0.75f)
        return;
    s_peerProximityScanAccumSec = 0.0f;
    PlayerCharacter* pLocalPlayer = PlayerCharacter::Get();
    if (!pLocalPlayer)
        return;
    TiltedPhoques::Vector<uint32_t> aggroTargetFormIds;
    m_world.GetRfabAdapterService().CollectPartyAggroTargetActorFormIds(aggroTargetFormIds);

    auto calcDist = [](const Actor* a, const Actor* b) noexcept -> float
    {
        if (!a || !b)
            return 0.0f;
        const float dx = a->position.x - b->position.x;
        const float dy = a->position.y - b->position.y;
        const float dz = a->position.z - b->position.z;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    };
    uint32_t scannedNpcs = 0, inCombatNpcs = 0, wokeNpcs = 0, retargetedNpcs = 0, furnitureNpcs = 0;
    float nearestTargetDist = 1.0e9f;
    // v3.2.7: per-NPC combat snapshot for the 30 s summary - meleeAttackState, weapon-draw flag
    // and AI-process liveness of the nearest fighting NPCs distinguish "AI process dead" from
    // "attack state stuck" from "weapon sheathed" without a debugger (field: hands-down bandits).
    struct FightDetail
    {
        float Dist;
        uint32_t FormId;
        uint32_t Melee;
        bool Drawn;
        bool Proc;
    };
    TiltedPhoques::Vector<FightDetail> fightDetails;
    auto localActors = m_world.view<FormIdComponent, LocalComponent>();
    for (const entt::entity npcEntity : localActors)
    {
        const uint32_t npcFormId = localActors.get<FormIdComponent>(npcEntity).Id;
        if (npcFormId == 0 || npcFormId == 0x14)
            continue;
        Actor* pNpc = Cast<Actor>(TESForm::GetById(npcFormId));
        if (!pNpc || !pNpc->GetNiNode() || pNpc->IsStillLoading() || pNpc->IsDeleted())
            continue;
        const auto* pNpcExt = pNpc->GetExtension();
        const bool isNpcPlayer = pNpcExt && pNpcExt->IsPlayer();
        const bool isTeammateOrCommanded =
            pNpc->IsPlayerTeammate() || pNpc->IsPlayerSummon() || pNpc->IsCommandedActor();
        if (pNpc->IsDead() || isNpcPlayer || isTeammateOrCommanded)
            continue;
        // v3.2.6: only ghost/scene actors leave the scan. Furniture-seated actors used to be skipped
        // on EVERY scan (559 skip lines for E5F77 through the whole Fort Greymoor fight), which
        // blocked both the wake and the retarget paths — a seated bandit never received the
        // vanilla-style "leave the seat and fight" command when a peer walked up. Seated hostiles now
        // fall through to the wake gate (ShouldWakeLocalHostileNpcForPeer no longer blocks furniture)
        // and StartCombatEx lets the engine interrupt the furniture package.
        const bool rSkipGhostScene = pNpc->IsGhost() || pNpc->IsSpeakingInScene();
        const bool rInFurniture = pNpc->GetOccupiedFurniture() != nullptr;
        if (rSkipGhostScene || rInFurniture)
        {
            static std::unordered_map<uint32_t, uint64_t> s_skipLogMs;
            const uint64_t skipNowMs = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now().time_since_epoch())
                    .count());
            auto& lastSkipMs = s_skipLogMs[pNpc->formID];
            if (rSkipGhostScene && skipNowMs - lastSkipMs >= 5000)
            {
                lastSkipMs = skipNowMs;
                spdlog::info("[coop-aggro] skip npc={:X} ghost={} furniture={} scene={}", pNpc->formID,
                             pNpc->IsGhost(), rInFurniture, pNpc->IsSpeakingInScene());
            }
            if (rSkipGhostScene)
                continue;
            ++furnitureNpcs;
        }
        ++scannedNpcs;
        const bool npcInCombat = pNpc->IsInCombat();
        inCombatNpcs += npcInCombat ? 1u : 0u;
        if (npcInCombat)
        {
            fightDetails.push_back(FightDetail{
                calcDist(pNpc, pLocalPlayer),
                npcFormId,
                CoopAnimationState::GetMeleeAttackState(pNpc->actorState.flags1),
                pNpc->actorState.IsWeaponDrawn(),
                pNpc->currentProcess != nullptr});
        }
        Actor* pCurrentTarget = nullptr;
        if (npcInCombat && pNpc->pCombatController && pNpc->pCombatController->targetHandle != 0)
            pCurrentTarget = Cast<Actor>(TESObjectREFR::GetByHandle(pNpc->pCombatController->targetHandle));
        if (npcInCombat && !pCurrentTarget)
            pCurrentTarget = pNpc->GetCombatTarget();
        if (pCurrentTarget && (pCurrentTarget->IsDeleted() || pCurrentTarget->IsStillLoading()))
            pCurrentTarget = nullptr;

        // Native AI target telemetry: log only when an in-combat NPC's engine target changes. This is
        // the evidence needed to explain mid-fight weapon sheathing (the draw flag flipped with no coop
        // path involved): target -> 0 means the engine dropped/left combat, a switch means retarget
        // churn. Rate of change is bounded by the 750ms scan itself; low noise by design.
        if (npcInCombat)
        {
            static std::unordered_map<uint32_t, uint32_t> s_lastAiTarget;
            const uint32_t curTargetId = pCurrentTarget ? pCurrentTarget->formID : 0;
            const auto itTarget = s_lastAiTarget.find(pNpc->formID);
            if (itTarget == s_lastAiTarget.end())
                s_lastAiTarget.emplace(pNpc->formID, curTargetId);
            else if (itTarget->second != curTargetId)
            {
                // v3.2.9: slot 0 = left hand, slot 1 = right hand, plus the animation type so a melee
                // weapon restored into the off hand (the 3.2.8 defect) is visible in one line.
                const TESForm* pTeleR = pNpc->GetEquippedWeapon(1);
                const TESForm* pTeleL = pNpc->GetEquippedWeapon(0);
                const auto* pTeleRWeap = Cast<TESObjectWEAP>(pTeleR);
                const auto* pTeleLWeap = Cast<TESObjectWEAP>(pTeleL);
                spdlog::info(
                    "[RFAB AItarget] npc {:X} target {:X} -> {:X} hostile={} drawn={} combat={} weapR={:X}(t{}) weapL={:X}(t{})",
                    pNpc->formID, itTarget->second, curTargetId,
                    pCurrentTarget ? pNpc->IsHostileToActor(pCurrentTarget) : false,
                    pNpc->actorState.IsWeaponDrawn(), npcInCombat, pTeleR ? pTeleR->formID : 0u,
                    pTeleRWeap ? pTeleRWeap->GetAnimationType() : 0xFFu, pTeleL ? pTeleL->formID : 0u,
                    pTeleLWeap ? pTeleLWeap->GetAnimationType() : 0xFFu);
                itTarget->second = curTargetId;
            }
        }
        const bool hasTargetLock = m_world.any_of<CombatComponent>(npcEntity) || (pNpcExt && pNpcExt->HasCombatTargetLock());
        const bool currentTargetDeadOrDowned =
            !pCurrentTarget || pCurrentTarget->IsDead() || pCurrentTarget->actorState.IsBleedingOut() ||
            downedService.IsActorDowned(pCurrentTarget->formID);

        // The human-peer scan list does not contain this clients local player (0x14). When the current
        // remote target goes down, choose from the full standing co-op snapshot so a nearby local player,
        // human peer or player summon can take aggro on this scan instead of waiting for native AI / target-lock expiry.
        if (npcInCombat && currentTargetDeadOrDowned)
        {
            GamePtr<Actor> spReplacement = m_world.GetRfabAdapterService().FindBestStandingPlayerTargetFor(pNpc);
            if (spReplacement)
            {
                RfabCompat::CoopAggroDecisionInput decision{};
                decision.IsHitteeValidNpc = true;
                decision.IsHitterPlayer = true;
                decision.HasActiveTargetLock = hasTargetLock;
                decision.IsHitteeInCombat = true;
                decision.HasValidCurrentTarget = (pCurrentTarget != nullptr);
                decision.IsCurrentTargetDeadOrDowned = true;
                decision.DistToCurrentTarget = calcDist(pNpc, pCurrentTarget);
                decision.DistToAttacker = calcDist(pNpc, spReplacement.Get());
                if (RfabCompat::ShouldSwitchCoopCombatTarget(decision))
                {
                    EngageCoopCombatTarget(
                        pNpc,
                        spReplacement.Get(),
                        npcEntity,
                        pCurrentTarget ? "downed-target-retarget" : "lost-target-retarget");
                    ++retargetedNpcs;
                    continue;
                }
            }
        }
        for (const uint32_t targetFormId : aggroTargetFormIds)
        {
            Actor* pTarget = Cast<Actor>(TESForm::GetById(targetFormId));
            if (!pTarget || !pTarget->GetNiNode() || pTarget->IsStillLoading() || pTarget->IsDeleted())
                continue;
            const auto* pTargetExt = pTarget->GetExtension();
            const bool isPlayerSummon =
                pTarget->IsPlayerSummon() || (pTargetExt && pTargetExt->IsPlayerSummonFlag());
            const bool isRemoteHumanPlayer = pTargetExt && pTargetExt->IsRemotePlayer() && !isPlayerSummon;
            if (!isPlayerSummon && !isRemoteHumanPlayer)
                continue;
            if (pTarget->GetWorldSpace() != pNpc->GetWorldSpace())
                continue;
            if (!pNpc->GetWorldSpace() && pTarget->parentCell != pNpc->parentCell)
                continue;
            const float dx = pTarget->position.x - pNpc->position.x;
            const float dy = pTarget->position.y - pNpc->position.y;
            const float absDz = std::abs(pTarget->position.z - pNpc->position.z);
            const float planarDistSq = dx * dx + dy * dy;
            const float planarDist = std::sqrt(planarDistSq);
            if (planarDist < nearestTargetDist)
                nearestTargetDist = planarDist;
            // v3.2.7: 570 u (~8 m) left calm bandits outside the wake radius for whole fights
            // (field log: nearest often 1600-9600 while the player stood in the courtyard).
            // 2000 u (~34 m) covers a fort courtyard; z stays 220 (contract-pinned floor split).
            if (planarDistSq > (2000.0f * 2000.0f) || absDz > 220.0f)
                continue;
            const bool targetDeadOrDowned =
                pTarget->IsDead() || pTarget->actorState.IsBleedingOut() || downedService.IsActorDowned(targetFormId);
            // Check hostility against the exact human or summon that would receive aggro. Owner-borrowed
            // hostility is deliberately NOT OR-ed in (rfab_v319 contract): the wake must reflect the NPC's
            // real attitude to this exact peer; wake-block diagnostics expose any exact-target misses.
            const bool hostileToTarget = pNpc->IsHostileToActor(pTarget);

            // Proximity-wake gate diagnostics: a calm NPC in range that still will not wake gets a throttled
            // reason line (historically woke=0 with no explanation), and the 30 s summary carries the nearest
            // candidate distance so a radius problem is visible without a debugger.
            if (!npcInCombat &&
                (!hostileToTarget || targetDeadOrDowned || pTarget->actorState.IsSneaking() || pTarget->IsGhost()))
            {
                static std::unordered_map<uint32_t, uint64_t> s_wakeBlockLogMs;
                const uint64_t nowMs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                                 std::chrono::steady_clock::now().time_since_epoch())
                                                                 .count());
                auto& lastMs = s_wakeBlockLogMs[pNpc->formID];
                if (nowMs - lastMs >= 5000)
                {
                    lastMs = nowMs;
                    spdlog::info(
                        "[coop-aggro] wake-block npc={:X} target={:X} hostile={} downed={} sneaking={} ghost={} dist={:.0f}",
                        pNpc->formID, pTarget->formID, hostileToTarget, targetDeadOrDowned,
                        pTarget->actorState.IsSneaking(), pTarget->IsGhost(), planarDist);
                }
            }
            if (!hostileToTarget)
                continue;
            // The peer must be a usable target for both the calm wake and the in-combat retarget below.
            if (targetDeadOrDowned || pTarget->actorState.IsSneaking() || pTarget->IsGhost())
                continue;
            if (!npcInCombat)
            {
                if (!CoopWorldStabilizer::ShouldWakeLocalHostileNpcForPeer(
                        pNpc->IsDead(),
                        npcInCombat,
                        isNpcPlayer,
                        isTeammateOrCommanded,
                        pNpc->IsGhost(),
                        pNpc->GetOccupiedFurniture() != nullptr,
                        pNpc->IsSpeakingInScene(),
                        hostileToTarget,
                        targetDeadOrDowned,
                        pTarget->actorState.IsSneaking(),
                        pTarget->IsGhost(),
                        planarDistSq,
                        absDz))
                    continue;
                pNpc->StartCombatEx(pTarget);
                ++wokeNpcs;
                spdlog::info("[coop-aggro] proximity-wake npc={:X} -> target={:X} summon={} dist={:.0f} hostileToTarget={}",
                             pNpc->formID, pTarget->formID, isPlayerSummon, std::sqrt(planarDistSq), hostileToTarget);
                break;
            }
            // Already fighting somebody: let a nearby human or player summon pull aggro from a lost/downed target.
            RfabCompat::CoopAggroDecisionInput decision{};
            decision.IsHitteeValidNpc = true;
            decision.IsHitteeRemote = false;
            decision.IsHitteeDead = false;
            decision.IsHitterPlayer = true;
            decision.IsHitterDowned = targetDeadOrDowned;
            decision.HasActiveTargetLock = hasTargetLock;
            decision.IsHitteeInCombat = true;
            decision.HasValidCurrentTarget = (pCurrentTarget != nullptr);
            decision.IsCurrentTargetDeadOrDowned = currentTargetDeadOrDowned;
            decision.DistToCurrentTarget = calcDist(pNpc, pCurrentTarget);
            decision.DistToAttacker = calcDist(pNpc, pTarget);
            if (!RfabCompat::ShouldSwitchCoopCombatTarget(decision))
                continue;
            EngageCoopCombatTarget(pNpc, pTarget, npcEntity, "proximity-retarget");
            ++retargetedNpcs;
            break;
        }
    }
    // Probe pass: actors that carry a FormId but are NOT in the local-owner view. The main scan
    // above never sees them (observed: localNpcs 12 -> 3 while the player watched ~8 bandits, only
    // two of them fighting). Sample their engine state and log every change: combat, native target,
    // hostility, draw state and scene lock - this distinguishes scene-locked, non-hostile and
    // combat-churned bandits without guessing.
    {
        static std::unordered_map<uint32_t, uint64_t> s_lastAiProbe;
        auto allFormActors = m_world.view<FormIdComponent>();
        for (const entt::entity probeEntity : allFormActors)
        {
            if (m_world.any_of<LocalComponent, RemoteComponent>(probeEntity))
                continue;
            const uint32_t probeFormId = allFormActors.get<FormIdComponent>(probeEntity).Id;
            if (probeFormId == 0 || probeFormId == 0x14)
                continue;
            Actor* pProbeActor = Cast<Actor>(TESForm::GetById(probeFormId));
            if (!pProbeActor || pProbeActor->IsDeleted() || pProbeActor->IsStillLoading())
                continue;
            Actor* pProbeTarget = nullptr;
            if (pProbeActor->pCombatController && pProbeActor->pCombatController->targetHandle != 0)
                pProbeTarget = Cast<Actor>(TESObjectREFR::GetByHandle(pProbeActor->pCombatController->targetHandle));
            if (!pProbeTarget)
                pProbeTarget = pProbeActor->GetCombatTarget();
            const uint32_t probeTargetId = pProbeTarget ? pProbeTarget->formID : 0;
            const uint64_t probeState =
                (static_cast<uint64_t>(probeTargetId) << 8) |
                (static_cast<uint64_t>(pProbeActor->IsInCombat() ? 1 : 0) << 2) |
                (static_cast<uint64_t>(pProbeActor->actorState.IsWeaponDrawn() ? 1 : 0) << 1) |
                (pProbeTarget && pProbeActor->IsHostileToActor(pProbeTarget) ? 1u : 0u);
            auto itProbe = s_lastAiProbe.find(probeFormId);
            if (itProbe == s_lastAiProbe.end())
                s_lastAiProbe.emplace(probeFormId, probeState);
            else if (itProbe->second != probeState)
            {
                itProbe->second = probeState;
                spdlog::info("[RFAB AIprobe] npc {:X} combat={} target={:X} hostile={} drawn={} scene={}",
                             probeFormId, pProbeActor->IsInCombat(), probeTargetId,
                             pProbeTarget ? pProbeActor->IsHostileToActor(pProbeTarget) : false,
                             pProbeActor->actorState.IsWeaponDrawn(), pProbeActor->IsSpeakingInScene());
            }
        }
    }
    static float s_peerScanSummaryAccumSec = 0.0f;
    s_peerScanSummaryAccumSec += 0.75f;
    if (s_peerScanSummaryAccumSec >= 30.0f)
    {
        s_peerScanSummaryAccumSec = 0.0f;
        // v3.2.7: attach the 3 nearest fighting NPCs as ID:melee/drawn/proc (meleeAttackState,
        // weapon-drawn flag, AI-process present) so a hands-down bandit is diagnosable from one line.
        std::string fightSummary = "-";
        if (!fightDetails.empty())
        {
            const size_t fightShowCount = fightDetails.size() < 3 ? fightDetails.size() : 3;
            std::partial_sort(
                fightDetails.begin(), fightDetails.begin() + fightShowCount, fightDetails.end(),
                [](const FightDetail& a, const FightDetail& b) { return a.Dist < b.Dist; });
            fightSummary.clear();
            for (size_t i = 0; i < fightShowCount; ++i)
            {
                if (i > 0)
                    fightSummary += ',';
                char entry[48];
                std::snprintf(
                    entry, sizeof(entry), "%X:%u/%u/%u", fightDetails[i].FormId, fightDetails[i].Melee,
                    fightDetails[i].Drawn ? 1u : 0u, fightDetails[i].Proc ? 1u : 0u);
                fightSummary += entry;
            }
        }
        spdlog::info(
            "[coop-aggro] scan targets={} localNpcs={} inCombat={} woke={} retargeted={} furniture={} flipBlocked={} nearest={:.0f} fight={}",
            aggroTargetFormIds.size(), scannedNpcs, inCombatNpcs, wokeNpcs, retargetedNpcs, furnitureNpcs,
            g_engageFlipBlockedTotal, nearestTargetDist, fightSummary);
    }
}
