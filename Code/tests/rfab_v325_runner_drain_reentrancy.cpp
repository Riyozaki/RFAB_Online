#include <TiltedCore/Stl.hpp>

#include <catch2/catch.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace
{
std::filesystem::path FindV325RepoRoot()
{
    namespace fs = std::filesystem;
    fs::path cur = fs::current_path();
    for (int i = 0; i < 8; ++i)
    {
        if (fs::exists(cur / "Code" / "client" / "Services" / "RunnerService.h") &&
            fs::exists(cur / "Code" / "client" / "Services" / "Generic" / "RunnerService.cpp"))
        {
            return cur;
        }
        if (!cur.has_parent_path())
            break;
        fs::path parent = cur.parent_path();
        if (parent == cur)
            break;
        cur = parent;
    }
    return {};
}

std::string LoadV325RepoFile(const std::filesystem::path& aRoot, const char* apRelPath)
{
    std::ifstream in(aRoot / apRelPath, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}
} // namespace

TEST_CASE("v3.2.5 RunnerService drain re-entrancy cannot throw EDEADLK out of noexcept", "[rfab][v325][runner]")
{
    const auto root = FindV325RepoRoot();
    REQUIRE_FALSE(root.empty());

    const auto header = LoadV325RepoFile(root, "Code/client/Services/RunnerService.h");
    const auto source = LoadV325RepoFile(root, "Code/client/Services/Generic/RunnerService.cpp");

    // Trigger() and Queue() must branch on the drain flag and use the lock-free
    // UnsafeAdd() while Drain() already owns the queue mutex on this thread.
    // Regression: 12-06 03:09 chest-loot CTD - nested Add() inside Drain() threw
    // EDEADLK (system_error) out of a noexcept task lambda -> std::terminate.
    CHECK(header.find("if (IsDrainingOnCurrentThread())") != std::string::npos);
    CHECK(header.find("m_runner.UnsafeAdd(std::move(dispatch));") != std::string::npos);
    CHECK(header.find("static bool IsDrainingOnCurrentThread() noexcept;") != std::string::npos);

    CHECK(source.find("thread_local bool s_runnerDraining = false;") != std::string::npos);
    CHECK(source.find("if (s_runnerDraining)") != std::string::npos);
    CHECK(source.find("m_runner.UnsafeAdd(std::move(aFunctor));") != std::string::npos);
    CHECK(source.find("const bool wasDraining = s_runnerDraining;") != std::string::npos);
    CHECK(source.find("s_runnerDraining = true;") != std::string::npos);
    CHECK(source.find("m_runner.Drain();") != std::string::npos);
    CHECK(source.find("s_runnerDraining = wasDraining;") != std::string::npos);

    // The old single-path bodies (Add as the ONLY queue entry point) must be gone.
    CHECK(source.find("void RunnerService::Queue(std::function<void()> aFunctor) noexcept\r\n{\r\n    m_runner.Add(") ==
          std::string::npos);

    // The chest-activation re-resolve task that triggered the 12-06 crash stays
    // noexcept (defense in depth) and still queues itself when on a worker thread.
    const auto tesObjectREFR = LoadV325RepoFile(root, "Code/client/Games/Skyrim/TESObjectREFR.cpp");
    CHECK(tesObjectREFR.find("auto checkUnlockedAndEmit = [objectFormId]() noexcept") != std::string::npos);
    CHECK(tesObjectREFR.find("World::Get().GetRunner().Queue(std::move(checkUnlockedAndEmit));") != std::string::npos);
}
