#pragma once

/**
 * Loop breaker for the engine's outfit sweep (TESObjectREFR::RemoveOutfitItems, SkyrimSE.exe+0x28DBD0), which the mod
 * reaches through TESObjectREFR::EnableImpl (CharacterService::MaterializeRemoteView).
 *
 * The sweep has no iteration limit. For an inventory entry whose extra list carries ExtraOutfitItem (0x8E) it calls the
 * virtual RemoveItem with that exact extra list, rebuilds the inventory list and starts over from the head, until no
 * entry has the marker left. A sweep that makes progress never asks for the same extra list twice in a row: the entry
 * is gone from the next list. When one RemoveItem does not remove its entry -- the count is not positive, the item is
 * worn and its unequip does not go through, the entry was built by another thread -- the same call comes back for ever
 * and the thread that runs the sweep never returns. On 03.12.2026 02:03 the main thread spent 520 s of CPU inside
 * SkyrimSE.exe+0x28DBD0 that way, between MaterializeRemoteView -> EnableImpl and the mod's own RemoveItem hook.
 *
 * The rule, as values in / values out so the unit tests can pin it without a running game:
 *
 *   - Calls for the same reference, item and extra list, each at most kBurstWindowMs after the previous one on this
 *     thread, are one burst.
 *   - The first kNormalRepeats calls of a burst are the engine's own business and are let through untouched.
 *   - From the next call on the caller takes the ExtraOutfitItem marker off the extra list
 *     (ExtraDataList::UnlinkByType). Without the marker the sweep walks past the entry and returns; the engine
 *     re-applies the outfit afterwards.
 *
 * The window keeps two sweeps of the same actor, minutes apart, from adding up, so a slow but working sweep is never
 * mistaken for a loop.
 */

#include <cstdint>

namespace CoopOutfitSweepGuard
{

struct OutfitSweepDecision
{
    // True: take the ExtraOutfitItem marker off the extra list before the engine call.
    bool StripMarker{false};
    // How many calls of the current burst this one is (1 for the first).
    uint32_t Repeats{0};
};

class OutfitSweepGuard
{
public:
    static constexpr uint64_t kBurstWindowMs = 1000;
    static constexpr uint32_t kNormalRepeats = 8;

    [[nodiscard]] OutfitSweepDecision Evaluate(uint32_t aReferenceId, uint32_t aItemId, uintptr_t aExtraList, uint64_t aNowMs) noexcept
    {
        if (aReferenceId == 0 || aItemId == 0 || aExtraList == 0)
        {
            Reset();
            return OutfitSweepDecision{};
        }

        if (aReferenceId == m_referenceId && aItemId == m_itemId && aExtraList == m_extraList && aNowMs >= m_lastMs &&
            (aNowMs - m_lastMs) <= kBurstWindowMs)
        {
            if (m_repeats < UINT32_MAX)
                ++m_repeats;
        }
        else
        {
            m_referenceId = aReferenceId;
            m_itemId = aItemId;
            m_extraList = aExtraList;
            m_repeats = 1;
        }
        m_lastMs = aNowMs;

        OutfitSweepDecision decision;
        decision.StripMarker = m_repeats > kNormalRepeats;
        decision.Repeats = m_repeats;
        return decision;
    }

    void Reset() noexcept
    {
        m_referenceId = 0;
        m_itemId = 0;
        m_extraList = 0;
        m_lastMs = 0;
        m_repeats = 0;
    }

    [[nodiscard]] uint32_t Repeats() const noexcept { return m_repeats; }

private:
    uint32_t m_referenceId{0};
    uint32_t m_itemId{0};
    uintptr_t m_extraList{0};
    uint64_t m_lastMs{0};
    uint32_t m_repeats{0};
};

} // namespace CoopOutfitSweepGuard
