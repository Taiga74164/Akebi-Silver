#pragma once

#include <optional>

namespace cheat::features
{

    // Holds the engine's frame rate cap, which the game rewrites when a graphics option changes.
    class FpsUnlock final : public core::Feature
    {
        public:
        FpsUnlock();

        void drawMenu() override;
        std::string statusText() const override;

        void onTick(float deltaSeconds) override;
        void onDisable() override;

        private:
        core::Field<int> m_limit{configPath("limit"), 0};

        // Game thread. The game's cap, and the one last written here.
        std::optional<float> m_original;
        std::optional<float> m_written;
    };

} // namespace cheat::features
