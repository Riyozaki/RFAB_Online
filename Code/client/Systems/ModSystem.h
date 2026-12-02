#pragma once

#include <shared_mutex>
#include <common/CoopPacketSafety.h>

struct Mods;
struct GameId;

/**
 * @brief Makes sure that different clients can have independent load orders and mods.
 */
struct ModSystem
{
    ModSystem(entt::dispatcher& aDispatcher) noexcept;
    ~ModSystem() = default;

    TP_NOCOPYMOVE(ModSystem);

    bool GetServerModId(uint32_t aGameId, uint32_t& aModId, uint32_t& aBaseId) const noexcept;
    bool GetServerModId(uint32_t aGameId, GameId& aServerId) const noexcept;
    uint32_t GetGameId(uint32_t aServerId, uint32_t aFormId) const noexcept;
    uint32_t GetGameId(const GameId& acGameId) const noexcept;
    /**
     * @brief True once the server mod list has been applied (Skyrim.esm, load slot 0, is mapped). Until then no
     *        runtime form id can be translated into a server id, so cell/worldspace discovery must not run.
     */
    [[nodiscard]] bool IsModListSynced() const noexcept
    {
        std::shared_lock<std::shared_mutex> lock(m_mutex);
        return m_standardToServer[0] != CoopPacketSafety::kUnmappedServerModId;
    }

protected:
    void HandleMods(const Mods& acMods) noexcept;
    void OnDisconnected(const struct DisconnectedEvent&) noexcept;

private:
    struct GameMod
    {
        uint16_t id;
        bool isLite;
    };

    mutable std::shared_mutex m_mutex;
    entt::scoped_connection m_modsConnection;
    entt::scoped_connection m_disconnectedConnection;
    Map<uint16_t, uint32_t> m_liteToServer;
    Map<uint32_t, GameMod> m_serverToGame;
    uint32_t m_standardToServer[0x100];
};
