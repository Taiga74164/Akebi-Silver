#pragma once

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace core::ui::overlay
{
    using Anchor = std::array<float, 2>;

    struct Positions
    {
        Anchor active{0, 0};
        Anchor fps{1, 0};
        Anchor notifications{1, 1};
        bool operator==(const Positions&) const = default;
    };

    // Positions are fractions of the travel available to a panel of its current size.
    inline float fraction(float offset, float travel, float previous)
    {
        if (travel <= 0) return previous;
        const float snap = std::min(8.0f, travel * 0.2f);
        if (offset <= snap) return 0;
        if (offset >= travel - snap) return 1;
        if (std::abs(offset - travel * 0.5f) <= snap) return 0.5f;
        return offset / travel;
    }

    struct Layout
    {
        ImRect bounds;
        Positions positions;
        bool editing;
        static constexpr int capacity = 4; // Three draggable panels and a transient banner.
        std::array<ImRect, capacity> panels{};
        std::array<Anchor*, capacity> anchors{};
        int count = 0;

        ImVec2 place(Anchor& anchor, ImVec2 size)
        {
            IM_ASSERT(count < static_cast<int>(panels.size()));
            anchors[count] = &anchor;
            const ImVec2 travel = ImMax(ImVec2(), bounds.GetSize() - size);
            const ImVec2 offset{travel.x * ImSaturate(anchor[0]), travel.y * ImSaturate(anchor[1])};
            const ImVec2 requested =
                bounds.Min + ImMin(travel, ImTrunc(offset + ImVec2(0.5f, 0.5f)));
            ImVec2 result = requested;
            float best = FLT_MAX;
            // Try the nearest free edges without changing saved anchors on a smaller screen.
            constexpr float gap = 12.0f;
            std::array<float, 2 * capacity - 1> xs{requested.x}, ys{requested.y};
            for (int i = 0; i < count; ++i)
            {
                xs[2 * i + 1] = panels[i].Max.x + gap;
                xs[2 * i + 2] = panels[i].Min.x - gap - size.x;
                ys[2 * i + 1] = panels[i].Max.y + gap;
                ys[2 * i + 2] = panels[i].Min.y - gap - size.y;
            }
            for (int i = 0; i <= count * 2 && best > 0; ++i)
                for (int j = 0; j <= count * 2 && best > 0; ++j)
                {
                    const ImVec2 pos{xs[i], ys[j]};
                    ImRect rect(pos, pos + size);
                    if (!bounds.Contains(rect)) continue;
                    rect.Expand(gap - 0.5f);
                    bool free = true;
                    for (int k = 0; k < count; ++k)
                        if (rect.Overlaps(panels[k])) free = false;
                    const float distance = ImLengthSqr(pos - requested);
                    if (free && distance < best)
                    {
                        result = pos;
                        best = distance;
                    }
                }
            panels[count++] = ImRect(result, result + size);
            return result;
        }
    };
} // namespace core::ui::overlay
