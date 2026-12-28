#include "pch.h"

#include "cheat/features/gambit/gambit_modifiers.h"

#include "cheat/features/register.h"

namespace cheat::features
{
    namespace
    {

        // Reading the Lua tables costs too much for every frame, and plays are seconds apart.
        constexpr std::chrono::milliseconds applyInterval{100};
        // The game checks for a lost round in the same call that spends the play, so the last one
        // can never be used.
        constexpr double keptPlays = 2.0;
        constexpr double keptDiscards = 1.0;
        // The game's own button switches between 1x and 2x. Anything faster is a value of ours
        // that the game saved to its settings.
        constexpr double fastestGameAnimation = 2.0;

        void keepAtLeast(std::uintptr_t table, std::string_view key, double least)
        {
            const std::uintptr_t slot = sdk::lua::fieldSlot(table, key);
            const auto current = slot ? sdk::lua::readSlot(slot).number() : std::nullopt;
            if (current && *current < least) sdk::lua::setNumber(slot, least);
        }

    } // namespace

    GambitModifiers::GambitModifiers()
        : Feature({
              .id = "gambit_modifiers",
              .name = "Modifiers",
              .section = sections::gambit,
              .description = "Bends the card game's rules. The server receives the final scores.",
          })
    {
    }

    void GambitModifiers::drawMenu()
    {
        core::ui::sliderInt("Hand multiplier", m_multiplier, 1, 1000, "%dx");
        core::ui::sliderInt("Extra hand cards, from the next round", m_extraCards, 0, 8, "+%d");
        core::ui::toggle("Unlimited plays", m_unlimitedPlays);
        core::ui::toggle("Unlimited discards", m_unlimitedDiscards);
        core::ui::sliderInt("Animation speed", m_animationSpeed, 1, 5, "%dx");
    }

    void GambitModifiers::onTick(float)
    {
        const auto now = Clock::now();
        if (now < m_nextApply) return;
        m_nextApply = now + applyInterval;
        apply({.multiplier = std::clamp(m_multiplier.get(), 1, 1000),
               .extraCards = std::clamp(m_extraCards.get(), 0, 8),
               .animationSpeed = std::clamp(m_animationSpeed.get(), 1, 5),
               .unlimitedPlays = m_unlimitedPlays,
               .unlimitedDiscards = m_unlimitedDiscards});
    }

    void GambitModifiers::onDisable()
    {
        apply({});
        m_nextApply = {};
    }

    void GambitModifiers::keep(Hold& hold, std::uintptr_t table, std::string_view key, bool active,
                               const std::function<double(double)>& change)
    {
        if (!active && !hold.active) return;
        const std::uintptr_t slot = table ? sdk::lua::fieldSlot(table, key) : 0;
        const auto current = slot ? sdk::lua::readSlot(slot).number() : std::nullopt;
        if (!current) return;
        // A replaced table took the held value with it.
        const bool held = hold.active && hold.table == table && *current == hold.written;
        if (!held) hold = {.table = table, .original = *current};
        if (active)
        {
            const double wanted = change(hold.original);
            if (*current != wanted) sdk::lua::setNumber(slot, wanted);
            // Lua may round it to an integer.
            hold.written = sdk::lua::readSlot(slot).number().value_or(wanted);
            hold.active = true;
            return;
        }
        if (held) sdk::lua::setNumber(slot, hold.original);
        hold.active = false;
    }

    void GambitModifiers::apply(const Settings& settings)
    {
        if (!m_session.refresh()) return;

        const auto rows = m_session.handRows();
        const auto multiply = [&](double value) { return value * settings.multiplier; };
        for (std::size_t type = 0; type < rows.size(); ++type)
        {
            const bool active = settings.multiplier != 1;
            keep(m_rates[type], rows[type], "Rate", active, multiply);
            keep(m_growthRates[type], rows[type], "GrowthRate", active, multiply);
        }
        keep(m_handLimit,
             m_session.constants(),
             "HandLimit",
             settings.extraCards != 0,
             [&](double limit) { return limit + settings.extraCards; });
        keep(m_animation,
             m_session.data(),
             "FlowAnimationScale",
             settings.animationSpeed > 1,
             [&](double) { return static_cast<double>(settings.animationSpeed); });
        if (m_animation.original > fastestGameAnimation) m_animation.original = 1.0;
        if (!m_session.playing()) return;
        if (settings.unlimitedPlays) keepAtLeast(m_session.manager(), "HandsRemaining", keptPlays);
        if (settings.unlimitedDiscards)
            keepAtLeast(m_session.manager(), "DiscardsRemaining", keptDiscards);
    }

} // namespace cheat::features
