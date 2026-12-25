#include "pch.h"

#include "cheat/features/lua_state.h"

#include "sdk/lua.h"

#include <cppsdk/SDK/UnLua_classes.hpp>

namespace cheat::features
{
    namespace
    {

        // Collecting the roots walks all of GObjects.
        constexpr std::chrono::seconds attemptInterval{5};

    } // namespace

    std::shared_ptr<LuaState> LuaState::shared()
    {
        static std::mutex mutex;
        static std::weak_ptr<LuaState> instance;
        std::scoped_lock lock(mutex);
        std::shared_ptr<LuaState> state = instance.lock();
        if (!state)
        {
            state = std::make_shared<LuaState>();
            instance = state;
        }
        return state;
    }

    void LuaState::request()
    {
        if (m_status == Status::searching || m_status == Status::found) return;
        const auto now = std::chrono::steady_clock::now();
        if (now < m_nextAttempt) return;
        m_nextAttempt = now + attemptInterval;

        // Collected here because walking GObjects is only safe on the game thread.
        std::vector<std::uintptr_t> roots;
        const auto addRoot = [&](const SDK::UObject& object)
        { roots.push_back(reinterpret_cast<std::uintptr_t>(&object)); };
        sdk::forEachInstance<SDK::ULuaEnvLocator>(addRoot);
        sdk::forEachInstance<SDK::UUnLuaManager>(addRoot);
        if (roots.empty() || roots == m_roots) return;
        m_roots = roots;
        m_status = Status::searching;

        m_worker = std::jthread(
            [this, roots = std::move(roots)](std::stop_token stop)
            {
                std::uintptr_t state = sdk::lua::findGlobalStateFrom(roots);
                if (state)
                {
                    LOG_INFO("Lua state 0x{:X} found from {} UnLua objects", state, roots.size());
                }
                else
                {
                    LOG_INFO("Lua state not reachable from UnLua objects, scanning memory");
                    state = sdk::lua::scanForGlobalState(stop);
                    if (state) LOG_INFO("Lua state 0x{:X} found by memory scan", state);
                }
                if (stop.stop_requested()) return;
                if (!state) LOG_WARNING("Lua state not found");
                m_state = state;
                m_status = state ? Status::found : Status::failed;
            });
    }

} // namespace cheat::features
