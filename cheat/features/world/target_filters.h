#pragma once

#include <cstdint>
#include <string_view>

namespace cheat::features
{
    // The second spelling is intentional. Both blueprints exist in the game tables.
    constexpr bool isWaypoint(int type, std::string_view actorClass)
    {
        return type == 241406001 || type == 241406002 ||
               actorClass == "BP_InteractableActorTeleportationPoint_C" ||
               actorClass == "BP_InteractableActorTeleportatationPointBase_C";
    }

    inline bool sameWaypoint(std::int64_t map, int id, std::int64_t previousMap, int previousId,
                             double driftCm)
    {
        return map > 0 && map == previousMap && id == previousId && driftCm < 100.0;
    }

} // namespace cheat::features
