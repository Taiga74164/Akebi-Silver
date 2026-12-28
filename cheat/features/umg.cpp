#include "pch.h"

#include "cheat/features/umg.h"
#include "sdk/memory.h"

namespace cheat::features::umg
{
    namespace
    {

        constexpr int maxDepth = 64;

        std::vector<SDK::FScriptDelegate> handlersOf(const ClickEvent& event)
        {
            std::vector<SDK::FScriptDelegate> handlers;
            for (int i = 0; i < event.InvocationList.Num(); ++i)
                handlers.push_back(event.InvocationList[i]);
            return handlers;
        }

        const void* member(const SDK::UObject* object, std::string_view name,
                           std::string_view propertyClass)
        {
            for (const SDK::UStruct* type = object ? object->Class : nullptr; type;
                 type = type->SuperStruct)
            {
                for (const SDK::FField* field = type->ChildProperties; field; field = field->Next)
                {
                    if (field->Name.ToString() != name) continue;
                    if (field->ClassPrivate->Name.ToString() != propertyClass) return nullptr;
                    return reinterpret_cast<const std::uint8_t*>(object) +
                           static_cast<const SDK::FProperty*>(field)->Offset;
                }
            }
            return nullptr;
        }

    } // namespace

    SDK::UWidget* visibleRoot(SDK::UWidget* widget)
    {
        for (int depth = 0; widget && depth < maxDepth; ++depth)
        {
            if (!widget->IsVisible()) return nullptr;
            if (const SDK::UPanelSlot* slot = widget->Slot)
            {
                widget = slot->Parent;
                continue;
            }
            if (widget->IsA(SDK::UUserWidget::StaticClass())) return widget;
            // The root of a widget tree: the tree's outer is the user widget it belongs to.
            const SDK::UObject* tree = widget->Outer;
            widget = tree ? sdk::cast<SDK::UUserWidget>(tree->Outer) : nullptr;
        }
        return nullptr;
    }

    bool isShown(SDK::UWidget* widget)
    {
        const SDK::UWidget* root = visibleRoot(widget);
        if (!root) return false;
        if (root->IsInViewport()) return true;

        // The persistent game UI is mounted outside the viewport subsystem.
        auto* ui = sdk::getSystem<SDK::USPGameUIManager>();
        if (ui && root == ui->SPGameMainWidget) return true;

        static int logBudget = 8;
        if (logBudget > 0)
        {
            --logBudget;
            LOG_INFO("UMG: {} is visible under {}, which is not in the viewport",
                     widget->GetName(),
                     root->GetName());
        }
        return false;
    }

    bool isClickable(SDK::UButton* button)
    {
        return button && button->GetIsEnabled() && isShown(button);
    }

    SDK::UWidget* child(SDK::UUserWidget* widget, std::string_view name)
    {
        const void* value = member(widget, name, "ObjectProperty");
        return value ? sdk::cast<SDK::UWidget>(*static_cast<SDK::UObject* const*>(value)) : nullptr;
    }

    const ClickEvent* clickEvent(SDK::UWidget* widget, std::string_view name)
    {
        return static_cast<const ClickEvent*>(
            member(widget, name, "MulticastInlineDelegateProperty"));
    }

    std::optional<std::wstring> readText(const SDK::FText& text)
    {
        // A generated FText is a non-owning view. Copy its characters before the widget changes.
        const auto* data = text.TextData;
        if (!data) return std::nullopt;
        const auto value =
            sdk::memory::read<SDK::FString>(reinterpret_cast<std::uintptr_t>(&data->TextSource));
        if (!value || !value->CStr() || value->Num() < 2 || value->Num() > 1024)
            return std::nullopt;
        std::wstring result(value->Num() - 1, L'\0');
        if (!sdk::memory::copy(reinterpret_cast<std::uintptr_t>(value->CStr()),
                               result.data(),
                               result.size() * sizeof(wchar_t)))
            return std::nullopt;
        return result;
    }

    int fire(const ClickEvent& event)
    {
        int fired = 0;
        // Copied first: a handler may unbind itself or close the widget.
        for (const SDK::FScriptDelegate& handler : handlersOf(event))
        {
            const SDK::UObject* object = handler.Object.Get();
            SDK::UFunction* function =
                object ? object->Class->GetFunction(handler.FunctionName) : nullptr;
            if (!function) continue;
            object->ProcessEvent(function, nullptr);
            ++fired;
        }
        return fired;
    }

    std::string describe(const ClickEvent& event)
    {
        std::string text;
        for (const SDK::FScriptDelegate& handler : handlersOf(event))
        {
            const SDK::UObject* object = handler.Object.Get();
            if (!text.empty()) text += ", ";
            text += std::format("{}.{}",
                                object ? object->Class->GetName() : "gone",
                                handler.FunctionName.ToString());
        }
        return text.empty() ? "no handlers" : text;
    }

} // namespace cheat::features::umg
