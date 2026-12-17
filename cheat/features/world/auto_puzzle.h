#pragma once

#include "cheat/features/visual/esp_names.h"

namespace cheat::features
{
    class AutoPuzzle final : public core::Feature
    {
        public:
        AutoPuzzle();
        void drawMenu() override;
        void drawOverlay() override;
        void onTick(float) override;
        void onDisable() override;
        void onIdle() override;

        private:
        void request();
        void attempt(bool manual);
        void finishLookup();
        std::int64_t m_pendingSafe = 0;
        std::chrono::steady_clock::time_point m_deadline{};

        core::Field<float> m_radius{configPath("radius"), 5.0f};
        core::HotkeyField m_tryKey{configPath("try_key"), {}, [this] { request(); }};
        std::shared_ptr<esp::NameLoader> m_names = esp::NameLoader::shared();
        core::Field<bool> m_safes{configPath("safes"), true};
        core::Field<int> m_safeTextSize{configPath("safe_text_size"), 36};
        core::Field<bool> m_locks{configPath("locks"), true};
        core::Field<bool> m_mazes{configPath("mazes"), true};
        std::atomic<int> m_code{-1};
        sdk::WeakObject<SDK::AInteractingActor> m_ball;
        sdk::WeakObject<SDK::ASPLockpickingActor> m_lock;
        double m_angle = 0;
        std::int64_t m_loggedId = 0;
        std::chrono::steady_clock::time_point m_scan{};
    };
} // namespace cheat::features
