#pragma once

namespace cheat
{

    namespace sections
    {
        inline constexpr const char* player = "player";
        inline constexpr const char* movement = "movement";
        inline constexpr const char* teleport = "teleport";
        inline constexpr const char* combat = "combat";
        inline constexpr const char* world = "world";
        inline constexpr const char* gambit = "gambit";
        inline constexpr const char* esp = "esp";
        inline constexpr const char* visual = "visual";
    } // namespace sections

    // Sidebar order follows registration order.
    void registerFeatures();

} // namespace cheat
