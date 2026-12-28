#include "pch.h"

#include "cheat/features/gambit/gambit_auto_play.h"

#include "cheat/features/register.h"
#include "cheat/features/umg.h"
#include "core/ui/notify.h"
#include "core/ui/overlay.h"

#include <array>
#include <bit>
#include <utility>

namespace cheat::features
{
    namespace
    {

        using gambit::CardMask;

        constexpr std::array goals{"Win in the fewest plays", "Highest single hand"};
        constexpr std::array gates{"Ask me", "Settle", "Enter"};

        constexpr std::chrono::milliseconds planBudget{500};
        constexpr std::chrono::seconds screenScanInterval{1};
        // Screens between rounds animate in, and take a moment to close.
        constexpr std::chrono::milliseconds screenSettleTime{700};
        constexpr std::chrono::seconds screenRetryTime{2};
        constexpr int maxAdvances = 5;
        // Selecting takes at most ten clicks, so more means that clicks have no effect.
        constexpr int maxPresses = 25;

        constexpr std::string_view roundStart = "UMG_Balatro_RoundStart_C";
        constexpr std::string_view opponentScore = "UMG_Balatro_OpponentScore_C";
        constexpr std::string_view victory = "UMG_Balatro_ChallengeVictory_C";
        constexpr std::string_view shop = "UMG_Balatro_Shop_C";
        constexpr std::string_view run = "UMG_Balatro_Run_C";

        std::string cardName(const gambit::Card& card)
        {
            constexpr std::array<std::string_view, 14> ranks{
                "?", "A", "2", "3", "4", "5", "6", "7", "8", "9", "10", "J", "Q", "K"};
            constexpr std::string_view suits = "?SHDC";
            if (card.buff == gambit::Buff::stone) return "Stone";
            return std::format("{}{}",
                               ranks[card.number < ranks.size() ? card.number : 0],
                               suits[card.suit < suits.size() ? card.suit : 0]);
        }

        std::string describe(const gambit::Table& table, const gambit::Move& move)
        {
            std::string cards;
            for (std::size_t i = 0; i < table.hand.size(); ++i)
            {
                if (move.cards >> i & 1) cards += ' ' + cardName(table.hand[i]);
            }
            return std::format("{}{}  {}{}  {:.0f}",
                               move.discard ? "Discard" : "Play",
                               cards,
                               move.discard ? "for " : "",
                               gambit::name(move.hand.type),
                               move.hand.score);
        }

        // The panel shows an ace as 14.
        bool showsCard(const SDK::UCardData* item, const gambit::Card& card)
        {
            constexpr int ace = 1;
            constexpr int shownAce = 14;
            return item && item->EntryWidget && static_cast<int>(item->Suit) == card.suit &&
                   static_cast<int>(item->Rank) == (card.number == ace ? shownAce : card.number);
        }

        bool click(SDK::UWidget* widget)
        {
            if (const auto* button = sdk::cast<SDK::UButton>(widget))
                return umg::fire(button->OnClicked) > 0;
            const umg::ClickEvent* event = umg::clickEvent(widget, "ButtonClickedEvent");
            return event && umg::fire(*event) > 0;
        }

        bool press(SDK::UUserWidget* screen, std::string_view member)
        {
            SDK::UWidget* button = umg::child(screen, member);
            const bool pressed = umg::isShown(button) && click(button);
            if (!pressed) LOG_WARNING("Gambit Auto Play: {} could not be pressed", member);
            return pressed;
        }

    } // namespace

    GambitAutoPlay::GambitAutoPlay()
        : Feature({
              .id = "gambit_auto_play",
              .name = "Auto Play",
              .section = sections::gambit,
              .description = "Picks the best cards using the coming draws and plays them.",
          })
    {
    }

    void GambitAutoPlay::drawMenu()
    {
        core::ui::combo("Goal", m_goal, goals);
        core::ui::toggle("Only show the best move", m_showOnly);
        if (!m_showOnly) core::ui::sliderInt("Action delay", m_delay, 50, 1000, "%d ms");
        core::ui::toggle("Show move on screen", m_showMove);
        if (m_showOnly) return;
        core::ui::toggle("Leave the shop", m_leaveShop);
        core::ui::combo("Nightmare rounds", m_gate, gates);
    }

    void GambitAutoPlay::drawOverlay()
    {
        if (!m_showMove && !m_showOnly) return;
        std::string caption;
        {
            const std::scoped_lock lock(m_captionMutex);
            caption = m_caption;
        }
        if (!caption.empty()) core::ui::overlay::banner(caption.c_str(), 0.12f, 26.0f);
    }

    void GambitAutoPlay::onTick(float)
    {
        const auto now = Clock::now();
        if (now < m_nextStep) return;
        m_nextStep = now + std::chrono::milliseconds(std::clamp(m_delay.get(), 50, 1000));

        const bool loaded = m_session.refresh();
        logChanges();
        if (!loaded || !m_session.manager())
        {
            forgetRound();
            return;
        }
        checkScore();
        locateScreens(now);
        if (advance(now) || !m_session.playing())
        {
            forgetRound();
            return;
        }
        if (const auto round = m_session.readRound()) play(*round);
    }

    void GambitAutoPlay::onDisable()
    {
        forgetRound();
        m_viewModels.clear();
        m_nextScreenScan = {};
        m_expected.reset();
        m_screen = {};
        m_logged.clear();
    }

    void GambitAutoPlay::forgetRound()
    {
        m_worker = {};
        m_planned.reset();
        setCaption({});
    }

    void GambitAutoPlay::setCaption(std::string caption)
    {
        const std::scoped_lock lock(m_captionMutex);
        m_caption = std::move(caption);
    }

    void GambitAutoPlay::logChanges()
    {
        SDK::UUserWidget* screen = findScreen(run);
        const auto* panel = sdk::cast<SDK::UCardPanel>(umg::child(screen, "CardPanel_Hand"));
        std::string state = std::format("{}, {} view models, table {}, {} cards shown",
                                        m_session.describe(),
                                        m_viewModels.size(),
                                        screen != nullptr,
                                        panel ? panel->Items.Num() : -1);
        if (state == m_logged) return;
        LOG_INFO("Gambit Auto Play: {}", state);
        m_logged = std::move(state);
    }

    void GambitAutoPlay::checkScore()
    {
        if (!m_expected) return;
        const double score = m_session.score();
        if (score == m_expected->before) return;
        // A mismatch means a chance effect, or a rule the port misses.
        LOG_INFO("Gambit Auto Play: expected a total of {:.0f}, the game counted {:.0f}",
                 m_expected->after,
                 score);
        m_expected.reset();
    }

    SDK::UUserWidget* GambitAutoPlay::findScreen(std::string_view className)
    {
        for (const auto& weak : m_viewModels)
        {
            const SDK::USPGameMVVMViewModel* model = weak.get();
            if (!model || model->bUnInitializing) continue;
            for (const auto& entry : model->IDToUserWidget)
            {
                SDK::UUserWidget* widget = entry.Value();
                if (widget && widget->Class && widget->Class->GetName() == className &&
                    umg::isShown(widget))
                    return widget;
            }
        }
        return nullptr;
    }

    void GambitAutoPlay::locateScreens(Clock::time_point now)
    {
        if (now < m_nextScreenScan) return;
        for (const std::string_view screen : {run, roundStart, opponentScore, victory, shop})
        {
            if (findScreen(screen)) return;
        }
        m_nextScreenScan = now + screenScanInterval;
        m_viewModels = umg::findWidgets<SDK::USPGameMVVMViewModel>();
    }

    std::string_view GambitAutoPlay::buttonFor(std::string_view screenClass,
                                               SDK::UUserWidget* screen)
    {
        if (screenClass == roundStart) return "Btn_Click";
        if (screenClass == opponentScore) return "Btn_Close";
        if (screenClass == shop) return m_leaveShop ? "Btn_2" : std::string_view{};
        if (umg::isShown(umg::child(screen, "Btn_Close"))) return "Btn_Close";
        // The way into the Nightmare rounds ends the run or risks it, so it is a choice.
        switch (static_cast<Gate>(m_gate.get()))
        {
        case Gate::settle:
            return "Btn_Settle";
        case Gate::enter:
            return "Btn_Nightmare";
        default:
            return {};
        }
    }

    bool GambitAutoPlay::advance(Clock::time_point now)
    {
        for (const std::string_view screenClass : {roundStart, opponentScore, victory, shop})
        {
            SDK::UUserWidget* screen = findScreen(screenClass);
            if (!screen) continue;
            if (m_screen != screenClass)
            {
                m_screen = screenClass;
                m_nextAdvance = now + screenSettleTime;
                m_advances = 0;
            }
            if (m_showOnly || now < m_nextAdvance || m_advances >= maxAdvances) return true;
            const std::string_view button = buttonFor(screenClass, screen);
            if (button.empty()) return true;
            m_nextAdvance = now + screenRetryTime;
            ++m_advances;
            if (press(screen, button)) LOG_INFO("Gambit Auto Play: left {}", screenClass);
            return true;
        }
        m_screen = {};
        return false;
    }

    void GambitAutoPlay::plan(const gambit::Table& table)
    {
        m_worker = {};
        {
            const std::scoped_lock lock(m_resultMutex);
            m_result.reset();
        }
        m_planned = table;
        m_plannedGoal = m_goal;
        m_presses = 0;
        const auto goal =
            m_plannedGoal == 1 ? gambit::Goal::highestHand : gambit::Goal::fewestPlays;
        m_worker = std::jthread(
            [this, table, goal](std::stop_token stop)
            {
                auto move = gambit::findMove(table, goal, planBudget, stop);
                if (stop.stop_requested()) return;
                const std::scoped_lock lock(m_resultMutex);
                m_result = std::move(move);
            });
    }

    void GambitAutoPlay::play(const gambit::Round& round)
    {
        if (m_planned != round.table || m_plannedGoal != m_goal)
        {
            setCaption({});
            plan(round.table);
            return;
        }
        std::optional<gambit::Move> move;
        {
            const std::scoped_lock lock(m_resultMutex);
            if (!m_result) return;
            move = *m_result;
        }
        if (!move) return;
        setCaption(describe(round.table, *move));
        if (!m_showOnly && m_session.acceptsInput() && m_presses <= maxPresses)
            pressNext(round, *move);
    }

    void GambitAutoPlay::pressNext(const gambit::Round& round, const gambit::Move& move)
    {
        const gambit::Table& table = round.table;
        SDK::UUserWidget* screen = findScreen(run);
        auto* panel = sdk::cast<SDK::UCardPanel>(umg::child(screen, "CardPanel_Hand"));
        if (!panel || panel->Items.Num() != static_cast<int>(table.hand.size())) return;
        for (int i = 0; i < panel->Items.Num(); ++i)
        {
            if (!showsCard(panel->Items[i], table.hand[static_cast<std::size_t>(i)])) return;
        }

        if (++m_presses > maxPresses)
        {
            LOG_WARNING("Gambit Auto Play: the table does not react to clicks");
            core::ui::notify::push(core::ui::notify::Type::warning,
                                   "Auto Play is stuck. Play this hand yourself.");
            return;
        }

        // Unwanted cards first, since the game refuses a sixth.
        const CardMask unwanted = round.selected & ~move.cards;
        const CardMask missing = move.cards & ~round.selected;
        if (const CardMask change = unwanted ? unwanted : missing)
        {
            // A card sits in the panel without a slot of its own, so its visibility says nothing.
            click(umg::child(panel->Items[std::countr_zero(change)]->EntryWidget, "Btn_Click"));
            return;
        }
        LOG_INFO("Gambit Auto Play: {} ({:.0f} of {:.0f}, {} plays, {} discards, {} in the deck, "
                 "{} jokers)",
                 describe(table, move),
                 table.score,
                 table.target,
                 table.plays,
                 table.discards,
                 table.deck.size(),
                 table.jokers.size());
        if (!move.discard) m_expected = {table.score, table.score + move.hand.score};
        press(screen, move.discard ? "Btn_Discard" : "Btn_Play");
    }

} // namespace cheat::features
