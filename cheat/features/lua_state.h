#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

namespace cheat::features
{

    // Finds the game's Lua state once, in the background, for every feature that reads Lua. The
    // features hold it, so the search thread is joined when they are destroyed on unload.
    class LuaState
    {
        public:
        enum class Status : std::uint8_t
        {
            idle,
            searching,
            found,
            failed,
        };

        static std::shared_ptr<LuaState> shared();

        // Game thread: starts the search once UnLua objects exist, and again after a failed one
        // when they have changed.
        void request();
        Status status() const
        {
            return m_status;
        }
        // The global_State, or 0 until found.
        std::uintptr_t get() const
        {
            return m_state;
        }

        private:
        std::atomic<Status> m_status{Status::idle};
        std::atomic<std::uintptr_t> m_state{0};
        std::vector<std::uintptr_t> m_roots;
        std::chrono::steady_clock::time_point m_nextAttempt{};

        // Declared last so it is joined before the state it publishes to is destroyed.
        std::jthread m_worker;
    };

} // namespace cheat::features
