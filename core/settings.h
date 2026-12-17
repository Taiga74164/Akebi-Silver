#pragma once

#include "core/config/hotkey.h"

namespace core::ui::overlay
{
    struct Positions;
}

namespace core::settings
{

    inline constexpr const char* sectionId = "settings";

    void registerFeatures();

    Hotkey menuKey();
    bool blockInput();
    bool menuLocked();
    ui::overlay::Positions overlayPositions();
    void setOverlayPositions(const ui::overlay::Positions& positions);
    bool showStatusOverlay();
    bool showFpsOverlay();
    bool showNotifications();
    float overlayTextSize();
    float overlayMargin();
    float notificationTextSize();
    float notificationDuration();

} // namespace core::settings
