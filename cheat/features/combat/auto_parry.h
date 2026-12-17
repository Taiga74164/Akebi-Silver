#pragma once

#include "cheat/features/combat/parry_timing.h"

namespace cheat::features
{
    class AutoParry final : public core::Feature
    {
        public:
        AutoParry();

        void onTick(float deltaSeconds) override;
        void onDisable() override;

        private:
        struct Projectile
        {
            sdk::WeakObject<SDK::AActor> actor;
            SDK::FVector launch;
            SDK::FVector last;
            double launched = 0.0;
            double moved = 0.0;
        };

        void readCues(const SDK::USPBattleMonsterSystem& monsters);
        bool projectileInbound(const SDK::ASPGameCharacterBase& player, double now);

        ParryTiming m_timing;
        sdk::WeakObject<SDK::ASPGameCharacterBase> m_player;
        std::vector<std::uint32_t> m_cues;
        std::vector<Projectile> m_projectiles;
        std::chrono::steady_clock::time_point m_nextRelease{};
        std::chrono::steady_clock::time_point m_nextProjectileScan{};
        double m_blockUntil = 0.0;
        bool m_inbound = false;
        int m_blockLogs = 0;
        int m_projectileLogs = 0;
    };
} // namespace cheat::features
