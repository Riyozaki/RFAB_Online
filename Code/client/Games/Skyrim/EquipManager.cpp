#include <TiltedOnlinePCH.h>

#include <EquipManager.h>
#include <Games/References.h>
#include <Games/Overrides.h>
#include <CoopEquipGuard.h>
#include <CoopWorldStabilizer.h>
#include "RfabWeaponPreference.h" // v3.2.12 (C2)
#include <Games/Skyrim/Forms/TESObjectWEAP.h>

#include <Events/EquipmentChangeEvent.h>
#include <chrono>
#include <unordered_map>

#include <World.h>

#include <Games/Skyrim/Forms/TESAmmo.h>
#include <AI/AIProcess.h>
#include <Games/Skyrim/Misc/MiddleProcess.h>
#include <DefaultObjectManager.h>

struct BGSEquipSlot : TESForm
{
};

struct EquipData
{
    ExtraDataList* pExtraDataList; // 0
    int32_t count;                 // 8
    BGSEquipSlot* pSlot;           // 10
    BGSEquipSlot* pSlotToReplace;  // 18
    bool bQueueEquip;
    bool bForceEquip;
    bool bPlaySound;
    bool bApplyNow;
    bool bUnk1;
};
static_assert(sizeof(EquipData) == 0x28);

struct MagicEquipData
{
    BGSEquipSlot* pEquipSlot;
    bool bQueueEquip;
    bool bForceEquip;
};
static_assert(sizeof(MagicEquipData) == 0x10);

struct ShoutEquipData
{
    void* pUnk1;
    bool bUnk2;
};
static_assert(sizeof(MagicEquipData) == 0x10);

TP_THIS_FUNCTION(TEquip, void*, EquipManager, Actor* apActor, TESForm* apItem, EquipData* apData);
TP_THIS_FUNCTION(TUnEquip, void*, EquipManager, Actor* apActor, TESForm* apItem, EquipData* apData);
TP_THIS_FUNCTION(TEquipSpell, void*, EquipManager, Actor* apActor, TESForm* apSpell, MagicEquipData* apData);
TP_THIS_FUNCTION(TUnEquipSpell, void*, EquipManager, Actor* apActor, TESForm* apSpell, MagicEquipData* apData);
TP_THIS_FUNCTION(TEquipShout, void*, EquipManager, Actor* apActor, TESForm* apShout, ShoutEquipData* apData);
TP_THIS_FUNCTION(TUnEquipShout, void*, EquipManager, Actor* apActor, TESForm* apShout, ShoutEquipData* apData);

TUnEquip* RealUnEquip = nullptr;
TEquip* RealEquip = nullptr;
TEquipSpell* RealEquipSpell = nullptr;
TUnEquipSpell* RealUnEquipSpell = nullptr;
TEquipShout* RealEquipShout = nullptr;
TUnEquipShout* RealUnEquipShout = nullptr;
namespace
{
// The engine can ask for the same unequip again and again on one thread (see CoopEquipGuard.h), so the count is per thread
thread_local CoopEquipGuard::UnequipRetryGuard s_unequipRetryGuard;
uint64_t SteadyMilliseconds() noexcept
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
} // namespace

EquipManager* EquipManager::Get() noexcept
{
    POINTER_SKYRIMSE(EquipManager*, s_singleton, 514494);

    return *s_singleton.Get();
}

void* EquipManager::Equip(Actor* apActor, TESForm* apItem, ExtraDataList* apExtraDataList, int aCount, TESForm* apSlot, bool abQueueEquip, bool abForceEquip, bool abPlaySound, bool abApplyNow)
{
    if (!apActor)
        return nullptr;
    if (!apItem || apActor->IsDeleted() || !apActor->currentProcess)
        return nullptr;

    TP_THIS_FUNCTION(TEquipInternal, void*, EquipManager, Actor* apActor, TESForm* apItem, ExtraDataList* apExtraDataList, int aCount, TESForm* apSlot, bool abQueueEquip, bool abForceEquip, bool abPlaySound, bool abApplyNow);
    POINTER_SKYRIMSE(TEquipInternal, s_equipFunc, 37938);

    ScopedEquipOverride equipOverride;

    spdlog::debug("Call Actor[{:X}]::Equip(), item id: {:X}, extra data? {}, count: {}", apActor->formID, apItem->formID, (bool)apExtraDataList, aCount);

    return TiltedPhoques::ThisCall(s_equipFunc, this, apActor, apItem, apExtraDataList, aCount, apSlot, abQueueEquip, abForceEquip, abPlaySound, abApplyNow);
}

void* EquipManager::UnEquip(Actor* apActor, TESForm* apItem, ExtraDataList* apExtraDataList, int aCount, TESForm* apSlot, bool abQueueEquip, bool abForceEquip, bool abPlaySound, bool abApplyNow, TESForm* apSlotToReplace)
{
    if (!apActor || !apItem || apActor->IsDeleted() || !apActor->currentProcess)
        return nullptr;

    TP_THIS_FUNCTION(TUnEquipInternal, void*, EquipManager, Actor* apActor, TESForm* apItem, ExtraDataList* apExtraDataList, int aCount, TESForm* apSlot, bool abQueueEquip, bool abForceEquip, bool abPlaySound, bool abApplyNow, TESForm* apSlotToReplace);
    POINTER_SKYRIMSE(TUnEquipInternal, s_unequipFunc, 37945);

    ScopedEquipOverride equipOverride;

    spdlog::debug("Call Actor[{:X}]::UnEquip(), item id: {:X}, extra data? {}, count: {}", apActor->formID, apItem->formID, (bool)apExtraDataList, aCount);

    return TiltedPhoques::ThisCall(s_unequipFunc, this, apActor, apItem, apExtraDataList, aCount, apSlot, abQueueEquip, abForceEquip, abPlaySound, abApplyNow, apSlotToReplace);
}

void* EquipManager::EquipSpell(Actor* apActor, TESForm* apSpell, uint32_t aSlotId)
{
    if (!apActor || !apSpell || apActor->IsDeleted() || !apActor->currentProcess)
        return nullptr;

    TP_THIS_FUNCTION(TEquipSpellInternal, void*, EquipManager, Actor*, TESForm*, uint32_t);
    POINTER_SKYRIMSE(TEquipSpellInternal, s_equipFunc, 37940);

    ScopedEquipOverride equipOverride;

    return TiltedPhoques::ThisCall(s_equipFunc, this, apActor, apSpell, aSlotId);
}

void* EquipManager::UnEquipSpell(Actor* apActor, TESForm* apSpell, uint32_t aSlotId)
{
    if (!apActor || !apSpell || apActor->IsDeleted() || !apActor->currentProcess)
        return nullptr;

    TP_THIS_FUNCTION(TUnEquipSpellInternal, void*, EquipManager, Actor*, TESForm*, uint32_t);
    POINTER_SKYRIMSE(TUnEquipSpellInternal, s_unequipFunc, 37947);

    ScopedEquipOverride equipOverride;

    return TiltedPhoques::ThisCall(s_unequipFunc, this, apActor, apSpell, aSlotId);
}

void* EquipManager::EquipShout(Actor* apActor, TESForm* apShout)
{
    if (!apActor || !apShout || apActor->IsDeleted() || !apActor->currentProcess)
        return nullptr;

    TP_THIS_FUNCTION(TEquipShoutInternal, void*, EquipManager, Actor*, TESForm*);
    POINTER_SKYRIMSE(TEquipShoutInternal, s_equipFunc, 37941);

    ScopedEquipOverride equipOverride;

    return TiltedPhoques::ThisCall(s_equipFunc, this, apActor, apShout);
}

void* EquipManager::UnEquipShout(Actor* apActor, TESForm* apShout)
{
    if (!apActor || !apShout || apActor->IsDeleted() || !apActor->currentProcess)
        return nullptr;

    TP_THIS_FUNCTION(TUnEquipShoutInternal, void*, EquipManager, Actor*, TESForm*);
    POINTER_SKYRIMSE(TUnEquipShoutInternal, s_unequipFunc, 37948);

    ScopedEquipOverride equipOverride;

    return TiltedPhoques::ThisCall(s_unequipFunc, this, apActor, apShout);
}

void EquipManager::UnequipAll(Actor* apActor)
{
    if (!apActor || apActor->IsDeleted() || !apActor->currentProcess)
        return;

    TP_THIS_FUNCTION(TUnEquipAll, void, EquipManager, Actor*);
    POINTER_SKYRIMSE(TUnEquipAll, s_unequipAll, 37943);

    ScopedEquipOverride equipOverride;

    TiltedPhoques::ThisCall(s_unequipAll, this, apActor);
}

// v3.2.6: per (actor,item) timestamp of the last REPORTED equip on this client — UnEquipHook
// uses it to refuse engine-initiated unequips of items we just put on. Stale incoming inventory
// and outfit sweeps were auto-unequipping the fresh weapon within milliseconds and re-equipping
// the other one — the perpetual 13985<->13986 swap that left bandits naked mid-fight (04.12 log:
// equip 13986 -> unequip 13986 6 ms later, alternating every 10-50 s).
static std::unordered_map<uint64_t, uint64_t> g_lastEquipReportMs;
static constexpr uint64_t kFreshEquipWindowMs = 1000;

void* TP_MAKE_THISCALL(EquipHook, EquipManager, Actor* apActor, TESForm* apItem, EquipData* apData)
{
    // An equip in between: the unequips around it are not one retry loop
    s_unequipRetryGuard.NoteEquip();
    if (!apActor || !apItem)
        return nullptr;

    const auto pExtension = apActor->GetExtension();
    if (!pExtension)
        return TiltedPhoques::ThisCall(RealEquip, apThis, apActor, apItem, apData);
    if (pExtension->IsRemote())
    {
        spdlog::debug("Actor[{:X}]::Equip(), item form id: {:X}", apActor->formID, apItem->formID);
        if (!ScopedEquipOverride::IsOverriden())
            return nullptr;
    }

    // v3.2.12 (C2): remember deliberate main-hand choices (AI picks, peer-synced states) outside
    // the materialization window; the spawn-window initial equip and RFAB's own template-outfit
    // equips never update the preference (they are exactly what we restore *from*).
    if (apData && apItem->formType == FormType::Weapon &&
        !Actor::Is3DInitializationInProgress(apActor->formID))
    {
        RfabWeaponPreference::NoteWeaponEquipped(apActor->formID, apItem->formID, SteadyMilliseconds());
    }

    // Consumables are "equipped" as well. We don't want this to sync, for several reasons.
    // The right hand item on the server would be overridden by the consumable.
    // Furthermore, the equip action on the other clients would doubly subtract the consumables.
    if (World::IsCreated() && World::IsConnectedCached() && pExtension->IsLocal() && apData && !apItem->IsConsumable() && !apData->bQueueEquip)
    {
        EquipmentChangeEvent evt{};
        evt.ActorId = apActor->formID;
        evt.Count = apData->count;
        evt.ItemId = apItem->formID;
        evt.EquipSlotId = apData->pSlot ? apData->pSlot->formID : 0;
        evt.IsAmmo = apItem->formType == FormType::Ammo;

        World::Get().GetRunner().Trigger(evt);
        if (apActor->formID != 0x14)
            // v3.2.12 (B1): slot + origin identify which writer drove a churn swap (engine AI,
            // RFAB scoped restore, or an applied snapshot) in the next field round.
            spdlog::info("[RFAB EquipSync] reported equip: actor {:X} item {:X} (type {}) count {} slot {:X} origin {}",
                         apActor->formID, apItem->formID, static_cast<uint32_t>(apItem->formType), apData->count,
                         apData->pSlot ? apData->pSlot->formID : 0u,
                         (ScopedEquipOverride::IsOverriden() || ScopedInventoryOverride::IsOverriden()) ? "rfab" : "engine");
        g_lastEquipReportMs[(static_cast<uint64_t>(apActor->formID) << 32) | apItem->formID] = SteadyMilliseconds();
    }

    // v3.2.9: 254 of 341 weapon equips in the 06.12 logs carried count 0 — the form was placed in the
    // slot while the container never held an instance, so the actor had nothing to swing with. Rewriting
    // the call argument (v3.2.6-3.2.8 "count normalized") does not create the instance, which is why
    // `equipitem <same id>` failed while any other weapon worked at once: the other weapon arrived with
    // its own instance. Put the missing instance into the container instead, silently.
    if (apData && apItem->formType == FormType::Weapon)
    {
        if (apData->count <= 0)
        {
            apData->count = CoopWorldStabilizer::NormalizedEquipCount(apData->count);
            spdlog::info("[RFAB EquipFix] weapon equip count normalized to 1: actor {:X} item {:X}",
                         apActor->formID, apItem->formID);
        }

        const int existingCount = static_cast<int>(apActor->GetItemCountInInventory(apItem));
        // A remote-owned actor belongs to its owner: only actors this client owns get instances created.
        if (CoopWorldStabilizer::NeedsWeaponInstanceRepair(true, pExtension->IsLocal(), existingCount))
        {
            const int addCount = CoopWorldStabilizer::NormalizedEquipCount(apData->count);
            // ScopedInventoryOverride keeps the repair local: the container really gets the instance, but
            // HookAddInventoryItem will not raise InventoryChangeEvent / send a packet for it.
            ScopedInventoryOverride invOverride;
            apActor->AddObjectToContainer(reinterpret_cast<TESBoundObject*>(apItem), nullptr, addCount, nullptr);
            spdlog::info("[RFAB EquipFix] weapon instance written into container: actor {:X} item {:X} count {}",
                         apActor->formID, apItem->formID, addCount);
        }
    }


    ScopedUnequipOverride _;

    return TiltedPhoques::ThisCall(RealEquip, apThis, apActor, apItem, apData);
}

void* TP_MAKE_THISCALL(UnEquipHook, EquipManager, Actor* apActor, TESForm* apItem, EquipData* apData)
{
    if (!apActor || !apItem)
        return nullptr;

    const auto pExtension = apActor->GetExtension();
    if (!pExtension)
        return TiltedPhoques::ThisCall(RealUnEquip, apThis, apActor, apItem, apData);

    // v3.2.6: refuse engine-initiated unequips of an item this client just equipped (<1 s ago) on
    // local NPCs — stale inventory/outfit sweeps were ripping gear off within milliseconds (the
    // naked-bandit war). Our own sync-apply paths (scoped overrides) are untouched, players are
    // untouched (deliberate swaps), and the window is short: a genuine later change still lands.
    if (pExtension->IsLocal() && apActor->formID != 0x14 && !ScopedEquipOverride::IsOverriden() &&
        !ScopedInventoryOverride::IsOverriden())
    {
        const uint64_t freshKey = (static_cast<uint64_t>(apActor->formID) << 32) | apItem->formID;
        const auto freshIt = g_lastEquipReportMs.find(freshKey);
        const uint64_t freshNow = SteadyMilliseconds();
        if (freshIt != g_lastEquipReportMs.end() && freshNow >= freshIt->second &&
            freshNow - freshIt->second <= kFreshEquipWindowMs)
        {
            spdlog::info("[RFAB EquipGuard] suppressed fresh-unequip: actor {:X} item {:X} (equipped {} ms ago)",
                         apActor->formID, apItem->formID, freshNow - freshIt->second);
            return nullptr;
        }
        else if (freshIt != g_lastEquipReportMs.end() &&
                 CoopWorldStabilizer::WithinSwapGuardUnequipWindow(freshNow, freshIt->second))
        {
            // v3.2.12 (B2): second-tier guard for the 6-9 s sword <-> shield / mace <-> crossbow
            // reversal cycle measured in the 07.12 field log (EquipGuard even logged the loop:
            // "Unequip of item 12EB6 on actor 543E6 repeated without end"). An NPC may not strip
            // an item it received within this window; scoped RFAB paths never reach this branch.
            spdlog::info("[RFAB EquipGuard] suppressed swap-guard unequip: actor {:X} item {:X} (equipped {} ms ago)",
                         apActor->formID, apItem->formID, freshNow - freshIt->second);
            return nullptr;
        }
    }

    // The ScopedInventoryOverride check is here to allow the item to be unequipped if it is removed
    // Without this check, the game will not accept null as a return, and it'll keep trying to unequip infinitely
    const bool cRefuse = pExtension->IsRemote() && !ScopedEquipOverride::IsOverriden() && !ScopedInventoryOverride::IsOverriden();
    const bool cReport = World::IsCreated() && World::IsConnectedCached() && pExtension->IsLocal() && apData &&
                        !ScopedUnequipOverride::IsOverriden() && !apData->bQueueEquip;

    // The engine does not give up after one refused unequip (item removal, outfit change, a cell unloading around an
    // actor of another player): it asks again until ExtraWorn is gone, and on a local actor every call posts an equipment
    // event. A carriage ride froze the 4.x line exactly like that (262144 queued events in 0.4 s, then nothing).
    // After the second call of a burst the guard lets the engine call through and stops reporting, so the loop ends
    // (CoopEquipGuard.h).
    const auto cDecision = s_unequipRetryGuard.Evaluate(apActor->formID, apItem->formID, SteadyMilliseconds(), cRefuse, cReport);
    if (cDecision.LoopBroken)
        spdlog::warn("[RFAB EquipGuard] Unequip of item {:X} on actor {:X} repeated without end (remote: {}), the loop was broken",
                     apItem->formID,
                     apActor->formID,
                     pExtension->IsRemote());

    if (!cDecision.AllowEngineCall)
    {
        spdlog::debug("Actor[{:X}]::Unequip(), item form id: {:X}, IsOverridden, equip: {}, inventory: {}",
                     apActor->formID,
                     apItem->formID,
                     ScopedEquipOverride::IsOverriden(),
                     ScopedInventoryOverride::IsOverriden());
        return nullptr;
    }

    if (cDecision.EmitNetworkEvent)
    {
        EquipmentChangeEvent evt{};
        evt.ActorId = apActor->formID;
        evt.Count = apData->count;
        evt.ItemId = apItem->formID;
        evt.EquipSlotId = apData->pSlot ? apData->pSlot->formID : 0;
        evt.Unequip = true;
        evt.IsAmmo = apItem->formType == FormType::Ammo;

        World::Get().GetRunner().Trigger(evt);
        // Diagnostics for NPC armour desync ("naked guards"): one line per REPORTED unequip of a non-player actor.
        if (apActor->formID != 0x14)
            // v3.2.12 (B1): slot + origin, mirroring the equip line.
            spdlog::info("[RFAB EquipSync] reported unequip: actor {:X} item {:X} (type {}) count {} slot {:X} origin {}",
                         apActor->formID, apItem->formID, static_cast<uint32_t>(apItem->formType), apData->count,
                         apData->pSlot ? apData->pSlot->formID : 0u,
                         (ScopedEquipOverride::IsOverriden() || ScopedInventoryOverride::IsOverriden()) ? "rfab" : "engine");
    }

    spdlog::debug("UnEquipHook, actor: {:X}", apActor->formID);

    return TiltedPhoques::ThisCall(RealUnEquip, apThis, apActor, apItem, apData);
}

void* TP_MAKE_THISCALL(EquipSpellHook, EquipManager, Actor* apActor, TESForm* apSpell, MagicEquipData* apData)
{
    if (!apActor || !apSpell)
        return nullptr;

    const auto pExtension = apActor->GetExtension();
    if (!pExtension)
        return TiltedPhoques::ThisCall(RealEquipSpell, apThis, apActor, apSpell, apData);
    if (pExtension->IsRemote() && !ScopedEquipOverride::IsOverriden())
        return nullptr;

    if (World::IsCreated() && World::IsConnectedCached() && pExtension->IsLocal() && apData && !apData->bQueueEquip)
    {
        EquipmentChangeEvent evt{};
        evt.ActorId = apActor->formID;
        evt.ItemId = apSpell->formID;
        evt.EquipSlotId = apData->pEquipSlot ? apData->pEquipSlot->formID : 0;
        evt.IsSpell = true;

        World::Get().GetRunner().Trigger(evt);
    }

    ScopedUnequipOverride _;

    return TiltedPhoques::ThisCall(RealEquipSpell, apThis, apActor, apSpell, apData);
}

void* TP_MAKE_THISCALL(UnEquipSpellHook, EquipManager, Actor* apActor, TESForm* apSpell, MagicEquipData* apData)
{
    if (!apActor || !apSpell)
        return nullptr;

    const auto pExtension = apActor->GetExtension();
    if (!pExtension)
        return TiltedPhoques::ThisCall(RealUnEquipSpell, apThis, apActor, apSpell, apData);
    if (pExtension->IsRemote() && !ScopedEquipOverride::IsOverriden())
        return nullptr;

    if (World::IsCreated() && World::IsConnectedCached() && pExtension->IsLocal() && apData && !ScopedUnequipOverride::IsOverriden() && !apData->bQueueEquip)
    {
        EquipmentChangeEvent evt{};
        evt.ActorId = apActor->formID;
        evt.ItemId = apSpell->formID;
        evt.EquipSlotId = apData->pEquipSlot ? apData->pEquipSlot->formID : 0;
        evt.Unequip = true;
        evt.IsSpell = true;

        World::Get().GetRunner().Trigger(evt);
    }

    return TiltedPhoques::ThisCall(RealUnEquipSpell, apThis, apActor, apSpell, apData);
}

void* TP_MAKE_THISCALL(EquipShoutHook, EquipManager, Actor* apActor, TESForm* apShout, ShoutEquipData* apData)
{
    if (!apActor || !apShout)
        return nullptr;

    const auto pExtension = apActor->GetExtension();
    if (!pExtension)
        return TiltedPhoques::ThisCall(RealEquipShout, apThis, apActor, apShout, apData);
    if (pExtension->IsRemote() && !ScopedEquipOverride::IsOverriden())
        return nullptr;

    // TODO: queue check?
    if (World::IsCreated() && World::IsConnectedCached() && pExtension->IsLocal())
    {
        EquipmentChangeEvent evt{};
        evt.ActorId = apActor->formID;
        evt.ItemId = apShout->formID;
        evt.IsShout = true;

        World::Get().GetRunner().Trigger(evt);
    }

    ScopedUnequipOverride _;

    return TiltedPhoques::ThisCall(RealEquipShout, apThis, apActor, apShout, apData);
}

void* TP_MAKE_THISCALL(UnEquipShoutHook, EquipManager, Actor* apActor, TESForm* apShout, ShoutEquipData* apData)
{
    if (!apActor || !apShout)
        return nullptr;

    const auto pExtension = apActor->GetExtension();
    if (!pExtension)
        return TiltedPhoques::ThisCall(RealUnEquipShout, apThis, apActor, apShout, apData);
    if (pExtension->IsRemote() && !ScopedEquipOverride::IsOverriden())
        return nullptr;

    // TODO: queue check?
    if (World::IsCreated() && World::IsConnectedCached() && pExtension->IsLocal() && !ScopedUnequipOverride::IsOverriden())
    {
        EquipmentChangeEvent evt{};
        evt.ActorId = apActor->formID;
        evt.ItemId = apShout->formID;
        evt.Unequip = true;
        evt.IsShout = true;

        World::Get().GetRunner().Trigger(evt);
    }

    return TiltedPhoques::ThisCall(RealUnEquipShout, apThis, apActor, apShout, apData);
}

static TiltedPhoques::Initializer s_equipmentHooks(
    []()
    {
        POINTER_SKYRIMSE(TEquip, s_equipFunc, 37974);
        POINTER_SKYRIMSE(TUnEquip, s_unequipFunc, 37979);
        POINTER_SKYRIMSE(TEquipSpell, s_equipSpellFunc, 37973);
        POINTER_SKYRIMSE(TUnEquipSpell, s_unequipSpellFunc, 37978);
        POINTER_SKYRIMSE(TEquipShout, s_equipShoutFunc, 37975);
        POINTER_SKYRIMSE(TUnEquipShout, s_unequipShoutFunc, 37980);

        RealEquip = s_equipFunc.Get();
        RealUnEquip = s_unequipFunc.Get();
        RealEquipSpell = s_equipSpellFunc.Get();
        RealUnEquipSpell = s_unequipSpellFunc.Get();
        RealEquipShout = s_equipShoutFunc.Get();
        RealUnEquipShout = s_unequipShoutFunc.Get();

        TP_HOOK(&RealEquip, EquipHook);
        TP_HOOK(&RealUnEquip, UnEquipHook);
        TP_HOOK(&RealEquipSpell, EquipSpellHook);
        TP_HOOK(&RealUnEquipSpell, UnEquipSpellHook);
        TP_HOOK(&RealEquipShout, EquipShoutHook);
        TP_HOOK(&RealUnEquipShout, UnEquipShoutHook);
    });
