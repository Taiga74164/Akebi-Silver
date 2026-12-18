#pragma once

#include <chrono>
#include <optional>

namespace cheat::features
{

    // A request to the global time system that stops everything but the player. The system
    // serves such requests out of combat only.
    class FreezeWorld final : public core::Feature
    {
        public:
        FreezeWorld();

        void onTick(float deltaSeconds) override;
        void onDisable() override;

        private:
        void cancel();

        // Game thread. The key of the request held.
        std::optional<std::int32_t> m_request;
        std::chrono::steady_clock::time_point m_nextRequest;
        int m_logs = 0;
    };

} // namespace cheat::features
