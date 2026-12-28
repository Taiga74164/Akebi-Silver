#include "pch.h"

#include "cheat/features/gambit/rules.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <span>
#include <utility>

namespace cheat::features::gambit
{
    namespace
    {

        constexpr double bonusCardChips = 30.0;
        constexpr double stoneCardChips = 50.0;
        constexpr double multCardMult = 4.0;
        constexpr double glassCardFactor = 2.0;
        constexpr double steelCardFactor = 1.5;
        constexpr double foilChips = 50.0;
        constexpr double holographicMult = 10.0;
        constexpr double polychromeFactor = 1.5;
        constexpr double fullDeckCards = 52.0;
        constexpr int ace = 1;
        constexpr int aceHigh = 14;

        // Positions within the played cards.
        using PlayedMask = std::uint32_t;

        struct Played
        {
            std::array<Card, maxPlayedCards> cards{};
            int count = 0;

            PlayedMask all() const
            {
                return (1u << count) - 1;
            }
        };

        struct Rules
        {
            bool fourFinger = false;
            bool blurred = false;
            bool shortcut = false;
            bool splash = false;
            bool vision = false;

            int runLength() const
            {
                return fourFinger ? 4 : 5;
            }
        };

        // The part of the table that a planned move changes.
        struct State
        {
            std::vector<Card> hand;
            std::size_t deckLeft = 0;
            int plays = 0;
            int discards = 0;
            int playedPile = 0;
            int thrownAway = 0;
            double score = 0.0;
        };

        Rules rulesOf(std::span<const Joker> jokers)
        {
            Rules rules;
            for (const Joker& joker : jokers)
            {
                rules.fourFinger |= joker.type == JokerType::fourFinger;
                rules.blurred |= joker.type == JokerType::blurred;
                rules.shortcut |= joker.type == JokerType::shortcut;
                rules.splash |= joker.type == JokerType::splash;
                rules.vision |= joker.type == JokerType::vision;
            }
            return rules;
        }

        // Stone cards rank below everything, as in the game, where one can open a run to an ace
        // under Shortcut.
        int rankOf(const Card& card)
        {
            return card.buff == Buff::stone || card.number == 0 ? -1 : card.number;
        }

        bool isWild(const Card& card)
        {
            return card.suit == 0 || card.buff == Buff::wild;
        }

        int suitKey(const Card& card, const Rules& rules)
        {
            constexpr int spades = 1;
            constexpr int hearts = 2;
            if (!rules.blurred) return card.suit;
            return card.suit == spades || card.suit == hearts ? 1 : 2;
        }

        bool isFace(const Card& card, const Rules& rules)
        {
            return rules.vision || (card.number >= 11 && card.number <= 13);
        }

        PlayedMask suited(const Played& played, PlayedMask among, const Rules& rules, int minimum)
        {
            std::array<PlayedMask, 5> groups{};
            PlayedMask wild = 0;
            for (int i = 0; i < played.count; ++i)
            {
                const Card& card = played.cards[i];
                if (!(among >> i & 1) || card.buff == Buff::stone) continue;
                (isWild(card) ? wild : groups[suitKey(card, rules)]) |= 1u << i;
            }
            const PlayedMask best = *std::ranges::max_element(
                groups, {}, [](PlayedMask group) { return std::popcount(group); });
            return std::popcount(best | wild) >= minimum ? best | wild : 0;
        }

        PlayedMask longestRun(const Played& played, PlayedMask among, const Rules& rules,
                              int aceRank)
        {
            const auto rank = [&](int index)
            {
                const int value = rankOf(played.cards[index]);
                return value == ace ? aceRank : value;
            };
            std::array<int, maxPlayedCards> sorted{};
            int count = 0;
            for (int i = 0; i < played.count; ++i)
            {
                if (!(among >> i & 1)) continue;
                int slot = count++;
                for (; slot > 0 && rank(sorted[slot - 1]) > rank(i); --slot)
                    sorted[slot] = sorted[slot - 1];
                sorted[slot] = i;
            }

            const int maxGap = rules.shortcut ? 2 : 1;
            PlayedMask current = 1u << sorted[0];
            PlayedMask best = current;
            int previous = rank(sorted[0]);
            for (int i = 1; i < count; ++i)
            {
                const int gap = rank(sorted[i]) - previous;
                if (gap == 0) continue;
                current = gap <= maxGap ? current | 1u << sorted[i] : 1u << sorted[i];
                previous = rank(sorted[i]);
                if (std::popcount(current) > std::popcount(best)) best = current;
            }
            return std::popcount(best) >= rules.runLength() ? best : 0;
        }

        // With Four Finger a run may hold either card of a duplicated rank; the game keeps the
        // one whose suit is more common.
        PlayedMask preferCommonSuit(const Played& played, PlayedMask among, PlayedMask run,
                                    const Rules& rules)
        {
            std::array<int, 5> suitCount{};
            for (int i = 0; i < played.count; ++i)
            {
                const Card& card = played.cards[i];
                if ((among >> i & 1) && card.buff != Buff::stone && !isWild(card))
                    ++suitCount[suitKey(card, rules)];
            }
            const auto weight = [&](const Card& card)
            {
                if (card.buff == Buff::stone) return -1;
                return isWild(card) ? std::numeric_limits<int>::max()
                                    : suitCount[suitKey(card, rules)];
            };
            for (int i = 0; i < played.count; ++i)
            {
                if (!(among >> i & 1) || (run >> i & 1)) continue;
                for (int j = 0; j < played.count; ++j)
                {
                    if (!(run >> j & 1) || rankOf(played.cards[i]) != rankOf(played.cards[j]))
                        continue;
                    if (weight(played.cards[i]) > weight(played.cards[j]))
                        run = (run & ~(1u << j)) | 1u << i;
                    break;
                }
            }
            return run;
        }

        PlayedMask straight(const Played& played, PlayedMask among, const Rules& rules)
        {
            if (std::popcount(among) < rules.runLength()) return 0;
            const PlayedMask low = longestRun(played, among, rules, ace);
            const PlayedMask high = longestRun(played, among, rules, aceHigh);
            const PlayedMask run = std::popcount(low) >= std::popcount(high) ? low : high;
            return run && rules.fourFinger ? preferCommonSuit(played, among, run, rules) : run;
        }

        // Bit t is HandType t. The hand types these cards contain, and the cards that make up the
        // best one.
        struct Recognized
        {
            std::uint32_t types = 0;
            PlayedMask cards = 0;

            void add(HandType type, PlayedMask made)
            {
                if (!types) cards = made;
                types |= 1u << std::to_underlying(type);
            }
        };

        Recognized recognize(const Played& played, PlayedMask among, const Rules& rules)
        {
            const int size = std::popcount(among);
            std::array<PlayedMask, 14> ranks{};
            for (int i = 0; i < played.count; ++i)
            {
                if ((among >> i & 1) && rankOf(played.cards[i]) > 0)
                    ranks[rankOf(played.cards[i])] |= 1u << i;
            }
            const auto first = [](PlayedMask group, int count)
            {
                while (std::popcount(group) > count)
                    group &= ~std::bit_floor(group);
                return group;
            };
            PlayedMask four = 0;
            PlayedMask three = 0;
            PlayedMask exactlyThree = 0;
            PlayedMask exactlyTwo = 0;
            PlayedMask pair = 0;
            PlayedMask otherPair = 0;
            for (const PlayedMask group : ranks)
            {
                const int count = std::popcount(group);
                if (count >= 4) four = first(group, 4);
                if (count >= 3) three = first(group, 3);
                if (count == 3) exactlyThree = group;
                if (count == 2) exactlyTwo = group;
                if (count >= 2) (pair ? otherPair : pair) = first(group, 2);
            }

            Recognized result;
            const PlayedMask run = straight(played, among, rules);
            const PlayedMask flush =
                size >= rules.runLength() ? suited(played, among, rules, rules.runLength()) : 0;
            if (run && suited(played, run, rules, rules.runLength()))
                result.add(HandType::straightFlush, run);
            if (four) result.add(HandType::fourOfAKind, four);
            if (exactlyThree && exactlyTwo)
                result.add(HandType::fullHouse, exactlyThree | exactlyTwo);
            if (flush) result.add(HandType::flush, flush);
            if (run) result.add(HandType::straight, run);
            if (three) result.add(HandType::threeOfAKind, three);
            if (otherPair) result.add(HandType::twoPair, pair | otherPair);
            if (pair) result.add(HandType::pair, pair);
            return result;
        }

        PlayedMask highCard(const Played& played)
        {
            int best = 0;
            for (int i = 0; i < played.count; ++i)
            {
                if (rankOf(played.cards[i]) == ace) return 1u << i;
                if (rankOf(played.cards[i]) > rankOf(played.cards[best])) best = i;
            }
            return 1u << best;
        }

        double param(const Joker& joker, std::size_t index, double fallback = 0.0)
        {
            return index < joker.params.size() ? joker.params[index] : fallback;
        }

        // Several jokers list card ranks and end with the amount those ranks earn.
        bool listsRank(const Joker& joker, int number)
        {
            return !joker.params.empty() &&
                   std::find(joker.params.begin(), joker.params.end() - 1, number) !=
                       joker.params.end() - 1;
        }

        double lastParam(const Joker& joker)
        {
            return joker.params.empty() ? 0.0 : joker.params.back();
        }

        double steps(double count, double every)
        {
            return std::floor(count / std::max(every, 1.0));
        }

        int cardChips(const Card& card)
        {
            if (card.number == ace) return 11;
            return std::min<int>(card.number, 10);
        }

        bool matchesSuitJoker(const Joker& joker, const Card& card, const Rules& rules)
        {
            constexpr std::array<std::uint8_t, 5> suitOfType{0, 3, 2, 1, 4};
            const Card target{.suit = suitOfType[std::to_underlying(joker.type)]};
            return card.buff == Buff::wild || suitKey(card, rules) == suitKey(target, rules);
        }

        struct Total
        {
            double chips = 0.0;
            double mult = 0.0;
        };

        void applyEdition(Edition edition, Total& total)
        {
            if (edition == Edition::foil) total.chips += foilChips;
            if (edition == Edition::holographic) total.mult += holographicMult;
            if (edition == Edition::polychrome) total.mult *= polychromeFactor;
        }

        int retriggers(std::span<const Joker> jokers, const Card& card, const Rules& rules)
        {
            double count = 0.0;
            for (const Joker& joker : jokers)
            {
                if (joker.type == JokerType::failedStandUp && listsRank(joker, card.number))
                    count += lastParam(joker);
                if (joker.type == JokerType::comedyAndTragedy && isFace(card, rules))
                    count += param(joker, 0, 1.0);
            }
            return static_cast<int>(count);
        }

        void applyJokerToCard(const Joker& joker, const Card& card, bool firstFace,
                              const Rules& rules, Total& total)
        {
            switch (joker.type)
            {
            case JokerType::greed:
            case JokerType::lust:
            case JokerType::wrath:
            case JokerType::gluttony:
                if (matchesSuitJoker(joker, card, rules)) total.mult += param(joker, 0);
                break;
            case JokerType::fibonacci:
                if (listsRank(joker, card.number)) total.mult += lastParam(joker);
                break;
            case JokerType::oddTodd:
                if (listsRank(joker, card.number)) total.chips += lastParam(joker);
                break;
            case JokerType::triboulet:
                if (listsRank(joker, card.number)) total.mult *= lastParam(joker);
                break;
            case JokerType::evenSteven:
                if (card.number >= 2 && card.number <= 10 && card.number % 2 == 0)
                    total.mult += param(joker, 0);
                break;
            case JokerType::horrorFace:
                if (isFace(card, rules)) total.chips += param(joker, 0);
                break;
            case JokerType::faceMult:
                if (isFace(card, rules)) total.mult += param(joker, 0);
                break;
            case JokerType::photograph:
                if (firstFace) total.mult *= param(joker, 0, 1.0);
                break;
            default:
                break;
            }
        }

        struct Context
        {
            const Table& table;
            const State& state;
            const Rules& rules;
            const Played& played;
            PlayedMask scoring = 0;
            std::uint32_t types = 0;
            int mainLevel = 1;
            double levelSum = 0.0;
            int strippedBuffs = 0;
            std::array<int, static_cast<std::size_t>(Buff::count)> buffCounts{};

            bool contains(HandType type) const
            {
                return types >> std::to_underlying(type) & 1;
            }
            bool contains(double type) const
            {
                return type > 0.0 && type < std::to_underlying(HandType::count) &&
                       contains(static_cast<HandType>(static_cast<int>(type)));
            }
            int scoringCount() const
            {
                return std::popcount(scoring);
            }
            int unscoredCount() const
            {
                return played.count - scoringCount();
            }
        };

        bool allRanksDiffer(const Context& context)
        {
            std::uint32_t seen = 0;
            for (int i = 0; i < context.played.count; ++i)
            {
                if (!(context.scoring >> i & 1)) continue;
                const std::uint32_t bit = 1u << context.played.cards[i].number;
                if (seen & bit) return false;
                seen |= bit;
            }
            return context.scoringCount() >= 2;
        }

        int plainCount(const Context& context)
        {
            int count = 0;
            for (int i = 0; i < context.played.count; ++i)
                count += (context.scoring >> i & 1) && context.played.cards[i].buff == Buff::none;
            return count;
        }

        double buffedCards(const Context& context, const Joker& joker)
        {
            // The first two parameters are the interval and the amount, the rest buff types.
            double count = 0.0;
            for (std::size_t i = 2; i < joker.params.size(); ++i)
            {
                const auto buff = static_cast<std::size_t>(joker.params[i]);
                if (buff > 0 && buff < context.buffCounts.size()) count += context.buffCounts[buff];
            }
            return count;
        }

        void applyJoker(const Joker& joker, const Context& context, Total& total)
        {
            const Table& table = context.table;
            const State& state = context.state;
            switch (joker.type)
            {
            case JokerType::joyous:
            case JokerType::treacherous:
                if (!context.contains(HandType::pair)) break;
                (joker.type == JokerType::joyous ? total.mult : total.chips) += param(joker, 0);
                break;
            case JokerType::eccentric:
            case JokerType::cunning:
                if (!context.contains(HandType::threeOfAKind)) break;
                (joker.type == JokerType::eccentric ? total.mult : total.chips) += param(joker, 0);
                break;
            case JokerType::lunatic:
            case JokerType::clever:
                if (!context.contains(HandType::twoPair)) break;
                (joker.type == JokerType::lunatic ? total.mult : total.chips) += param(joker, 0);
                break;
            case JokerType::wild:
            case JokerType::insidious:
                if (!context.contains(HandType::straight)) break;
                (joker.type == JokerType::wild ? total.mult : total.chips) += param(joker, 0);
                break;
            case JokerType::zany:
            case JokerType::shrewd:
                if (!context.contains(HandType::flush)) break;
                (joker.type == JokerType::zany ? total.mult : total.chips) += param(joker, 0);
                break;
            case JokerType::constellation:
                total.mult *=
                    joker.factor + steps(joker.counter, param(joker, 0)) * param(joker, 1);
                break;
            case JokerType::tribe:
            case JokerType::order:
                if (context.contains(param(joker, 0))) total.mult *= param(joker, 1, 1.0);
                break;
            case JokerType::castle:
            case JokerType::king:
                total.chips += joker.chips;
                break;
            case JokerType::theBanner:
                total.chips += state.discards * param(joker, 0);
                break;
            case JokerType::theRunner:
                total.chips +=
                    joker.chips + (context.contains(param(joker, 0)) ? param(joker, 1) : 0.0);
                break;
            case JokerType::mysticSummit:
                if (state.discards == 0) total.mult += param(joker, 0);
                break;
            case JokerType::stone:
                total.chips +=
                    context.buffCounts[std::to_underlying(Buff::stone)] * param(joker, 1);
                break;
            case JokerType::hologram:
            case JokerType::useItem:
            case JokerType::discardGrow:
            case JokerType::oneTurnKill:
                total.mult *= joker.factor;
                break;
            case JokerType::abstract:
                total.mult +=
                    param(joker, 1) + static_cast<double>(table.jokers.size()) * param(joker, 0);
                break;
            case JokerType::acrobat:
                if (state.plays == 1) total.mult *= param(joker, 0, 1.0);
                break;
            case JokerType::steel:
                total.mult *=
                    1.0 + steps(buffedCards(context, joker), param(joker, 0)) * param(joker, 1);
                break;
            case JokerType::vampire:
                total.mult *=
                    param(joker, 2, 1.0) +
                    steps(joker.counter + context.strippedBuffs, param(joker, 0)) * param(joker, 1);
                break;
            case JokerType::discardMult:
                if (state.discards >= param(joker, 0)) total.mult += param(joker, 1);
                break;
            case JokerType::allLevelChips:
                total.chips += context.levelSum * param(joker, 0);
                break;
            case JokerType::allLevelMult:
                total.mult += context.levelSum * param(joker, 0);
                break;
            case JokerType::handGrow:
                total.mult +=
                    joker.mult + (context.contains(param(joker, 0)) ? param(joker, 1) : 0.0);
                break;
            case JokerType::poorChips:
                // The game compares against the pile of earlier plays, not against this one.
                total.chips +=
                    joker.chips +
                    steps(joker.counter + std::max(0, state.playedPile - context.scoringCount()),
                          param(joker, 0)) *
                        param(joker, 1);
                break;
            case JokerType::poorMult:
                total.mult +=
                    joker.mult + steps(joker.counter + context.unscoredCount(), param(joker, 0)) *
                                     param(joker, 1);
                break;
            case JokerType::refreshMult:
            {
                const double times = steps(joker.counter + table.shopRefreshes, param(joker, 0));
                total.chips += joker.chips + times * param(joker, 1);
                total.mult += joker.mult + times * param(joker, 3);
                break;
            }
            case JokerType::refreshFactor:
            {
                const double times = steps(joker.counter + table.shopRefreshes, param(joker, 0));
                total.chips += joker.chips + times * param(joker, 1);
                total.mult *= joker.factor + times * param(joker, 3);
                break;
            }
            case JokerType::handLevelChips:
                total.chips += steps(context.mainLevel, param(joker, 0)) * param(joker, 1);
                break;
            case JokerType::uniqueRanks:
                if (allRanksDiffer(context)) total.chips += param(joker, 0);
                break;
            case JokerType::suitStraight:
                total.chips += joker.chips;
                if (context.contains(HandType::straight) &&
                    suited(context.played,
                           context.played.all(),
                           context.rules,
                           static_cast<int>(param(joker, 0))))
                    total.chips += param(joker, 1);
                break;
            case JokerType::fullHand:
                total.mult +=
                    joker.mult + (context.scoringCount() == param(joker, 0) ? param(joker, 1) : 0);
                break;
            case JokerType::twoCards:
                if (context.scoringCount() == param(joker, 0)) total.mult += param(joker, 1);
                break;
            case JokerType::spareCards:
                total.chips += context.unscoredCount() * param(joker, 0);
                break;
            case JokerType::sparePair:
                total.mult +=
                    joker.mult + (context.unscoredCount() == param(joker, 0) ? param(joker, 1) : 0);
                break;
            case JokerType::cardDestruction:
                total.chips += param(joker, 1) + param(joker, 0) * joker.counter;
                break;
            case JokerType::faceDestruction:
            case JokerType::luckyTrigger:
                total.mult *= param(joker, 1, 1.0) + param(joker, 0) * joker.counter;
                break;
            case JokerType::thinDeck:
                total.mult += std::max(fullDeckCards - table.cardCount, 0.0) * param(joker, 0);
                break;
            case JokerType::markVariety:
                total.mult *= 1.0 + param(joker, 0) * static_cast<double>(std::ranges::count_if(
                                                          context.buffCounts.begin() + 1,
                                                          context.buffCounts.end(),
                                                          [](int count) { return count > 0; }));
                break;
            case JokerType::plainCards:
                total.chips += plainCount(context) * param(joker, 0);
                total.mult += plainCount(context) * param(joker, 1);
                break;
            default:
                break;
            }
        }

        ScoredHand score(const Table& table, const Rules& rules, const State& state, CardMask cards)
        {
            Played played;
            int heldSteel = 0;
            for (std::size_t i = 0; i < state.hand.size(); ++i)
            {
                if (cards >> i & 1)
                    played.cards[played.count++] = state.hand[i];
                else
                    heldSteel += state.hand[i].buff == Buff::steel;
            }
            if (played.count == 0) return {};

            const Recognized best = recognize(played, played.all(), rules);
            const HandType type = best.types ? static_cast<HandType>(std::countr_zero(best.types))
                                             : HandType::highCard;
            const PlayedMask made = best.types ? best.cards : highCard(played);
            PlayedMask scoring = made;
            for (int i = 0; i < played.count; ++i)
            {
                if (rules.splash || played.cards[i].buff == Buff::stone) scoring |= 1u << i;
            }
            // Jokers look only at what the scoring hand itself contains.
            std::uint32_t types = recognize(played, made, rules).types;
            if (!types) types = 1u << std::to_underlying(type);
            const auto mainType = static_cast<std::size_t>(std::countr_zero(types));

            std::array<int, static_cast<std::size_t>(HandType::count)> levels{};
            for (std::size_t i = 0; i < levels.size(); ++i)
                levels[i] = table.values[i].level;
            for (const Joker& joker : table.jokers)
            {
                if (joker.type != JokerType::handLevelUp || param(joker, 1) != mainType) continue;
                const double every = param(joker, 0);
                const auto upgraded = static_cast<std::size_t>(param(joker, 2));
                if (every > 0.0 && upgraded < levels.size() &&
                    steps(joker.counter + 1, every) > steps(joker.counter, every))
                    ++levels[upgraded];
            }
            double levelSum = 0.0;
            for (std::size_t i = std::to_underlying(HandType::straightFlush); i < levels.size();
                 ++i)
                levelSum += levels[i];

            const HandValue& value = table.values[std::to_underlying(type)];
            const int extraLevels = levels[std::to_underlying(type)] - 1;
            Total total{value.chips + value.chipsPerLevel * extraLevels,
                        value.mult + value.multPerLevel * extraLevels};

            auto buffCounts = table.buffCounts;
            int stripped = 0;
            if (std::ranges::contains(table.jokers, JokerType::vampire, &Joker::type))
            {
                for (int i = 0; i < played.count; ++i)
                {
                    const Buff buff = std::exchange(played.cards[i].buff, Buff::none);
                    if (buff == Buff::none) continue;
                    --buffCounts[std::to_underlying(buff)];
                    ++stripped;
                }
            }

            int firstFace = -1;
            for (int i = 0; i < played.count; ++i)
            {
                const Card& card = played.cards[i];
                if (!(scoring >> i & 1)) continue;
                if (card.buff == Buff::stone)
                {
                    total.chips += stoneCardChips;
                    applyEdition(card.edition, total);
                    continue;
                }
                if (firstFace < 0 && isFace(card, rules)) firstFace = i;
                const int triggers = 1 + retriggers(table.jokers, card, rules);
                for (int trigger = 0; trigger < triggers; ++trigger)
                {
                    total.chips += cardChips(card);
                    if (card.buff == Buff::bonus) total.chips += bonusCardChips;
                    if (card.buff == Buff::mult) total.mult += multCardMult;
                    if (card.buff == Buff::glass) total.mult *= glassCardFactor;
                    applyEdition(card.edition, total);
                    for (const Joker& joker : table.jokers)
                        applyJokerToCard(joker, card, i == firstFace, rules, total);
                }
            }
            total.mult *= std::pow(steelCardFactor, heldSteel);

            const Context context{.table = table,
                                  .state = state,
                                  .rules = rules,
                                  .played = played,
                                  .scoring = scoring,
                                  .types = types,
                                  .mainLevel = levels[mainType],
                                  .levelSum = levelSum,
                                  .strippedBuffs = stripped,
                                  .buffCounts = buffCounts};
            for (const Joker& joker : table.jokers)
            {
                applyJoker(joker, context, total);
                applyEdition(joker.edition, total);
            }
            return {type, std::floor(total.chips * total.mult)};
        }

        State initialState(const Table& table)
        {
            return {.hand = table.hand,
                    .deckLeft = table.deck.size(),
                    .plays = table.plays,
                    .discards = table.discards,
                    .playedPile = table.playedPile,
                    .score = table.score};
        }

        class Search
        {
            public:
            Search(const Table& table, Goal goal, std::chrono::milliseconds budget,
                   std::stop_token stop)
                : m_table(table)
                , m_rules(rulesOf(table.jokers))
                , m_goal(goal)
                , m_deadline(std::chrono::steady_clock::now() + budget)
                , m_stop(std::move(stop))
            {
            }

            std::optional<Move> run()
            {
                // Each pass keeps more lines than the last, so running out of time costs depth
                // of choice and never the answer.
                for (const std::size_t width : {std::size_t{3}, std::size_t{12}, std::size_t{48}})
                {
                    explore(width);
                    if (expired()) break;
                }
                if (m_stop.stop_requested()) return std::nullopt;
                return m_best ? m_best : m_fallback;
            }

            private:
            // Compared as a pair: a line that wins, or still can, beats one that does not.
            using Rank = std::pair<bool, double>;

            struct Line
            {
                State state;
                Move first;
                ScoredHand highest;
                int moves = 0;
                Rank rank{false, 0.0};
            };

            // In plays, for each card discarded. Small enough that a round never takes an extra
            // play to save cards, but a round without a deck left is lost.
            static constexpr double discardedCardCost = 0.05;
            // Plays that only differ in the junk thrown in with them.
            static constexpr std::size_t playsPerLine = 24;

            bool expired() const
            {
                return m_stop.stop_requested() || std::chrono::steady_clock::now() >= m_deadline;
            }

            double cost(const State& state) const
            {
                return (m_table.plays - state.plays) + discardedCardCost * state.thrownAway;
            }

            template <class Visit>
            static void forEachChoice(std::size_t cards, Visit&& visit)
            {
                const CardMask end = CardMask{1} << cards;
                for (CardMask mask = 1; mask < end; ++mask)
                {
                    if (std::popcount(mask) <= static_cast<int>(maxPlayedCards) && !visit(mask))
                        return;
                }
            }

            ScoredHand bestHand(const State& state) const
            {
                ScoredHand best;
                forEachChoice(state.hand.size(),
                              [&](CardMask mask)
                              {
                                  const ScoredHand hand = score(m_table, m_rules, state, mask);
                                  if (hand.score > best.score || best.type == HandType::none)
                                      best = hand;
                                  return true;
                              });
                return best;
            }

            void removeAndDraw(State& state, CardMask cards) const
            {
                std::size_t kept = 0;
                for (std::size_t i = 0; i < state.hand.size(); ++i)
                {
                    if (!(cards >> i & 1)) state.hand[kept++] = state.hand[i];
                }
                state.hand.resize(kept);
                while (state.deckLeft > 0 &&
                       state.hand.size() < static_cast<std::size_t>(m_table.handLimit))
                    state.hand.push_back(m_table.deck[--state.deckLeft]);
            }

            void finish(const Line& line, bool won)
            {
                // Out of plays is only survivable when they are unlimited, and then the deck is
                // what runs out.
                const int spent =
                    line.state.playedPile - m_table.playedPile + line.state.thrownAway;
                Rank rank{won, (line.state.score - m_table.score) / std::max(spent, 1)};
                if (won && m_goal == Goal::fewestPlays) rank.second = -cost(line.state);
                if (won && m_goal == Goal::highestHand) rank.second = line.highest.score;
                if (m_best && rank <= m_bestRank) return;
                m_bestRank = rank;
                m_best = line.first;
                m_best->wins = won;
                if (m_best->discard) m_best->hand = line.highest;
            }

            void keep(Line&& line, std::vector<Line>& next) const
            {
                const ScoredHand best = bestHand(line.state);
                const double missing = m_table.target - line.state.score;
                const double playsNeeded =
                    std::max(1.0, std::ceil(missing / std::max(best.score, 1.0)));
                line.rank.first = playsNeeded <= line.state.plays;
                line.rank.second = m_goal == Goal::fewestPlays
                                       ? -(cost(line.state) + missing / std::max(best.score, 1.0))
                                       : std::max(line.highest.score, best.score);
                if (line.first.discard && best.score > line.first.hand.score)
                    line.first.hand = best;
                next.push_back(std::move(line));
            }

            void expand(const Line& line, std::vector<Line>& next)
            {
                std::vector<std::pair<CardMask, ScoredHand>> plays;
                forEachChoice(line.state.hand.size(),
                              [&](CardMask mask)
                              {
                                  plays.emplace_back(mask,
                                                     score(m_table, m_rules, line.state, mask));
                                  return true;
                              });
                const std::size_t considered = std::min(plays.size(), playsPerLine);
                std::ranges::partial_sort(plays,
                                          plays.begin() + static_cast<std::ptrdiff_t>(considered),
                                          std::greater{},
                                          [](const auto& play) { return play.second.score; });
                plays.resize(considered);

                for (const auto& [mask, hand] : plays)
                {
                    if (expired()) return;
                    Line child = line;
                    if (line.moves == 0) child.first = {.cards = mask, .hand = hand};
                    ++child.moves;
                    --child.state.plays;
                    child.state.score += hand.score;
                    child.state.playedPile += std::popcount(mask);
                    if (hand.score > child.highest.score) child.highest = hand;
                    const bool won = child.state.score >= m_table.target;
                    if (!won) removeAndDraw(child.state, mask);
                    if (won || child.state.plays <= 0 || child.state.hand.empty())
                        finish(child, won);
                    else
                        keep(std::move(child), next);
                }

                if (line.state.discards <= 0 || line.state.deckLeft == 0) return;
                forEachChoice(line.state.hand.size(),
                              [&](CardMask mask)
                              {
                                  if (expired()) return false;
                                  Line child = line;
                                  if (line.moves == 0)
                                      child.first = {.discard = true, .cards = mask};
                                  ++child.moves;
                                  --child.state.discards;
                                  child.state.thrownAway += std::popcount(mask);
                                  removeAndDraw(child.state, mask);
                                  keep(std::move(child), next);
                                  return true;
                              });
            }

            void explore(std::size_t width)
            {
                std::vector<Line> lines{{.state = initialState(m_table)}};
                while (!lines.empty() && !expired())
                {
                    std::vector<Line> next;
                    for (const Line& line : lines)
                    {
                        // One more play is the least any line still needs.
                        if (m_goal == Goal::fewestPlays && m_best && m_best->wins &&
                            -(cost(line.state) + 1.0) <= m_bestRank.second)
                            continue;
                        expand(line, next);
                    }
                    const std::size_t kept = std::min(width, next.size());
                    std::ranges::partial_sort(next,
                                              next.begin() + static_cast<std::ptrdiff_t>(kept),
                                              std::greater{},
                                              &Line::rank);
                    next.resize(kept);
                    if (!m_best && !next.empty()) m_fallback = next.front().first;
                    lines = std::move(next);
                }
            }

            const Table& m_table;
            Rules m_rules;
            Goal m_goal;
            std::chrono::steady_clock::time_point m_deadline;
            std::stop_token m_stop;
            std::optional<Move> m_best;
            Rank m_bestRank{false, 0.0};
            std::optional<Move> m_fallback;
        };

    } // namespace

    ScoredHand scoreHand(const Table& table, CardMask cards)
    {
        return score(table, rulesOf(table.jokers), initialState(table), cards);
    }

    std::optional<Move> findMove(const Table& table, Goal goal, std::chrono::milliseconds budget,
                                 std::stop_token stop)
    {
        constexpr std::size_t maxHand = 20;
        if (table.hand.empty() || table.hand.size() > maxHand || table.plays <= 0)
            return std::nullopt;
        return Search(table, goal, budget, std::move(stop)).run();
    }

    std::string_view name(HandType type)
    {
        switch (type)
        {
        case HandType::straightFlush:
            return "Straight Flush";
        case HandType::fourOfAKind:
            return "Four of a Kind";
        case HandType::fullHouse:
            return "Full House";
        case HandType::flush:
            return "Flush";
        case HandType::straight:
            return "Straight";
        case HandType::threeOfAKind:
            return "Three of a Kind";
        case HandType::twoPair:
            return "Two Pair";
        case HandType::pair:
            return "Pair";
        case HandType::highCard:
            return "High Card";
        default:
            return "No Hand";
        }
    }

} // namespace cheat::features::gambit
