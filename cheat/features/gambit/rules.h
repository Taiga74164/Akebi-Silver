#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <stop_token>
#include <string_view>
#include <vector>

// The scoring rules of Scarlet Gambit, ported from the game's lc_B_HandRecognizer,
// lc_B_ScoreCalculator and joker scripts, and a planner built on them. Works on plain copies, so
// any thread may use it.
namespace cheat::features::gambit
{

    inline constexpr std::size_t maxPlayedCards = 5;

    // EBalatroPorkerHand. A lower value outranks a higher one.
    enum class HandType : std::uint8_t
    {
        none = 0,
        straightFlush = 4,
        fourOfAKind = 5,
        fullHouse = 6,
        flush = 7,
        straight = 8,
        threeOfAKind = 9,
        twoPair = 10,
        pair = 11,
        highCard = 12,
        count = 13,
    };

    // EBalatroPorkerBuff
    enum class Buff : std::uint8_t
    {
        none = 0,
        mult = 1,
        bonus = 2,
        wild = 3,
        glass = 4,
        steel = 5,
        gold = 6,
        lucky = 7,
        stone = 8,
        count = 9,
    };

    // EBalatroJokerEdition, which cards share.
    enum class Edition : std::uint8_t
    {
        none = 0,
        base = 1,
        foil = 2,
        holographic = 3,
        polychrome = 4,
        negative = 5,
    };

    // EBalatroJokerType, without the types that only change money or limits.
    enum class JokerType : std::uint8_t
    {
        greed = 1,
        lust = 2,
        wrath = 3,
        gluttony = 4,
        joyous = 5,
        eccentric = 6,
        lunatic = 7,
        wild = 8,
        zany = 9,
        treacherous = 10,
        cunning = 11,
        clever = 12,
        insidious = 13,
        shrewd = 14,
        splash = 15,
        constellation = 16,
        fourFinger = 18,
        tribe = 19,
        blurred = 20,
        castle = 22,
        theBanner = 24,
        fibonacci = 26,
        failedStandUp = 27,
        theRunner = 28,
        shortcut = 29,
        order = 30,
        vision = 31,
        horrorFace = 32,
        photograph = 33,
        comedyAndTragedy = 34,
        triboulet = 35,
        mysticSummit = 36,
        stone = 37,
        hologram = 38,
        abstract = 40,
        acrobat = 42,
        steel = 44,
        evenSteven = 45,
        oddTodd = 46,
        vampire = 47,
        useItem = 50,
        king = 51,
        discardGrow = 52,
        faceMult = 54,
        discardMult = 55,
        allLevelChips = 60,
        allLevelMult = 61,
        handLevelUp = 62,
        handGrow = 65,
        oneTurnKill = 66,
        poorChips = 67,
        poorMult = 68,
        refreshMult = 70,
        refreshFactor = 71,
        handLevelChips = 72,
        uniqueRanks = 73,
        suitStraight = 74,
        fullHand = 75,
        twoCards = 76,
        spareCards = 77,
        cardDestruction = 78,
        faceDestruction = 79,
        thinDeck = 80,
        luckyTrigger = 81,
        markVariety = 82,
        sparePair = 84,
        plainCards = 85,
    };

    struct Card
    {
        // 1 is the ace, 11 to 13 the faces, 0 a card without a rank.
        std::uint8_t number = 0;
        // EBalatroPorkerSuit: spades, hearts, diamonds, clubs from 1.
        std::uint8_t suit = 0;
        Buff buff = Buff::none;
        Edition edition = Edition::none;

        bool operator==(const Card&) const = default;
    };

    struct Joker
    {
        JokerType type{};
        Edition edition = Edition::none;
        std::vector<double> params;
        double chips = 0.0;
        double mult = 0.0;
        double factor = 1.0;
        // Whatever the type counts: planets used, cards destroyed, shop refreshes.
        double counter = 0.0;

        bool operator==(const Joker&) const = default;
    };

    struct HandValue
    {
        double chips = 0.0;
        double mult = 0.0;
        double chipsPerLevel = 0.0;
        double multPerLevel = 0.0;
        int level = 1;

        bool operator==(const HandValue&) const = default;
    };

    struct Table
    {
        // In the order the cards are played.
        std::vector<Card> hand;
        // The next card drawn is the last one.
        std::vector<Card> deck;
        std::vector<Joker> jokers;
        std::array<HandValue, static_cast<std::size_t>(HandType::count)> values{};
        // Over the hand, the deck and both piles.
        std::array<int, static_cast<std::size_t>(Buff::count)> buffCounts{};
        int cardCount = 0;
        int playedPile = 0;
        int plays = 0;
        int discards = 0;
        int handLimit = 0;
        int shopRefreshes = 0;
        double score = 0.0;
        double target = 0.0;

        bool operator==(const Table&) const = default;
    };

    // Bit i is Table::hand[i].
    using CardMask = std::uint32_t;

    struct ScoredHand
    {
        HandType type = HandType::none;
        double score = 0.0;
    };

    // What playing these cards now is worth. Chance effects count as not happening, so the game
    // can score higher.
    ScoredHand scoreHand(const Table& table, CardMask cards);

    enum class Goal : std::uint8_t
    {
        fewestPlays,
        highestHand,
    };

    struct Move
    {
        bool discard = false;
        CardMask cards = 0;
        // For a discard, the best hand it leads to.
        ScoredHand hand;
        // The line this move starts reaches the target.
        bool wins = false;
    };

    // The draw order is known, so the search plays the round out instead of guessing. Returns the
    // best move found when the budget runs out, and nothing without cards or plays, or when
    // stopped.
    std::optional<Move> findMove(const Table& table, Goal goal, std::chrono::milliseconds budget,
                                 std::stop_token stop);

    std::string_view name(HandType type);

} // namespace cheat::features::gambit
