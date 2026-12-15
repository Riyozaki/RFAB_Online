#include <TiltedOnlinePCH.h>

#include <Services/RunnerService.h>

#include <Events/UpdateEvent.h>

namespace
{
    thread_local bool s_runnerDraining = false;
}

RunnerService::RunnerService(entt::dispatcher& aDispatcher) noexcept
    : m_dispatcher(aDispatcher)
{
}

bool RunnerService::IsDrainingOnCurrentThread() noexcept
{
    return s_runnerDraining;
}

void RunnerService::Queue(std::function<void()> aFunctor) noexcept
{
    // Same re-entrancy rule as Trigger(): inside Drain() the queue mutex is already
    // held by this thread, so Add() would throw EDEADLK out of this noexcept function.
    if (s_runnerDraining)
        m_runner.UnsafeAdd(std::move(aFunctor));
    else
        m_runner.Add(std::move(aFunctor));
}

void RunnerService::OnUpdate(const UpdateEvent& acUpdateEvent) noexcept
{
    const bool wasDraining = s_runnerDraining;
    s_runnerDraining = true;
    m_runner.Drain();
    s_runnerDraining = wasDraining;
}
