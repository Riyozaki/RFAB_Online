#include <TiltedOnlinePCH.h>

#include <Services/CharacterService.h>

#include <Actor.h>
#include <Components.h>
#include <World.h>
#include <Games/References.h>
#include <Events/ActorRemovedEvent.h>

#include <chrono>

// v3.2.6: local-ownership grace window for transient NiNode flickers (armor equip, facegen
// rebuild, cell-seam crossing). ActorRemovedEvent fires on those 1-frame drops as well, and an
// immediate CancelServerAssignment produced the assign->cancel->relinquish loops of the 04.12.2026
// session log (received local actor -> cancel 28-800 ms later, DC59A x4; DC59E claim -> relinquish
// in 14 ms). First event: mark the entity and wait 1200 ms. Re-entry / OnUpdate sweep: NiNode
// recovered -> ownership survives; window expired -> the real cancellation runs.
// Kept out of CharacterService.cpp on purpose: rfab_v300_phase5 pins that coordinator below
// 2900 lines (modular-decomposition contract).

namespace
{
uint64_t SteadyNowMs() noexcept
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}
} // namespace

bool CharacterService::TryHandleLocalActorRemoval(entt::entity aEntity, uint32_t aFormId) noexcept
{
    const uint64_t nowMs = SteadyNowMs();
    if (!m_world.all_of<PendingLocalRemovalComponent>(aEntity))
    {
        m_world.emplace<PendingLocalRemovalComponent>(aEntity).DeadlineMs = nowMs + 1200;
        spdlog::info("[RFAB owner] defer-removal npc={:X} (transient NiNode flicker window 1200 ms)", aFormId);
        return false;
    }

    auto& mark = m_world.get<PendingLocalRemovalComponent>(aEntity);
    Actor* pLive = Cast<Actor>(TESForm::GetById(aFormId));
    const bool recovered = pLive && pLive->GetNiNode() && !pLive->IsStillLoading() && !pLive->IsDeleted();
    if (recovered && mark.DeadlineMs != 0)
    {
        m_world.remove<PendingLocalRemovalComponent>(aEntity);
        spdlog::info("[RFAB owner] flicker-recovered npc={:X} (ownership kept)", aFormId);
        return false;
    }
    if (mark.DeadlineMs != 0 && nowMs < mark.DeadlineMs)
        return false; // still inside the grace window and not recovered: wait for the next event/tick

    m_world.remove<PendingLocalRemovalComponent>(aEntity);
    spdlog::info("[RFAB owner] cancel-after-grace npc={:X}", aFormId);
    return true; // caller performs the real CancelServerAssignment
}

void CharacterService::SweepLocalRemovalGrace() noexcept
{
    Vector<entt::entity> recovered;
    Vector<entt::entity> expired;
    for (const auto entity : m_world.view<PendingLocalRemovalComponent, LocalComponent>())
    {
        const auto& mark = m_world.get<PendingLocalRemovalComponent>(entity);
        const auto* pForm = m_world.try_get<FormIdComponent>(entity);
        Actor* pActor = pForm ? Cast<Actor>(TESForm::GetById(pForm->Id)) : nullptr;
        const bool alive3d = pActor && pActor->GetNiNode() && !pActor->IsStillLoading() && !pActor->IsDeleted();
        const uint64_t nowMs = SteadyNowMs();
        if (alive3d && mark.DeadlineMs != 0)
            recovered.push_back(entity);
        else if (mark.DeadlineMs == 0 || nowMs >= mark.DeadlineMs)
            expired.push_back(entity);
    }

    for (const entt::entity entity : recovered)
    {
        if (m_world.valid(entity) && m_world.all_of<PendingLocalRemovalComponent>(entity))
            m_world.remove<PendingLocalRemovalComponent>(entity);
        const auto* pForm = m_world.try_get<FormIdComponent>(entity);
        spdlog::info("[RFAB owner] flicker-recovered npc={:X} (ownership kept, sweep)", pForm ? pForm->Id : 0u);
    }

    for (const entt::entity entity : expired)
    {
        if (!m_world.valid(entity) || !m_world.all_of<FormIdComponent, LocalComponent>(entity))
        {
            if (m_world.valid(entity) && m_world.all_of<PendingLocalRemovalComponent>(entity))
                m_world.remove<PendingLocalRemovalComponent>(entity);
            continue;
        }
        const uint32_t formId = m_world.get<FormIdComponent>(entity).Id;
        if (m_world.all_of<PendingLocalRemovalComponent>(entity))
            m_world.get<PendingLocalRemovalComponent>(entity).DeadlineMs = 0; // expired: real cancel on re-entry
        spdlog::info("[RFAB owner] grace-expired -> cancel npc={:X}", formId);
        OnActorRemoved(ActorRemovedEvent(formId));
    }
}
