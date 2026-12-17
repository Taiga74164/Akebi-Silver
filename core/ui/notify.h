#pragma once

#include <string>
#include <imgui.h>

namespace core::ui::overlay
{
    struct Layout;
}

namespace core::ui::notify
{

    enum class Type
    {
        info,
        success,
        warning,
        error
    };

    // Thread-safe.
    void push(Type type, std::string text);

    ImVec2 draw(overlay::Layout& layout, ImVec2 available);

} // namespace core::ui::notify
