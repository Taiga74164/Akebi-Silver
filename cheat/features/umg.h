#pragma once

#include <cppsdk/SDK/UMG_classes.hpp>
#include <optional>
#include <string>
#include <string_view>

// UMG widgets, read through their reflected members. Game thread only.
namespace cheat::features::umg
{

    using ClickEvent = SDK::TMulticastInlineDelegate<void()>;

    // The top-level user widget above a widget, or null when the widget or a level above it
    // is hidden.
    SDK::UWidget* visibleRoot(SDK::UWidget* widget);
    // Visible at every level, under a viewport root or the active persistent UI.
    bool isShown(SDK::UWidget* widget);
    bool isClickable(SDK::UButton* button);
    // Members of a widget Blueprint by name, for Blueprints without a generated class. Null when
    // the class has no such member.
    SDK::UWidget* child(SDK::UUserWidget* widget, std::string_view member);
    const ClickEvent* clickEvent(SDK::UWidget* widget, std::string_view member);
    std::optional<std::wstring> readText(const SDK::FText& text);

    // Runs the handlers bound to a click event the way a click does, without Slate input.
    // Returns how many ran.
    int fire(const ClickEvent& event);
    // "Class.Function" of every bound handler.
    std::string describe(const ClickEvent& event);

    // Live instances of exactly this class in one GObjects pass. Compares class names because
    // StaticClass() of a widget Blueprint that is not loaded searches every object per call.
    template <class T>
    std::vector<sdk::WeakObject<T>> findWidgets()
    {
        std::vector<sdk::WeakObject<T>> widgets;
        const SDK::FName name = T::StaticName();
        const std::int32_t count = SDK::UObject::GObjects->Num();
        for (std::int32_t i = 0; i < count; ++i)
        {
            SDK::UObject* object = SDK::UObject::GObjects->GetByIndex(i);
            if (object && object->Class && object->Class->Name == name &&
                !object->IsDefaultObject())
                widgets.emplace_back(static_cast<T*>(object));
        }
        return widgets;
    }

} // namespace cheat::features::umg
