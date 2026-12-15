#pragma once

// v3.2.12 (C2): per-ref remembered main-hand weapon + materialization window.
// Owner-reported and peer-applied weapon equips outside the spawn window update the preference;
// RFAB's own template-outfit equips and the engine's spawn-window initial equip never do.
// ReassertEquippedWeapon restores the preference inside the spawn window (S5: the re-materialized
// boss kept re-equipping the template mace over the AI/script crossbow).
//
// v3.2.12 — apply-chain weapon preference.

#include <cstdint>
#include <unordered_map>

namespace RfabWeaponPreference
{
inline std::unordered_map<uint32_t, uint32_t>& Preferred() noexcept
{
    static std::unordered_map<uint32_t, uint32_t> s_map;
    return s_map;
}

inline std::unordered_map<uint32_t, uint64_t>& SpawnMs() noexcept
{
    static std::unordered_map<uint32_t, uint64_t> s_map;
    return s_map;
}

inline bool& InOutfitWeaponEquip() noexcept
{
    static bool s_flag = false;
    return s_flag;
}

struct ScopedOutfitWeaponFlag
{
    ScopedOutfitWeaponFlag() noexcept { InOutfitWeaponEquip() = true; }
    ~ScopedOutfitWeaponFlag() { InOutfitWeaponEquip() = false; }
    ScopedOutfitWeaponFlag(const ScopedOutfitWeaponFlag&) = delete;
    ScopedOutfitWeaponFlag& operator=(const ScopedOutfitWeaponFlag&) = delete;
};

inline void NoteSpawn(uint32_t aFormId, uint64_t aNowMs) noexcept
{
    SpawnMs()[aFormId] = aNowMs;
}

constexpr uint64_t kSpawnWindowMs = 3000;

inline bool InSpawnWindow(uint32_t aFormId, uint64_t aNowMs) noexcept
{
    const auto it = SpawnMs().find(aFormId);
    return it != SpawnMs().end() && aNowMs >= it->second && (aNowMs - it->second) <= kSpawnWindowMs;
}

inline void NoteWeaponEquipped(uint32_t aFormId, uint32_t aWeaponId, uint64_t aNowMs) noexcept
{
    if (aFormId == 0x14 || aWeaponId == 0 || InOutfitWeaponEquip())
        return;
    if (InSpawnWindow(aFormId, aNowMs))
        return;
    Preferred()[aFormId] = aWeaponId;
}

inline uint32_t GetPreferred(uint32_t aFormId) noexcept
{
    const auto it = Preferred().find(aFormId);
    return it != Preferred().end() ? it->second : 0;
}
} // namespace RfabWeaponPreference
