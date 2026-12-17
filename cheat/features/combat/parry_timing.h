#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <vector>

namespace cheat::features
{
    // Turns parry cues into the moment to block. A hit lands about 0.585 s after its cue; a
    // block takes up to 35 ms to start and lasts about 0.56 s. Times are game seconds, so a
    // slow-motion cue does not expire in real time.
    struct ParryTiming
    {
        static constexpr double delay = 0.29;
        // The hit is due this long after the delay. A block that starts later is wasted.
        static constexpr double blockWindow = 0.3;
        // A ranged attack launches its projectile within this time of the cue.
        static constexpr double attackWindow = 1.2;
        static constexpr std::chrono::milliseconds retry{60};

        std::vector<std::uint32_t> cued;
        double started = 0.0;
        bool pending = false;
        bool watching = false;

        // True once per cue, when the block should start. A continuous cue gets one response;
        // another attacker's cue gets its own.
        bool update(double now, const std::vector<std::uint32_t>& sources)
        {
            if (now < started) *this = {};
            if (now - started > attackWindow) pending = watching = false;
            const bool cue = std::ranges::any_of(
                sources,
                [this](std::uint32_t id) { return std::ranges::find(cued, id) == cued.end(); });
            cued = sources;
            if (cue)
            {
                // A second attacker must not postpone the response owed to the first.
                if (!pending) started = now;
                pending = watching = true;
            }
            if (!pending) return false;
            // A cue that ends early is answered at once.
            if (!sources.empty() && now < started + delay) return false;
            pending = false;
            return true;
        }
    };

    // A ranged attack's flight time depends on distance, so its block is timed from the
    // projectile's own approach. Distances are centimetres, times game seconds.
    struct ProjectileTiming
    {
        static constexpr double lead = 0.25;
        static constexpr double minSpeed = 500.0;
        static constexpr double minTravel = 50.0;
        static constexpr double reach = 250.0;
        static constexpr double arrived = 100.0;
        // A pooled projectile jumps to its muzzle when it is reused.
        static constexpr double teleport = 500.0;
        static constexpr double idle = 0.15;

        struct Point
        {
            double x = 0.0;
            double y = 0.0;
            double z = 0.0;
        };

        // Whether something that flew from launch to at in the given time hits the target
        // within the lead.
        static bool arrives(Point launch, Point at, double seconds, Point target)
        {
            const Point path{at.x - launch.x, at.y - launch.y, at.z - launch.z};
            const double travelled = std::hypot(path.x, path.y, path.z);
            if (seconds <= 0.0 || travelled < minTravel) return false;
            const double speed = travelled / seconds;
            const Point rest{target.x - at.x, target.y - at.y, target.z - at.z};
            const double ahead = (rest.x * path.x + rest.y * path.y + rest.z * path.z) / travelled;
            const double beside = std::sqrt(
                std::max(0.0, rest.x * rest.x + rest.y * rest.y + rest.z * rest.z - ahead * ahead));
            return speed >= minSpeed && ahead > arrived && beside <= reach && ahead / speed <= lead;
        }
    };
} // namespace cheat::features
