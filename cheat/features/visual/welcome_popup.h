#pragma once

#include <cppsdk/SDK/UMG_Popup_Decision_classes.hpp>

#include <chrono>

namespace cheat::features
{

    // Shows a built-in, once-per-login welcome modal using a dedicated instance of the game's
    // decision popup widget class so it never shares state or delegates with the game's own popups.
    class WelcomePopup final : public core::Feature
    {
        public:
        WelcomePopup();
        void onEnable() override;
        void onDisable() override;
        void onTick(float deltaSeconds) override;

        private:
        using Clock = std::chrono::steady_clock;

        enum class Phase
        {
            waitingForWorld,
            readyToShow,
            visible,
            dismissed,
        };

        static bool gameplayActive();

        bool isTransitioning(Clock::time_point now);
        bool gamePopupBusy(Clock::time_point now);
        SDK::UClass* resolvePopupClass(Clock::time_point now);
        bool spawnPopup(SDK::UClass& popupClass, SDK::APlayerController& controller,
                        SDK::UWorld& world);
        void destroyPopup();
        void acquireInput(SDK::APlayerController& controller, SDK::UUMG_Popup_Decision_C& popup);
        void releaseInput();

        Phase m_phase = Phase::waitingForWorld;
        bool m_shownInCurrentLogin = false;
        bool m_busyLogged = false;
        bool m_failureLogged = false;
        bool m_inputOwned = false;
        bool m_usedInputHubCursor = false;
        bool m_previousShowCursor = false;
        bool m_confirmArmed = false;
        bool m_enterWasDown = false;
        bool m_escapeWasDown = false;
        unsigned m_labelRefreshes = 0;
        unsigned m_spawnAttempts = 0;

        Clock::time_point m_nextScan{};
        Clock::time_point m_readyAt{};
        Clock::time_point m_retryAt{};
        Clock::time_point m_outOfWorldSince{};

        sdk::WeakObject<SDK::UClass> m_popupClass;
        sdk::WeakObject<SDK::UUMG_Popup_Decision_C> m_popup;
        sdk::WeakObject<SDK::UUMG_Popup_Decision_C> m_gamePopup;
        sdk::WeakObject<SDK::UUserWidget> m_loadingUi;
        sdk::WeakObject<SDK::APlayerController> m_controller;
    };

} // namespace cheat::features
