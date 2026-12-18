#pragma once

namespace cheat::features
{

    // A camera actor of our own as the view target, steered here while the game's input is held.
    // The player character keeps its controller, so the game's role and input state stay intact.
    class FreeCamera final : public core::Feature
    {
        public:
        FreeCamera();

        void drawMenu() override;

        void onTick(float deltaSeconds) override;
        void onDisable() override;
        void onIdle() override;

        private:
        SDK::ACameraActor* spawn(SDK::APlayerController& controller);
        void steer(float deltaSeconds);
        void watchCharacter();
        void holdCharacter();

        core::Field<float> m_speed{configPath("speed"), 1500.0f};
        core::Field<float> m_boost{configPath("boost"), 3.0f};
        core::Field<float> m_sensitivity{configPath("sensitivity"), 0.1f};
        core::Field<float> m_smoothing{configPath("smoothing"), 0.08f};

        // Game thread.
        sdk::WeakObject<SDK::ACameraActor> m_camera;
        sdk::WeakObject<SDK::AActor> m_gameTarget;
        SDK::FVector m_location;
        SDK::FRotator m_rotation;
        SDK::FRotator m_aim;
        int m_targetLogs = 0;

        sdk::WeakObject<SDK::AActor> m_character;
        sdk::WeakObject<SDK::USPCommonMoveComponent> m_movement;
        SDK::FVector m_feet;
        bool m_holding = false;
    };

} // namespace cheat::features
