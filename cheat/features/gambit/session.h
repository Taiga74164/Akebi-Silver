#pragma once

#include "cheat/features/gambit/rules.h"
#include "cheat/features/lua_modules.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cheat::features::gambit
{

    struct Round
    {
        Table table;
        // Which of Table::hand the player has raised.
        CardMask selected = 0;
    };

    // Scarlet Gambit as the client's Lua holds it. Game thread only. Tables are 0 when missing,
    // and valid until the next tick at most.
    class Session
    {
        public:
        // Looks everything up again. False when the card game is not loaded.
        bool refresh();

        std::uintptr_t data() const
        {
            return m_data;
        }
        // The current run, 0 outside one.
        std::uintptr_t manager() const
        {
            return m_manager;
        }
        std::uintptr_t constants() const;
        // The game's scoring row for each hand type, by HandType.
        std::array<std::uintptr_t, static_cast<std::size_t>(HandType::count)> handRows() const;

        // Between dealing the first hand and the end of the round.
        bool playing() const;
        // False while cards move or a menu covers the table.
        bool acceptsInput() const;
        double score() const;
        // Nothing while the hand on screen and the one in Lua differ, as during a deal.
        std::optional<Round> readRound() const;
        // What was found, for the log.
        std::string describe() const;

        private:
        std::uintptr_t runScreen() const;

        std::shared_ptr<LuaState> m_lua = LuaState::shared();
        lua_modules::System m_system;
        std::uintptr_t m_data = 0;
        std::uintptr_t m_module = 0;
        std::uintptr_t m_controller = 0;
        std::uintptr_t m_manager = 0;
    };

} // namespace cheat::features::gambit
