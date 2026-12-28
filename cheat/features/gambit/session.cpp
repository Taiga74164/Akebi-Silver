#include "pch.h"

#include "cheat/features/gambit/session.h"

#include <charconv>
#include <utility>

namespace cheat::features::gambit
{
    namespace
    {

        using lua_modules::follow;
        using lua_modules::tableField;
        using sdk::lua::Tag;
        using sdk::lua::Value;

        constexpr int maxClassDepth = 8;
        // BlindStatusMap.BALATRO_BLIND_STATUS_PLAYING
        constexpr std::int64_t roundPlaying = 1;

        // An instance copies an inherited value into itself on first use, so until then the value
        // is only on its class or a parent.
        Value inherited(std::uintptr_t object, std::string_view key)
        {
            Value value = sdk::lua::field(object, key);
            std::uintptr_t type = sdk::lua::metatable(object);
            for (int depth = 0; value.isNil() && type && depth < maxClassDepth; ++depth)
            {
                value = sdk::lua::field(type, key);
                type = tableField(type, "Super");
            }
            return value;
        }

        std::uintptr_t inheritedTable(std::uintptr_t object, std::string_view key)
        {
            const Value value = object ? inherited(object, key) : Value{};
            return value.tag == Tag::table ? value.object() : 0;
        }

        // The game wraps its data tables, and each row, in read-only proxies.
        std::uintptr_t unwrap(std::uintptr_t table)
        {
            const std::uintptr_t inner = tableField(table, "__protected");
            return inner ? inner : table;
        }

        double number(const Value& value, double fallback = 0.0)
        {
            if (const auto result = value.number()) return *result;
            const auto text = sdk::lua::toString(value);
            if (!text) return fallback;
            double result = 0.0;
            const auto [end, error] =
                std::from_chars(text->data(), text->data() + text->size(), result);
            return error == std::errc{} ? result : fallback;
        }

        double numberField(std::uintptr_t table, std::string_view key, double fallback = 0.0)
        {
            return number(sdk::lua::field(table, key), fallback);
        }

        int wholeField(std::uintptr_t table, std::string_view key)
        {
            return static_cast<int>(numberField(table, key));
        }

        // Unset enum fields are nil or -1.
        std::uint8_t enumField(std::uintptr_t table, std::string_view key)
        {
            return static_cast<std::uint8_t>(std::clamp(wholeField(table, key), 0, 0xFF));
        }

        // The values under 1 to n.
        std::vector<Value> items(std::uintptr_t list)
        {
            std::vector<std::pair<std::int64_t, Value>> numbered;
            for (const sdk::lua::Entry& entry : sdk::lua::entries(list))
            {
                if (const auto index = entry.key.integer(); index && !entry.value.isNil())
                    numbered.emplace_back(*index, entry.value);
            }
            std::ranges::sort(numbered, {}, &std::pair<std::int64_t, Value>::first);
            std::vector<Value> values;
            values.reserve(numbered.size());
            for (const auto& [index, value] : numbered)
                values.push_back(value);
            return values;
        }

        Card readCard(const Value& card)
        {
            const std::uint8_t buff = enumField(card.object(), "BuffType");
            return {.number = enumField(card.object(), "Number"),
                    .suit = enumField(card.object(), "Suit"),
                    .buff = buff < std::to_underlying(Buff::count) ? static_cast<Buff>(buff)
                                                                   : Buff::none,
                    .edition = static_cast<Edition>(enumField(card.object(), "Edition"))};
        }

        std::vector<Card> readCards(std::uintptr_t list)
        {
            std::vector<Card> cards;
            for (const Value& card : items(list))
            {
                if (card.tag == Tag::table) cards.push_back(readCard(card));
            }
            return cards;
        }

        std::string_view counterField(JokerType type)
        {
            switch (type)
            {
            case JokerType::constellation:
                return "PlanetsUsed";
            case JokerType::vampire:
                return "EnhancedCardCount";
            case JokerType::handLevelUp:
                return "TotalPlayCount";
            case JokerType::poorChips:
            case JokerType::poorMult:
                return "_pendingNonScoring";
            case JokerType::refreshMult:
            case JokerType::refreshFactor:
                return "SavedRefreshCount";
            case JokerType::cardDestruction:
            case JokerType::faceDestruction:
                return "DestructCount";
            case JokerType::luckyTrigger:
                return "LuckyTriggerCount";
            default:
                return {};
            }
        }

        Joker readJoker(std::uintptr_t object)
        {
            Joker joker{.type = static_cast<JokerType>(enumField(object, "JokerType")),
                        .edition = static_cast<Edition>(enumField(object, "Edition")),
                        .chips = numberField(object, "Chips"),
                        .mult = numberField(object, "Mult"),
                        .factor = numberField(object, "MultMultiplier", 1.0)};
            for (const Value& param : items(tableField(object, "Params")))
                joker.params.push_back(number(param));
            if (const std::string_view counter = counterField(joker.type); !counter.empty())
                joker.counter = numberField(object, counter);
            if (joker.type == JokerType::refreshFactor)
                joker.counter -= numberField(object, "RefreshCountAfterBuy");
            return joker;
        }

    } // namespace

    bool Session::refresh()
    {
        m_data = m_system.get(*m_lua, "Balatro", "Data", "handCfgs");
        m_module = tableField(m_data, "ParentSubModule");
        m_controller = tableField(m_data, "GameController");
        m_manager = tableField(m_controller, "GameManager");
        return m_data != 0;
    }

    std::uintptr_t Session::constants() const
    {
        return inheritedTable(inheritedTable(m_module, "SubModuleConfig"), "GameConstants");
    }

    std::array<std::uintptr_t, static_cast<std::size_t>(HandType::count)> Session::handRows() const
    {
        std::array<std::uintptr_t, static_cast<std::size_t>(HandType::count)> rows{};
        for (const Value& value : items(unwrap(tableField(m_data, "handCfgs"))))
        {
            const std::uintptr_t row = value.tag == Tag::table ? unwrap(value.object()) : 0;
            const std::size_t type = row ? enumField(row, "Type") : rows.size();
            if (type < rows.size()) rows[type] = row;
        }
        return rows;
    }

    bool Session::playing() const
    {
        return sdk::lua::field(m_controller, "BlindState").integer() == roundPlaying;
    }

    bool Session::acceptsInput() const
    {
        return sdk::lua::field(m_module, "bStepEnableInput").tag == Tag::boolTrue &&
               sdk::lua::field(m_module, "bIsShowPauseUI").tag != Tag::boolTrue;
    }

    double Session::score() const
    {
        return numberField(m_controller, "TotalScore");
    }

    std::uintptr_t Session::runScreen() const
    {
        const std::uintptr_t screens = tableField(m_module, "ViewModel");
        const auto id =
            sdk::lua::field(tableField(screens, "ControllerNameToID"), "UMG_Balatro_Run").integer();
        if (!id) return 0;
        for (const sdk::lua::Entry& entry : sdk::lua::entries(tableField(screens, "ControllerMap")))
        {
            if (entry.key.integer() == id && entry.value.tag == Tag::table)
                return entry.value.object();
        }
        return 0;
    }

    std::string Session::describe() const
    {
        if (!m_data) return "card game not loaded";
        const std::uintptr_t screen = runScreen();
        return std::format("module {}, constants {}, {} hand types, run {}, blind state {}, "
                           "{} hand cards, screen {} with {} in order and {} choices",
                           m_module != 0,
                           constants() != 0,
                           std::ranges::count_if(handRows(), [](auto row) { return row != 0; }),
                           m_manager != 0,
                           sdk::lua::field(m_controller, "BlindState").integer().value_or(-1),
                           items(tableField(m_manager, "HandCards")).size(),
                           screen != 0,
                           items(tableField(screen, "Order")).size(),
                           items(tableField(screen, "ChooseCardList")).size());
    }

    std::optional<Round> Session::readRound() const
    {
        const std::uintptr_t screen = runScreen();
        if (!m_manager || !screen || sdk::lua::field(screen, "isUseTarot").tag == Tag::boolTrue)
            return std::nullopt;

        Round round;
        Table& table = round.table;
        const std::vector<Card> hand = readCards(tableField(m_manager, "HandCards"));
        const std::vector<Value> order = items(tableField(screen, "Order"));
        const std::vector<Value> chosen = items(tableField(screen, "ChooseCardList"));
        if (hand.empty() || order.size() != hand.size() || chosen.size() != hand.size())
            return std::nullopt;
        for (const Value& position : order)
        {
            const auto index = static_cast<std::size_t>(position.integer().value_or(0)) - 1;
            if (index >= hand.size()) return std::nullopt;
            if (chosen[index].tag == Tag::boolTrue)
                round.selected |= CardMask{1} << table.hand.size();
            table.hand.push_back(hand[index]);
        }

        table.deck = readCards(tableField(m_manager, "DeckCards"));
        const std::vector<Card> played = readCards(tableField(m_manager, "PlayedCards"));
        const std::vector<Card> discarded = readCards(tableField(m_manager, "DiscardPile"));
        for (const auto* pile : std::initializer_list<const std::vector<Card>*>{
                 &table.hand, &table.deck, &played, &discarded})
        {
            table.cardCount += static_cast<int>(pile->size());
            for (const Card& card : *pile)
            {
                if (card.buff != Buff::none) ++table.buffCounts[std::to_underlying(card.buff)];
            }
        }
        table.playedPile = static_cast<int>(played.size());

        for (const Value& joker : items(tableField(m_manager, "JokerSlots")))
        {
            if (joker.tag == Tag::table) table.jokers.push_back(readJoker(joker.object()));
        }

        const auto rows = handRows();
        for (std::size_t type = 0; type < rows.size(); ++type)
        {
            const std::uintptr_t row = rows[type];
            if (!row) continue;
            table.values[type] = {.chips = numberField(row, "Score"),
                                  .mult = numberField(row, "Rate"),
                                  .chipsPerLevel = numberField(row, "GrowthScore"),
                                  .multPerLevel = numberField(row, "GrowthRate")};
        }
        for (const sdk::lua::Entry& entry : sdk::lua::entries(tableField(m_manager, "HandLevels")))
        {
            const auto type = static_cast<std::size_t>(entry.key.integer().value_or(-1));
            if (type < table.values.size())
                table.values[type].level = static_cast<int>(number(entry.value, 1.0));
        }

        table.plays = wholeField(m_manager, "HandsRemaining");
        table.discards = wholeField(m_manager, "DiscardsRemaining");
        table.handLimit = wholeField(m_manager, "HandLimit");
        table.shopRefreshes = wholeField(m_manager, "ShopRefreshCount");
        table.target = numberField(m_manager, "TargetScore");
        table.score = score();
        return round;
    }

} // namespace cheat::features::gambit
