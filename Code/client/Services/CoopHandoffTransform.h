#pragma once

// v3.2.12 (E1): last-good transform cache + relinquish fallback for ownership handoffs
// (S1 freeze hardening). CancelServerAssignment runs while the reference may already be
// mid-teardown (null cell/worldspace, zeroed position) and used to ship (0,0,0) transfers;
// MaterializeRemoteView and the transfer fill feed this cache, and an unusable relinquish
// logs [RFAB handoff] for correlation with S1 reports.
//
// v3.2.12 — handoff transform cache.

#include <unordered_map>

#include <spdlog/spdlog.h>

#include <Games/References.h>
#include <Games/Skyrim/Forms/TESObjectCELL.h>
#include <Games/Skyrim/Forms/TESWorldSpace.h>
#include <Messages/RequestOwnershipTransfer.h>
#include <common/CoopWorldStabilizer.h>

struct RfabLastKnownTransform
{
    GameId WorldSpaceId{};
    GameId CellId{};
    NiPoint3 Position{};
};

inline std::unordered_map<uint32_t, RfabLastKnownTransform>& RfabHandoffTransforms() noexcept
{
    static std::unordered_map<uint32_t, RfabLastKnownTransform> s_cache;
    return s_cache;
}

// Remembers a good transform read (cell/worldspace/position; zeros are never cached).
template <typename TModSystem>
inline void RfabRememberHandoffValues(uint32_t aFormId, TModSystem& aModSystem, TESObjectCELL* apCell,
                                      TESWorldSpace* apWs, const NiPoint3& aPosition) noexcept
{
    auto& cached = RfabHandoffTransforms()[aFormId];
    if (apCell)
    {
        GameId id{};
        if (aModSystem.GetServerModId(apCell->formID, id))
            cached.CellId = id;
    }
    if (apWs)
    {
        GameId id{};
        if (aModSystem.GetServerModId(apWs->formID, id))
            cached.WorldSpaceId = id;
    }
    if (CoopWorldStabilizer::HasNonZeroPosition(aPosition.x, aPosition.y, aPosition.z))
        cached.Position = aPosition;
}

// Fills a relinquish request from a live placed ref (0xFF refs included — the old
// !IsTemporary() guard in the fill guaranteed zeros for them) and feeds the cache.
template <typename TModSystem>
inline void RfabFillHandoffFromActor(uint32_t aFormId, TModSystem& aModSystem, TESObjectREFR* apActor,
                                     RequestOwnershipTransfer& aRequest) noexcept
{
    if (!apActor)
        return;
    TESObjectCELL* pCell = apActor->GetParentCell();
    TESWorldSpace* pWs = apActor->GetWorldSpace();
    if (pWs && !aModSystem.GetServerModId(pWs->formID, aRequest.WorldSpaceId))
        spdlog::error("World space id not found, despite having a world space, {:X}", pWs->formID);
    if (pCell && !aModSystem.GetServerModId(pCell->formID, aRequest.CellId))
        spdlog::error("Cell id not found, despite having a cell, {:X}", pCell->formID);
    aRequest.Position = apActor->position;
    RfabRememberHandoffValues(aFormId, aModSystem, pCell, pWs, apActor->position);
}

// Fills unknown fields of a relinquish request from the cache. Returns true when the request
// is STILL unusable after the fallback (caller logs [RFAB handoff]).
inline bool RfabApplyHandoffTransformFallback(uint32_t aFormId, RequestOwnershipTransfer& aRequest) noexcept
{
    if (const auto it = RfabHandoffTransforms().find(aFormId); it != RfabHandoffTransforms().end())
    {
        const auto& cached = it->second;
        if (aRequest.CellId == GameId{})
            aRequest.CellId = cached.CellId;
        if (aRequest.WorldSpaceId == GameId{})
            aRequest.WorldSpaceId = cached.WorldSpaceId;
        if (!CoopWorldStabilizer::HasNonZeroPosition(aRequest.Position.x, aRequest.Position.y, aRequest.Position.z))
            aRequest.Position = cached.Position;
    }
    return aRequest.CellId == GameId{} ||
           !CoopWorldStabilizer::HasNonZeroPosition(aRequest.Position.x, aRequest.Position.y, aRequest.Position.z);
}

inline void RfabWarnUnusableRelinquish(uint32_t aFormId, const RequestOwnershipTransfer& aRequest) noexcept
{
    spdlog::warn("[RFAB handoff] relinquish {:X} has no usable transform (cell={:X} pos=({}, {}, {}))",
                 aFormId, aRequest.CellId.BaseId, aRequest.Position.x, aRequest.Position.y, aRequest.Position.z);
}
