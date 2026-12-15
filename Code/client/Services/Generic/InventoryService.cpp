#include <Services/InventoryService.h>

#include <Messages/RequestObjectInventoryChanges.h>
#include <Messages/NotifyObjectInventoryChanges.h>
#include <Messages/RequestInventoryChanges.h>
#include <Messages/NotifyInventoryChanges.h>
#include <Messages/RequestEquipmentChanges.h>
#include <Messages/NotifyEquipmentChanges.h>
#include <Messages/DrawWeaponRequest.h>
#include <Messages/NotifyDrawWeapon.h>

#include <Events/UpdateEvent.h>
#include <Events/DisconnectedEvent.h>
#include <Events/InventoryChangeEvent.h>
#include <Events/EquipmentChangeEvent.h>

#include <World.h>
#include <Games/Skyrim/Interface/UI.h>
#include <CoopWorldStabilizer.h>
#include <PlayerCharacter.h>
#include <Forms/TESObjectCELL.h>
#include <Actor.h>
#include <Structs/ObjectData.h>
#include <Forms/TESWorldSpace.h>
#include <Games/TES.h>
#include <Games/Overrides.h>
#include <EquipManager.h>
#include <Games/ActorExtension.h>
#include <Forms/TESNPC.h>
#include <Forms/BGSOutfit.h>
#include <Forms/TESObjectARMO.h>
#include <Forms/TESObjectWEAP.h>
#include <DefaultObjectManager.h>
#include <Services/RfabAdapterService.h>

InventoryService::InventoryService(World& aWorld, entt::dispatcher& aDispatcher, TransportService& aTransport) noexcept
    : m_world(aWorld)
    , m_dispatcher(aDispatcher)
    , m_transport(aTransport)
{
    m_updateConnection = m_dispatcher.sink<UpdateEvent>().connect<&InventoryService::OnUpdate>(this);
    m_disconnectConnection = m_dispatcher.sink<DisconnectedEvent>().connect<&InventoryService::OnDisconnected>(this);
    m_inventoryConnection = m_dispatcher.sink<InventoryChangeEvent>().connect<&InventoryService::OnInventoryChangeEvent>(this);
    m_equipmentConnection = m_dispatcher.sink<EquipmentChangeEvent>().connect<&InventoryService::OnEquipmentChangeEvent>(this);
    m_inventoryChangeConnection = m_dispatcher.sink<NotifyInventoryChanges>().connect<&InventoryService::OnNotifyInventoryChanges>(this);
    m_equipmentChangeConnection = m_dispatcher.sink<NotifyEquipmentChanges>().connect<&InventoryService::OnNotifyEquipmentChanges>(this);
    m_drawWeaponChangeConnection = m_dispatcher.sink<NotifyDrawWeapon>().connect<&InventoryService::OnNotifyDrawWeapon>(this);
}

void InventoryService::OnDisconnected(const DisconnectedEvent&) noexcept
{
    ResetForWorldReload();
}

void InventoryService::ResetForWorldReload() noexcept
{
    m_pendingNpcAmmoDeltas.clear();
    m_npcAmmoFlushAccumSec = 0.0;
}

void InventoryService::FlushPendingNpcAmmoDeltas(const bool aForceFlushAll) noexcept
{
    if (m_pendingNpcAmmoDeltas.empty())
        return;

    if (!m_transport.IsConnected())
    {
        m_pendingNpcAmmoDeltas.clear();
        return;
    }

    for (auto it = m_pendingNpcAmmoDeltas.begin(); it != m_pendingNpcAmmoDeltas.end();)
    {
        const PendingNpcAmmoDelta& entry = it->second;
        const Actor* pActor = Cast<Actor>(TESForm::GetById(entry.ActorFormId));
        const bool flushNow = aForceFlushAll || !pActor || pActor->IsDead() || pActor->IsDeleted();
        if (!flushNow)
        {
            ++it;
            continue;
        }

        if (entry.Item.Count != 0)
        {
            RequestInventoryChanges request{};
            request.ServerId = entry.ServerId;
            request.Item = entry.Item;
            request.Drop = false;
            request.UpdateClients = entry.UpdateClients;
            m_transport.Send(request);

            spdlog::debug(
                "FlushPendingNpcAmmoDeltas: flushed batched NPC ammo delta, item: {:X}, count: {}, actor: {:X}",
                entry.Item.BaseId.LogFormat(),
                entry.Item.Count,
                entry.ActorFormId);
        }

        it = m_pendingNpcAmmoDeltas.erase(it);
    }
}

void InventoryService::OnUpdate(const UpdateEvent& acUpdateEvent) noexcept
{
    m_npcAmmoFlushAccumSec += acUpdateEvent.Delta;
    if (m_npcAmmoFlushAccumSec >= 1.5)
    {
        m_npcAmmoFlushAccumSec = 0.0;
        FlushPendingNpcAmmoDeltas(true);
    }
    else if (!m_pendingNpcAmmoDeltas.empty())
    {
        FlushPendingNpcAmmoDeltas(false);
    }

    RunWeaponStateUpdates();
    RunNakedNPCBugChecks();
}

void InventoryService::OnInventoryChangeEvent(const InventoryChangeEvent& acEvent) noexcept
{
    if (!m_transport.IsConnected())
        return;

    if (Actor* pTargetActor = Cast<Actor>(TESForm::GetById(acEvent.FormId)))
    {
        if (const auto* pExt = pTargetActor->GetExtension())
        {
            if (pExt->IsRemotePlayer())
                return;

            if (pExt->IsRemote() && !pTargetActor->IsDead())
            {
                auto* pUi = UI::Get();
                if (!pUi || !pUi->GetMenuOpen(BSFixedString("ContainerMenu")))
                    return;
            }
        }
    }

    const entt::entity targetEntity = m_world.GetCharacterService().FindAnyEntityByFormId(acEvent.FormId);
    if (targetEntity == entt::null)
        return;

    const bool isLeader = m_world.GetPartyService().IsLeader(); // Helps distinguish in 2-party logs
    if (auto* pWaitingAssign = m_world.try_get<WaitingForAssignmentComponent>(targetEntity))
    {
        pWaitingAssign->DirtyInventory = true;
        spdlog::debug(
            __FUNCTION__ ": WaitingForAssignment, flagged DirtyInventory actorId: {:X}, isLeader: {}, item id: {:X}",
            acEvent.FormId, isLeader, acEvent.Item.BaseId.LogFormat());
        return;
    }

    std::optional<uint32_t> serverIdRes = Utils::GetServerId(targetEntity);
    if (!serverIdRes.has_value())
    {
        spdlog::debug(
            __FUNCTION__ ": skipping inventory change for unassigned form id: {:X}, isLeader: {}, item id: {:X}, count: {}", acEvent.FormId,
            isLeader, acEvent.Item.BaseId.LogFormat(), acEvent.Item.Count);
        return;
    }

    // Coalesce per-shot arrow/bolt expenditure (`count < 0`, `!Drop`) on live non-player NPC archers
    // over a 1.5s window so multi-archer fights don't flood reliable packets, container mutations, and info logs.
    if (acEvent.FormId != 0x14 && !acEvent.Drop && acEvent.Item.Count < 0)
    {
        Actor* pLiveNpc = Cast<Actor>(TESForm::GetById(acEvent.FormId));
        if (pLiveNpc && !pLiveNpc->IsDead())
        {
            const uint32_t itemFormId = m_world.GetModSystem().GetGameId(acEvent.Item.BaseId);
            const TESForm* pItemForm = itemFormId != 0 ? TESForm::GetById(itemFormId) : nullptr;
            if (pItemForm && pItemForm->formType == FormType::Ammo)
            {
                const uint64_t batchKey =
                    (static_cast<uint64_t>(serverIdRes.value()) << 32) ^ static_cast<uint64_t>(itemFormId);
                auto& pending = m_pendingNpcAmmoDeltas[batchKey];
                if (pending.ServerId == 0)
                {
                    pending.ServerId = serverIdRes.value();
                    pending.ActorFormId = acEvent.FormId;
                    pending.Item = acEvent.Item;
                    pending.UpdateClients = acEvent.UpdateClients;
                }
                else
                {
                    pending.Item.Count += acEvent.Item.Count;
                    pending.UpdateClients = pending.UpdateClients || acEvent.UpdateClients;
                }
                return;
            }
        }
    }

    RequestInventoryChanges request;
    request.ServerId = serverIdRes.value();
    request.Item = acEvent.Item;
    request.Drop = acEvent.Drop;
    request.UpdateClients = acEvent.UpdateClients;

    m_transport.Send(request);

    spdlog::info(__FUNCTION__ ": sending item request, item: {:X}, count: {}, target object: {:X}", acEvent.Item.BaseId.LogFormat(), acEvent.Item.Count, acEvent.FormId);
}

void InventoryService::OnEquipmentChangeEvent(const EquipmentChangeEvent& acEvent) noexcept
{
    if (!m_transport.IsConnected())
        return;

    const entt::entity actorEntity = m_world.GetCharacterService().FindActorEntityByFormId(acEvent.ActorId);
    if (actorEntity == entt::null)
        return;

    const bool isLeader = m_world.GetPartyService().IsLeader(); // Helps distinguish in 2-party logs
    Actor* pActor = Cast<Actor>(TESForm::GetById(acEvent.ActorId));
    if (!pActor || pActor->IsStillLoading() || pActor->IsDeleted())
        return;

    const auto* pActorExt = pActor->GetExtension();
    if (!pActorExt || pActorExt->IsRemote())
        return;

    const char* pActorBaseName = pActor->baseForm ? pActor->baseForm->GetName() : "<null>";

    if (auto* pWaitingAssign = m_world.try_get<WaitingForAssignmentComponent>(actorEntity))
    {
        pWaitingAssign->DirtyInventory = true;
        spdlog::debug(
            __FUNCTION__ ": WaitingForAssignment, flagged DirtyInventory actorId: {:X}, isLeader: {}, "
                         "item id: {:X}, isAmmo: {}, unequip: {}, slot: {:X}, name: {}",
            acEvent.ActorId, isLeader, acEvent.ItemId, acEvent.IsAmmo, acEvent.Unequip, acEvent.EquipSlotId,
            pActorBaseName);
        return;
    }

    // v3.2.12 (C1): only the ECS owner may broadcast equipment changes. IsRemote() alone is not
    // enough — during materialization a peer's extension is not remote yet, and its engine
    // initial-equip used to leak into the server's equipment cache as a stale snapshot (the
    // boss mace/crossbow replay seen on the friend's client at 07:38:06).
    if (acEvent.ActorId != 0x14 && !m_world.all_of<LocalComponent>(actorEntity))
    {
        spdlog::debug(__FUNCTION__ ": skip equipment change for non-owner actorId {:X} (no LocalComponent)",
                      acEvent.ActorId);
        return;
    }

    std::optional<uint32_t> serverIdRes = Utils::GetServerId(actorEntity);
    if (!serverIdRes.has_value())
    {
        spdlog::debug(
            __FUNCTION__ ": skipping equipment change on unassigned actorId: {:X}, isLeader: {}, item id: {:X}, isAmmo: {}, unequip: {}, slot: {:X}, name: {}",
            acEvent.ActorId, isLeader, acEvent.ItemId, acEvent.IsAmmo, acEvent.Unequip, acEvent.EquipSlotId, pActorBaseName);
        return;
    }

    auto& modSystem = World::Get().GetModSystem();

    RequestEquipmentChanges request;
    request.ServerId = serverIdRes.value();

    if (!modSystem.GetServerModId(acEvent.EquipSlotId, request.EquipSlotId))
        return;
    if (!modSystem.GetServerModId(acEvent.ItemId, request.ItemId))
        return;

    request.Count = acEvent.Count;
    request.Unequip = acEvent.Unequip;
    request.IsSpell = acEvent.IsSpell;
    request.IsShout = acEvent.IsShout;
    request.IsAmmo = acEvent.IsAmmo;
    request.CurrentInventory = pActor->GetEquipment();

    m_transport.Send(request);

    // v3.2.12 (G1): tag spell/shout/ammo so the count=0 favourites spam from a player client
    // (12FCD/2DD29/45F9D bursts in the 07.12 log) is classifiable at a glance.
    spdlog::info(
        __FUNCTION__ ": sending equipment change, actorId: {:X}, serverId {:X}, isLeader: {}, item: {:X}, count: {}, spell: {}, shout: {}, ammo: {}, name: {}",
        acEvent.ActorId, request.ServerId, isLeader, acEvent.ItemId, acEvent.Count, acEvent.IsSpell,
        acEvent.IsShout, acEvent.IsAmmo, pActorBaseName);
}

void InventoryService::OnNotifyInventoryChanges(const NotifyInventoryChanges& acMessage) noexcept
{
    // Loot/transfer broadcasts hit this handler on EVERY client at the same instant (both players
    // died mid-loot on 12-06 02:40 with this path as the last live code, leaving no Crash.log/WER/
    // EventViewer record). A C++ exception escaping this noexcept handler would std::terminate
    // silently - catch, log and skip instead: one desynced item beats a dead session.
    try
    {
        spdlog::info("[RFAB Inv] notify-changes serverId={:X} item={:X} count={} drop={}",
                     acMessage.ServerId, acMessage.Item.BaseId.LogFormat(), acMessage.Item.Count,
                     acMessage.Drop);
        m_world.GetCharacterService().SyncRemoteCachedInventory(acMessage.ServerId, acMessage.Item, acMessage.Drop);

    if (acMessage.Drop)
    {
        Actor* pActor = Utils::GetByServerId<Actor>(acMessage.ServerId);
        if (!pActor || !pActor->GetNiNode() || pActor->IsStillLoading() || pActor->IsDeleted())
            return;

        ScopedInventoryOverride _;

        pActor->DropOrPickUpObject(acMessage.Item, nullptr, nullptr);
    }
    else
    {
        TESObjectREFR* pObject = Utils::GetByServerId<TESObjectREFR>(acMessage.ServerId);
        if (!pObject || pObject->IsStillLoading() || pObject->IsDeleted())
            return;

        if (Actor* pActor = Cast<Actor>(pObject); pActor && !pActor->GetNiNode())
            return;

        ScopedInventoryOverride _;

        pObject->AddOrRemoveItem(acMessage.Item);
    }
    }
    catch (const std::exception& e)
    {
        spdlog::critical("[RFAB Inv] notify-changes THREW: {} (serverId={:X})", e.what(),
                         acMessage.ServerId);
    }
    catch (...)
    {
        spdlog::critical("[RFAB Inv] notify-changes THREW unknown (serverId={:X})", acMessage.ServerId);
    }
}

void InventoryService::OnNotifyEquipmentChanges(const NotifyEquipmentChanges& acMessage) noexcept
{
    spdlog::info("[RFAB EquipSync] notify-equip serverId={:X} count={} unequip={}", acMessage.ServerId,
                 acMessage.Count, acMessage.Unequip);
    m_world.GetCharacterService().SyncRemoteCachedEquipment(acMessage);

    Actor* pActor = Utils::GetByServerId<Actor>(acMessage.ServerId);
    if (!pActor || !pActor->GetNiNode() || pActor->IsStillLoading() || pActor->IsDeleted())
        return;

    auto& modSystem = World::Get().GetModSystem();

    uint32_t itemId = modSystem.GetGameId(acMessage.ItemId);
    TESForm* pItem = TESForm::GetById(itemId);

    if (!pItem)
    {
        spdlog::error("Could not find inventory item {:X}:{:X}", acMessage.ItemId.ModId, acMessage.ItemId.BaseId);
        return;
    }

    uint32_t equipSlotId = modSystem.GetGameId(acMessage.EquipSlotId);
    TESForm* pEquipSlot = TESForm::GetById(equipSlotId);

    // v3.2.10 — resolved hand slot. Previously slotId was 1 only on an exact rightEquipSlot match and 0
    // (the LEFT hand) otherwise, so any peer weapon whose slot id came through as null/other landed in the
    // off hand: the puppet held the axe in the wrong hand and never swung with it.
    uint32_t slotId = 0;
    if (pEquipSlot == DefaultObjectManager::Get().rightEquipSlot)
    {
        slotId = 1;
    }
    else if (pEquipSlot == nullptr || pEquipSlot != DefaultObjectManager::Get().leftEquipSlot)
    {
        // No usable slot information: fall back to handedness by weapon animation type, exactly like the
        // naked-check path in 3.2.9 (kOneHandSword and above are right-hand weapons).
        const auto* pWeapon = Cast<TESObjectWEAP>(pItem);
        if (pWeapon != nullptr && pWeapon->GetAnimationType() >= TESObjectWEAP::kOneHandSword)
            slotId = 1;
    }

    auto* pEquipManager = EquipManager::Get();
    ScopedEquipOverride equipGuard;
    ScopedInventoryOverride invGuard;

    if (acMessage.IsSpell)
    {
        if (acMessage.Unequip)
            pEquipManager->UnEquipSpell(pActor, pItem, slotId);
        else
            pEquipManager->EquipSpell(pActor, pItem, slotId);

        return;
    }
    else if (acMessage.IsShout)
    {
        if (acMessage.Unequip)
            pEquipManager->UnEquipShout(pActor, pItem);
        else
            pEquipManager->EquipShout(pActor, pItem);

        return;
    }

    // Never equip/unequip RFAB's self-destructing Adventurer's Ring (RFAB_ExperienceRing = local 0x112812 in RFAB.esp,
    // e.g. 0x07112812 in RFAB Respect Edition or 0x06112812 in classic RFAB) or dual-ring items on remote player puppets
    // (RFAB.dll's 2-ring patch applies strictly to 0x14!).
    const auto* pActorExt = pActor->GetExtension();
    if (pActorExt && pActorExt->IsRemotePlayer())
    {
        const auto& rfabAdapter = m_world.GetRfabAdapterService();
        const auto& bindings = rfabAdapter.GetBindings();
        if (TESForm* pAdvRing = rfabAdapter.ResolveFormByEditorIdOrBaseId(
                bindings.AdventurerRingEditorId, bindings.FallbackAdventurerRingBaseFormId))
        {
            if (itemId == pAdvRing->formID)
                return;
        }
        else if ((itemId & 0xFF000000u) != 0xFE000000u &&
                 (itemId & 0x00FFFFFFu) == bindings.FallbackAdventurerRingBaseFormId)
        {
            return;
        }
    }

    // v3.2.10: weapons are logged too. Their absence from the old armour-only line is why "the axe never
    // reached the peer" could not be confirmed or denied from a log.
    if (pActor->formID != 0x14 && pItem->formType == FormType::Weapon)
        spdlog::info("[RFAB EquipSync] applying peer {} of weapon {:X} on actor {:X} (server id {:X}, count {}, hand {})",
                     acMessage.Unequip ? "unequip" : "equip", pItem->formID, pActor->formID, acMessage.ServerId,
                     acMessage.Count, slotId);
    if (pActor->formID != 0x14 && pItem->formType == FormType::Armor)
        spdlog::info("[RFAB EquipSync] applying peer {} of armour {:X} on actor {:X} (server id {:X}, count {})",
                     acMessage.Unequip ? "unequip" : "equip",
                     pItem->formID,
                     pActor->formID,
                     acMessage.ServerId,
                     acMessage.Count);
    if (acMessage.Unequip)
    {
        pEquipManager->UnEquip(pActor, pItem, nullptr, acMessage.Count, pEquipSlot, false, true, false, false, nullptr);
    }
    else
    {
        if (pItem->formType == FormType::Armor)
        {
            const auto* pIncomingArmor = Cast<TESObjectARMO>(pItem);
            const uint32_t incomingSlotMask = pIncomingArmor ? pIncomingArmor->slotType : 0u;
            constexpr uint32_t kBipedRingSlotMask = (1u << 6); // Biped slot 36 (Ring)

            // On remote players, never displace worn rings (since RFAB 0x14 wears 2 rings while 0xFF puppets have 1 slot).
            if (pActorExt && pActorExt->IsRemotePlayer() && (incomingSlotMask & kBipedRingSlotMask) != 0)
                return;

            // Only unequip existing worn armor pieces whose Biped slot mask overlaps incomingSlotMask,
            // instead of unequipping every worn item (which triggered OnUnequipped break scripts!).
            if (incomingSlotMask != 0)
            {
                const Inventory wornArmor = pActor->GetWornArmor();
                for (const auto& armor : wornArmor.Entries)
                {
                    const uint32_t armorId = modSystem.GetGameId(armor.BaseId);
                    if (armorId == itemId)
                        continue;

                    TESForm* pArmorForm = TESForm::GetById(armorId);
                    const auto* pWornArmor = Cast<TESObjectARMO>(pArmorForm);
                    if (pArmorForm && pWornArmor && (pWornArmor->slotType & incomingSlotMask) != 0)
                        pEquipManager->UnEquip(pActor, pArmorForm, nullptr, 1, pEquipSlot, false, true, false, false, nullptr);
                }
            }
        }

        pEquipManager->Equip(pActor, pItem, nullptr, acMessage.Count, pEquipSlot, false, true, false, false);
    }
}

void InventoryService::OnNotifyDrawWeapon(const NotifyDrawWeapon& acMessage) noexcept
{
    m_world.GetCharacterService().SyncRemoteCachedWeaponDraw(acMessage.Id, acMessage.IsWeaponDrawn);
    spdlog::info("[RFAB DrawSync] remote id {:X} weaponDrawn {} -> apply", acMessage.Id, acMessage.IsWeaponDrawn);

    if (Actor* pActor = Utils::GetByServerId<Actor>(acMessage.Id))
    {
        if (!pActor->GetNiNode() || pActor->IsStillLoading() || pActor->IsDeleted())
            return;

        // A peer clone that is bleeding out / downed is mid-transition on the animation graph (the downed
        // posture broadcast owns it: bleedoutStart was just sent for this actor). Pushing another graph op
        // for the weapon-drawn bit deadlocked the host right at party wipe (freezes on 12-05 and 12-06:
        // the log ends right after this apply while the process stays alive). The drawn state is meaningless
        // while lying on the ground - skip it; the next draw-state change after revival resyncs it.
        if (pActor->actorState.IsBleedingOut() ||
            m_world.GetDownedStateService().IsActorDowned(pActor->formID))
        {
            spdlog::info("[RFAB DrawSync] remote id {:X} skipped (bleeding/downed)", acMessage.Id);
            return;
        }

        if (const auto* pExt = pActor->GetExtension(); pExt && pExt->IsRemote() && !pActor->IsDead())
        {
            pActor->SetWeaponDrawnEx(acMessage.IsWeaponDrawn);
            spdlog::info("[RFAB DrawSync] remote id {:X} applied drawn={}", acMessage.Id,
                         acMessage.IsWeaponDrawn);
        }
    }
}

void InventoryService::RunWeaponStateUpdates() noexcept
{
    if (!m_transport.IsConnected())
        return;

    static std::chrono::steady_clock::time_point lastSendTimePoint;
    constexpr auto cDelayBetweenUpdates = 500ms;

    const auto now = std::chrono::steady_clock::now();
    if (now - lastSendTimePoint < cDelayBetweenUpdates)
        return;

    lastSendTimePoint = now;

    auto view = m_world.view<FormIdComponent, LocalComponent>();

    for (auto entity : view)
    {
        const auto& formIdComponent = view.get<FormIdComponent>(entity);
        Actor* const pActor = Cast<Actor>(TESForm::GetById(formIdComponent.Id));
        if (!pActor || pActor->IsStillLoading() || pActor->IsDeleted() || !pActor->GetExtension())
            continue;

        auto& localComponent = view.get<LocalComponent>(entity);

        bool isWeaponDrawn = pActor->actorState.IsWeaponDrawn();
        if (isWeaponDrawn != localComponent.IsWeaponDrawn)
        {
            localComponent.IsWeaponDrawn = isWeaponDrawn;

            DrawWeaponRequest request;
            request.Id = localComponent.Id;
            request.IsWeaponDrawn = isWeaponDrawn;

            spdlog::info("[RFAB DrawSync] local actor {:X} weaponDrawn {} -> sync", pActor->formID, isWeaponDrawn);
            m_transport.Send(request);
        }
    }
}

void InventoryService::RunNakedNPCBugChecks() noexcept
{
    if (!m_transport.IsConnected())
        return;

    static std::chrono::steady_clock::time_point lastSendTimePoint;
    constexpr auto cDelayBetweenUpdates = 1000ms;
    constexpr auto cDelayAfterAssignment = 3s;
    constexpr auto cNoDeadline = std::chrono::steady_clock::time_point{};

    const auto now = std::chrono::steady_clock::now();
    if (now - lastSendTimePoint < cDelayBetweenUpdates)
        return;

    lastSendTimePoint = now;

    auto view = m_world.view<FormIdComponent>();

    for (auto entity : view)
    {
        const auto& formIdComponent = view.get<FormIdComponent>(entity);
        Actor* pActor = Cast<Actor>(TESForm::GetById(formIdComponent.Id));
        if (!pActor || pActor->IsStillLoading() || pActor->IsDeleted())
            continue;

        auto* pActorExt = pActor->GetExtension();
        if (!pActorExt || pActorExt->IsPlayer())
            continue;

        // v3.2.12 (F2): one seeded outfit-parity pass per (re)materialization. Equipping the
        // deterministic selection evicts same-slot engine variants naturally, so both machines
        // converge on the identical levelled outfit (the 50533 field case: totally different
        // armour sets on the two clients). Deliberately stripped NPCs (no body piece worn) are
        // left to the existing naked check; in-combat/dead/no-3D actors retry on a later tick.
        if (!pActorExt->redressed && pActorExt->redressDeadline != cNoDeadline)
        {
            if (!pActor->IsDead() && !pActor->IsInCombat() && pActor->GetNiNode())
            {
                pActorExt->redressed = true;
                if (pActor->ShouldWearBodyPiece() && pActor->IsWearingBodyPiece())
                {
                    pActor->EquipOutfitArmorOnly();
                    spdlog::info("[RFAB template] seeded redress actor {:X} base {:X}",
                                 pActor->formID, pActor->baseForm ? pActor->baseForm->formID : 0u);
                }
            }
        }

        if (pActorExt->nakedDeadline == cNoDeadline)
            continue;

        const char* pBaseName = pActor->baseForm ? pActor->baseForm->GetName() : "<null>";

        if (pActor->IsDead() || !pActor->ShouldWearBodyPiece())
        {
            pActorExt->nakedDeadline = cNoDeadline;
            spdlog::debug(__FUNCTION__ ": actorId {:X} naked check is irrelevant {}", pActor->formID, pBaseName);
            continue; 
        }

        // NEVER re-dress an actor that is fighting or already holding a weapon.
        // `EquipOutfit()` equips the *whole* default outfit, and Skyrim outfits may contain weapons: on RFAB
        // bosses whose weapon is granted by script (not by the base outfit) this replaced the real main-hand
        // weapon with the template one, so the NPC swung a "non-primary" weapon right after a takeover/reload.
        // The naked check exists purely for appearance after a respawn/re-materialisation, so a fighting or
        // armed actor must be left alone.
        const bool holdsRealWeapon =
            Cast<TESObjectWEAP>(pActor->GetEquippedWeapon(0)) != nullptr ||
            Cast<TESObjectWEAP>(pActor->GetEquippedWeapon(1)) != nullptr;
        if ((pActor->IsInCombat() || holdsRealWeapon) && pActor->IsWearingBodyPiece())
        {
            pActorExt->nakedDeadline = cNoDeadline;
            spdlog::debug(
                __FUNCTION__ ": actorId {:X} naked check skipped (dressed and in combat or armed) {}",
                pActor->formID,
                pBaseName);
            continue;
        }

        if (now < pActorExt->nakedDeadline + cDelayAfterAssignment)
        {
            spdlog::debug(__FUNCTION__ ": actorId {:X} with naked check deadline {}", pActor->formID, pBaseName);
            continue; 
        }

        else
        {
            spdlog::debug(__FUNCTION__ ": actorId {:X} naked check deadline expires {}", pActor->formID, pBaseName);
            if (m_world.try_get<WaitingForAssignmentComponent>(entity))
            {
                spdlog::debug(__FUNCTION__ ": but still WaitingForAssignment", pActor->formID, pBaseName);
                pActor->GetExtension()->SetNakedDeadline();
                continue;
            }

            pActor->GetExtension()->nakedDeadline = cNoDeadline;   
        }

        if (pActor->GetExtension()->IsPlayer() || pActor->IsDead())
        {
            spdlog::debug(__FUNCTION__ ": actorId {:X} naked check skipped (player or dead) {}", pActor->formID, pBaseName);
            continue;
        }

        if (!pActor->GetNiNode())
        {
            // Keep deadline armed until 3D actually finishes streaming in on slow cells.
            pActor->GetExtension()->SetNakedDeadline();
            continue;
        }

        // Dress both local and remote humanoid NPCs whose body outfit was stripped during initial sync,
        // while preserving any scripted main-hand / off-hand weapons already held by RFAB bosses/bandits.
        TESNPC* pBase = Cast<TESNPC>(pActor->baseForm);
        if (!pActor->IsWearingBodyPiece() && pBase && pBase->outfits[0] != nullptr)
        {
            spdlog::info(__FUNCTION__ ": actorId {:X} naked check fires {}", pActor->formID, pBaseName);
            // v3.2.9: slot 0 is the LEFT hand and slot 1 is the RIGHT hand (Actor::GetEquippedWeapon,
            // Actor.cpp:651). v3.2.8 and earlier read them the other way round here, so a sword+shield
            // bandit was restored with the shield in the right hand and a two-hander landed in the left
            // slot — exactly the "melee and sword+shield never fight, mages are fine" field report.
            TESObjectWEAP* const pSavedLeftWeap = Cast<TESObjectWEAP>(pActor->GetEquippedWeapon(0));
            TESObjectWEAP* const pSavedRightWeap = Cast<TESObjectWEAP>(pActor->GetEquippedWeapon(1));
            ScopedEquipOverride equipGuard;
            ScopedInventoryOverride invGuard;
            // Armour only: the weapon half is restored explicitly right below, so EquipOutfit must not
            // drop the outfit template weapon in first.
            pActor->EquipOutfitArmorOnly();
            if (EquipManager* pEquipMgr = EquipManager::Get())
            {
                const auto& dom = DefaultObjectManager::Get();
                struct SavedWeapon
                {
                    TESObjectWEAP* pWeapon;
                    uint32_t SavedSlot;   // 0 = left, 1 = right
                };
                const SavedWeapon savedWeapons[] = {{pSavedLeftWeap, 0u}, {pSavedRightWeap, 1u}};
                for (const SavedWeapon& saved : savedWeapons)
                {
                    if (!saved.pWeapon)
                        continue;

                    // Melee weapons go back to the right hand even if they were somehow saved from the
                    // left slot: a one-hander in the off hand needs a matching dual-wield perk and a
                    // two-hander in the left slot cannot attack at all.
                    const uint8_t animationType = saved.pWeapon->GetAnimationType();
                    const bool alwaysRightHand = animationType >= TESObjectWEAP::kOneHandSword;
                    const uint32_t slotIndex = CoopWorldStabilizer::PreferredWeaponSlotIndex(
                        !alwaysRightHand && saved.SavedSlot == 0u);
                    if (pActor->GetEquippedWeapon(slotIndex) == saved.pWeapon)
                        continue;

                    TESForm* pSlot = saved.pWeapon->UsesSingleHandEquipSlot(dom)
                        ? (slotIndex == 1u ? dom.rightEquipSlot : dom.leftEquipSlot)
                        : nullptr;
                    pEquipMgr->Equip(pActor, saved.pWeapon, nullptr, 1, pSlot, false, true, false, false);
                    spdlog::info("[RFAB EquipFix] naked-check restore actor {:X}: weapon {:X} -> slot {} (right hand now {:X})",
                                 pActor->formID, saved.pWeapon->formID, slotIndex == 1u ? "right" : "left",
                                 pActor->GetEquippedWeapon(1) ? pActor->GetEquippedWeapon(1)->formID : 0u);
                }
            }
        }
    }
}
