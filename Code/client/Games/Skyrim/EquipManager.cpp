#include <TiltedOnlinePCH.h>

#include <EquipManager.h>
#include <Games/References.h>
#include <Games/Overrides.h>
#include <CoopEquipGuard.h>

#include <Events/EquipmentChangeEvent.h>
#include <chrono>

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
            spdlog::info("[RFAB EquipSync] reported equip: actor {:X} item {:X} (type {}) count {}", apActor->formID, apItem->formID,
                         static_cast<uint32_t>(apItem->formType), apData->count);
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
            spdlog::info("[RFAB EquipSync] reported unequip: actor {:X} item {:X} (type {}) count {}", apActor->formID, apItem->formID,
                         static_cast<uint32_t>(apItem->formType), apData->count);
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
