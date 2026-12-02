#pragma once

/**
 * Loop breaker for the unequip hook (EquipManager::UnEquipHook, Code/client/Games/Skyrim/EquipManager.cpp).
 *
 * The engine does not unequip an item once and move on. Item removal, outfit changes and the unloading of an actor's cell
 * repeat the unequip of the same item until its ExtraWorn data is gone. The hook refuses an unequip on an actor that
 * belongs to another player, and a refusal leaves ExtraWorn set, so the caller asks again: hundreds of thousands of times
 * a second, on whatever thread it runs on. While that goes on the frame never ends, the main-thread queue is not drained
 * and the game hangs. On a local actor the same loop posts one equipment change event per call, which fills the queue in
 * a fraction of a second.
 *
 * The 4.x line met exactly this on 15.11 (a carriage ride: 262144 queued events in 0.4 s, no output afterwards) and added
 * this breaker in v4.1.3. The rule is the same here, with one difference: an equip on the same thread starts a new burst, so
 * an actor that is equipped and unequipped in turns is never mistaken for a loop.
 *
 *   - Calls for the same actor and item, each at most kBurstWindowMs after the previous one on this thread, are one burst.
 *   - The first kNormalAttempts calls of a burst behave as without the breaker: an actor of another player is refused, a
 *     local actor reports the change.
 *   - From the next call on, an actor of another player gets the real unequip (ExtraWorn goes away, the engine's loop ends)
 *     and a local actor stops reporting, so the queue cannot fill from here.
 *
 * The rule lives here as values in / values out, so the unit tests can pin it without a running game.
 */

#include <cstdint>

namespace CoopEquipGuard
{

struct UnequipDecision
{
    // False: answer the engine with "nothing done" and do not call the original.
    bool AllowEngineCall{true};
    // True: post the equipment change event for this call.
    bool EmitNetworkEvent{false};
    // True once per burst, on the first call that is let through, so the log gets one line and not one per call.
    bool LoopBroken{false};
};

class UnequipRetryGuard
{
public:
    static constexpr uint64_t kBurstWindowMs = 250;
    static constexpr uint32_t kNormalAttempts = 2;

    // aRefuse: the hook would refuse this call (an actor of another player, no override active).
    // aReport: the hook would post the equipment change event for this call (a local actor, no override active).
    [[nodiscard]] UnequipDecision Evaluate(uint32_t aActorId, uint32_t aItemId, uint64_t aNowMs, bool aRefuse, bool aReport) noexcept
    {
        if (aActorId == 0 || aItemId == 0)
        {
            Reset();
            return UnequipDecision{!aRefuse, aReport, false};
        }

        if (aActorId == m_actorId && aItemId == m_itemId && aNowMs >= m_lastMs && (aNowMs - m_lastMs) <= kBurstWindowMs)
        {
            if (m_attempts < UINT32_MAX)
                ++m_attempts;
        }
        else
        {
            m_actorId = aActorId;
            m_itemId = aItemId;
            m_attempts = 1;
        }
        m_lastMs = aNowMs;

        const bool cWithinNormal = m_attempts <= kNormalAttempts;

        UnequipDecision decision;
        decision.AllowEngineCall = !aRefuse || !cWithinNormal;
        decision.EmitNetworkEvent = aReport && cWithinNormal;
        decision.LoopBroken = m_attempts == kNormalAttempts + 1 && (aRefuse || aReport);
        return decision;
    }

    // An equip on this thread: whatever unequips come next are not a retry of the ones before it.
    void NoteEquip() noexcept { Reset(); }

    void Reset() noexcept
    {
        m_actorId = 0;
        m_itemId = 0;
        m_lastMs = 0;
        m_attempts = 0;
    }

    [[nodiscard]] uint32_t Attempts() const noexcept { return m_attempts; }

private:
    uint32_t m_actorId{0};
    uint32_t m_itemId{0};
    uint64_t m_lastMs{0};
    uint32_t m_attempts{0};
};

} // namespace CoopEquipGuard
