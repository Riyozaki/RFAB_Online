#pragma once

#include <TiltedCore/TaskQueue.hpp>

struct UpdateEvent;

/**
 * @brief Dispatches events.
 */
struct RunnerService
{
    RunnerService(entt::dispatcher& aDispatcher) noexcept;
    ~RunnerService() noexcept = default;

    TP_NOCOPYMOVE(RunnerService);

    /**
     * @brief Executes all queued events every frame.
     */
    void OnUpdate(const UpdateEvent& acUpdateEvent) noexcept;

    /**
     * @brief Queues an event for OnUpdate() to execute.
     */
    template <class T> void Trigger(T acEvent)
    {
        auto dispatch = [event = std::move(acEvent), this]() { m_dispatcher.trigger(std::move(event)); };
        // TaskQueue::Drain() runs tasks while holding its non-recursive mutex: a nested
        // Add() on this same thread re-locks the mutex (EDEADLK) and MSVC <mutex> turns
        // that into a thrown system_error - which escaped noexcept task lambdas into
        // std::terminate (silent both-clients CTD while looting a chest, 12-06 03:09).
        // UnsafeAdd() is TiltedCore's lock-free path for code already inside Drain().
        if (IsDrainingOnCurrentThread())
            m_runner.UnsafeAdd(std::move(dispatch));
        else
            m_runner.Add(std::move(dispatch));
    }

    /**
     * @brief Queues a lambda for OnUpdate() to execute.
     */
    void Queue(std::function<void()> aFunctor) noexcept;

private:
    // True only on the thread currently inside OnUpdate()'s Drain() call.
    static bool IsDrainingOnCurrentThread() noexcept;

    entt::dispatcher& m_dispatcher;
    TiltedPhoques::TaskQueue m_runner;
};
