#pragma once

#include <imgui.h>

namespace core::ui::overlay
{
    void draw();
    bool editing();
    void edit();
    void panel(ImDrawList& draw, ImVec2 min, ImVec2 max, float alpha = 1.0f);
    void banner(const char* text, float relativeY, float size);
} // namespace core::ui::overlay
