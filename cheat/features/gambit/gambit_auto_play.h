#pragma once

#include "cheat/features/gambit/rules.h"
#include "cheat/features/gambit/session.h"

#include <cppsdk/SDK/SPGameFramework_classes.hpp>

#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace cheat::features
{

    // Plays Scarlet Gambit through the game's own buttons.
    class GambitAutoPlay final : public core::Feature
    {
        public:
        GambitAutoPlay();

        void drawMenu() override;
        void drawOverlay() override;
        void onTick(float deltaSeconds) override;
        void onDisable() override;

        private:
        using Clock = std::chrono::steady_clock;

        enum class Gate : int
        {
            ask,
            settle,
            enter,
        };

        struct Expected
        {
            double before = 0.0;
            double after = 0.0;
        };

        // True while a screen between two rounds is open.
        bool advance(Clock::time_point now);
        std::string_view buttonFor(std::string_view screenClass, SDK::UUserWidget* screen);
        void play(const gambit::Round& round);
        void plan(const gambit::Table& table);
        void pressNext(const gambit::Round& round, const gambit::Move& move);
        void checkScore();
        void logChanges();
        void locateScreens(Clock::time_point now);
        // The open screen of this class, or null.
        SDK::UUserWidget* findScreen(std::string_view className);
        void setCaption(std::string caption);
        void forgetRound();

        core::Field<int> m_goal{configPath("goal"), 0};
        core::Field<int> m_delay{configPath("delay_ms"), 150};
        core::Field<bool> m_showOnly{configPath("show_only"), false};
        core::Field<bool> m_showMove{configPath("show_move"), true};
        core::Field<bool> m_leaveShop{configPath("leave_shop"), false};
        core::Field<int> m_gate{configPath("nightmare_gate"), 0};

        // Shared with the render thread.
        std::mutex m_captionMutex;
        std::string m_caption;

        // Game thread.
        gambit::Session m_session;
        std::vector<sdk::WeakObject<SDK::USPGameMVVMViewModel>> m_viewModels;
        Clock::time_point m_nextScreenScan;
        Clock::time_point m_nextStep;
        std::optional<gambit::Table> m_planned;
        int m_plannedGoal = 0;
        int m_presses = 0;
        std::optional<Expected> m_expected;
        std::string_view m_screen;
        Clock::time_point m_nextAdvance;
        int m_advances = 0;
        std::string m_logged;

        // Shared with the worker. The outer optional is empty until it is done.
        std::mutex m_resultMutex;
        std::optional<std::optional<gambit::Move>> m_result;

        // Declared last so it is joined before the result it publishes to is destroyed.
        std::jthread m_worker;
    };

} // namespace cheat::features
