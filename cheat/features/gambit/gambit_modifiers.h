#pragma once

#include "cheat/features/gambit/rules.h"
#include "cheat/features/gambit/session.h"

#include <array>
#include <functional>
#include <string_view>

namespace cheat::features
{

    // Changes the numbers Scarlet Gambit scores and deals with. Gold, shop and rewards stay with
    // the server.
    class GambitModifiers final : public core::Feature
    {
        public:
        GambitModifiers();

        void drawMenu() override;
        void onTick(float deltaSeconds) override;
        void onDisable() override;

        private:
        using Clock = std::chrono::steady_clock;

        // A number held in a Lua table. The original is taken again whenever the game writes it.
        struct Hold
        {
            std::uintptr_t table = 0;
            double original = 0.0;
            double written = 0.0;
            bool active = false;
        };

        struct Settings
        {
            int multiplier = 1;
            int extraCards = 0;
            int animationSpeed = 1;
            bool unlimitedPlays = false;
            bool unlimitedDiscards = false;
        };

        void apply(const Settings& settings);
        static void keep(Hold& hold, std::uintptr_t table, std::string_view key, bool active,
                         const std::function<double(double)>& change);

        core::Field<int> m_multiplier{configPath("hand_multiplier"), 1};
        core::Field<int> m_extraCards{configPath("extra_cards"), 0};
        core::Field<int> m_animationSpeed{configPath("animation_speed"), 1};
        core::Field<bool> m_unlimitedPlays{configPath("unlimited_plays"), false};
        core::Field<bool> m_unlimitedDiscards{configPath("unlimited_discards"), false};

        // Game thread.
        gambit::Session m_session;
        std::array<Hold, static_cast<std::size_t>(gambit::HandType::count)> m_rates{};
        std::array<Hold, static_cast<std::size_t>(gambit::HandType::count)> m_growthRates{};
        Hold m_handLimit;
        Hold m_animation;
        Clock::time_point m_nextApply;
    };

} // namespace cheat::features
