#pragma once

#include "cheat/features/movement/teleport.h"

#include <mutex>

namespace cheat::features
{
    class WaypointTeleport final : public core::Feature
    {
        public:
        explicit WaypointTeleport(Teleport& teleport);
        void drawMenu() override;

        private:
        struct Point
        {
            std::int64_t map;
            int id;
            SDK::FVector location;
            double meters;
        };
        std::vector<Point> scan() const;
        void request(std::optional<Point> selected);

        Teleport& m_teleport;
        core::HotkeyField m_nearest{configPath("nearest"), {}, [this] { request({}); }};
        std::mutex m_mutex;
        std::vector<Point> m_points;
    };
} // namespace cheat::features
