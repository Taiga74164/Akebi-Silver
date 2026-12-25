#include "pch.h"

#include "cheat/features/visual/welcome_popup.h"

#include "cheat/features/register.h"
#include "cheat/features/umg.h"
#include "core/input.h"
#include "core/ui/menu.h"
#include "sdk/hooks.h"
#include "sdk/memory.h"

#include <cppsdk/SDK/UMG_Common_Btn_CloseGroup_classes.hpp>
#include <cppsdk/SDK/UMG_Common_Btn_Primary_Dark_classes.hpp>
#include <cppsdk/SDK/UMG_Common_Btn_Primary_Light_classes.hpp>
#include <cppsdk/SDK/UMG_Common_Frame_Popup_classes.hpp>
#include <cppsdk/SDK/UMG_Common_LoadingUI_classes.hpp>
#include <cppsdk/SDK/UMG_Popup_Bottom_Button_classes.hpp>
#include <cppsdk/SDK/UMG_Popup_Top_Decision_classes.hpp>
#include <cppsdk/SDK/UMG_WaitingLoading_classes.hpp>
#include <cppsdk/SDK/WBP_MainUI_BlackBoard_classes.hpp>
#include <cppsdk/SDK/WBP_MainUI_WhiteBoard_classes.hpp>
#include <cppsdk/SDK/WBP_SPGameMainUI_classes.hpp>

#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>

namespace cheat::features
{
    namespace
    {
        constexpr const wchar_t* cursorInstigator = L"AkebiSilverWelcomePopup";
        constexpr const wchar_t* popupTitle = L"Notice";
        constexpr const wchar_t* popupWarning = L"WARNING: Your account has been BANNED!";
        constexpr const wchar_t* popupBodySuffix =
            L"  ...just kidding :)\n\nWelcome to Silver Palace!";
        constexpr const wchar_t* popupConfirm = L"Continue";
        constexpr std::int32_t popupZOrder = 9999;

        constexpr std::size_t maxTitleLength = 128;
        constexpr std::size_t maxMessageLength = 2048;
        constexpr std::size_t maxConfirmLength = 64;

        constexpr auto scanInterval = std::chrono::milliseconds(500);
        constexpr auto showDelay = std::chrono::milliseconds(1500);
        constexpr auto retryBackoff = std::chrono::seconds(2);
        constexpr auto logoutGrace = std::chrono::milliseconds(1500);
        constexpr unsigned maxLabelRefreshes = 16;
        constexpr unsigned maxSpawnAttempts = 5;

        bool isNativeFunction(const SDK::UFunction* fn, std::size_t expectedSize)
        {
            const auto native = static_cast<unsigned>(SDK::EFunctionFlags::Native);
            return fn && fn->ExecFunction && (static_cast<unsigned>(fn->FunctionFlags) & native) &&
                   static_cast<std::size_t>(fn->Size) == expectedSize;
        }

        bool isNativeFunctionAtLeast(const SDK::UFunction* fn, std::size_t minSize)
        {
            const auto native = static_cast<unsigned>(SDK::EFunctionFlags::Native);
            return fn && fn->ExecFunction && (static_cast<unsigned>(fn->FunctionFlags) & native) &&
                   static_cast<std::size_t>(fn->Size) >= minSize;
        }

        bool makeText(const std::wstring& value, SDK::FText& out)
        {
            auto* convert = sdk::hooks::findFunction<SDK::UKismetTextLibrary>("KismetTextLibrary",
                                                                              "Conv_StringToText");
            if (!isNativeFunction(convert, sizeof(SDK::FString) + sizeof(SDK::FText)) ||
                !SDK::UKismetTextLibrary::GetDefaultObj())
                return false;
            out = SDK::UKismetTextLibrary::Conv_StringToText(SDK::FString(value.c_str()));
            return value.empty() || out.TextData != nullptr;
        }

        bool setPlainText(SDK::USPTextBlock* label, const std::wstring& value)
        {
            auto* setter =
                sdk::hooks::findFunction<SDK::USPTextBlock>("SPTextBlock", "SetTextFromCode");
            if (!label || !isNativeFunction(setter, sizeof(SDK::FText))) return false;
            SDK::FText text{};
            if (!makeText(value, text)) return false;
            label->SetTextFromCode(text);
            return true;
        }

        bool setRichText(SDK::USPRichTextBlock* label, const std::wstring& value)
        {
            auto* setter = sdk::hooks::findFunction<SDK::USPRichTextBlock>("SPRichTextBlock",
                                                                           "SetTextFromCode");
            if (!label || !isNativeFunction(setter, sizeof(SDK::FText))) return false;
            SDK::FText text{};
            if (!makeText(value, text)) return false;
            label->SetTextFromCode(text);
            return true;
        }

        bool setButtonLabel(SDK::UUMG_Common_Btn_Primary_Light_C* button, const std::wstring& value)
        {
            if (!button || !button->Text_Info) return false;
            auto* nativeSetter = sdk::hooks::findFunction<SDK::USPCommonUserWidget>(
                "SPCommonUserWidget", "NativeSetText");
            if (isNativeFunction(nativeSetter, sizeof(SDK::FText)))
            {
                SDK::FText text{};
                if (makeText(value, text)) button->NativeSetText(text);
            }
            // Write directly through SetTextFromCode so TextSource is FromCode immediately and
            // does not flash the template's localized caption on the first frame.
            return setRichText(button->Text_Info, value);
        }

        // Unlike umg::readText(), accepts empty strings and messages up to maxMessageLength.
        std::optional<std::wstring> readTextValue(const SDK::FText& text, std::size_t maxLength)
        {
            const auto* data = text.TextData;
            if (!data) return std::wstring{};
            const auto value = sdk::memory::read<SDK::FString>(
                reinterpret_cast<std::uintptr_t>(&data->TextSource));
            if (!value) return std::nullopt;
            if (value->Num() == 0) return std::wstring{};
            if (value->Num() < 0 || static_cast<std::size_t>(value->Num()) > maxLength + 1 ||
                !value->CStr())
                return std::nullopt;
            if (value->Num() == 1)
            {
                const auto ch =
                    sdk::memory::read<wchar_t>(reinterpret_cast<std::uintptr_t>(value->CStr()));
                return (ch && *ch == L'\0') ? std::optional<std::wstring>(std::wstring{})
                                            : std::nullopt;
            }
            std::wstring result(static_cast<std::size_t>(value->Num() - 1), L'\0');
            if (!sdk::memory::copy(reinterpret_cast<std::uintptr_t>(value->CStr()),
                                   result.data(),
                                   result.size() * sizeof(wchar_t)))
                return std::nullopt;
            return result;
        }

        bool verifiedText(const SDK::FText& actualText, const std::wstring& wanted,
                          std::size_t maxLength)
        {
            const auto actual = readTextValue(actualText, maxLength);
            return actual && *actual == wanted;
        }

        bool canCreateWidget()
        {
            auto* create = sdk::hooks::findFunction<SDK::UWidgetBlueprintLibrary>(
                "WidgetBlueprintLibrary", "Create");
            constexpr std::size_t expectedSize =
                sizeof(SDK::UObject*) + sizeof(SDK::TSubclassOf<SDK::UUserWidget>) +
                sizeof(SDK::APlayerController*) + sizeof(SDK::UUserWidget*);
            return isNativeFunction(create, expectedSize) &&
                   SDK::UWidgetBlueprintLibrary::GetDefaultObj() != nullptr;
        }

        bool hasDataTableRow(const SDK::UDataTable* table, const wchar_t* rowName)
        {
            if (!table || !rowName || !*rowName) return false;
            auto* exists = sdk::hooks::findFunction<SDK::UDataTableFunctionLibrary>(
                "DataTableFunctionLibrary", "DoesDataTableRowExist");
            auto* toName = sdk::hooks::findFunction<SDK::UKismetStringLibrary>(
                "KismetStringLibrary", "Conv_StringToName");
            constexpr std::size_t minExistsSize =
                sizeof(const SDK::UDataTable*) + sizeof(SDK::FName) + sizeof(bool);
            if (!isNativeFunctionAtLeast(exists, minExistsSize) ||
                !isNativeFunction(toName, sizeof(SDK::FString) + sizeof(SDK::FName)) ||
                !SDK::UDataTableFunctionLibrary::GetDefaultObj() ||
                !SDK::UKismetStringLibrary::GetDefaultObj())
                return false;
            const SDK::FName name =
                SDK::UKismetStringLibrary::Conv_StringToName(SDK::FString(rowName));
            return !name.IsNone() &&
                   SDK::UDataTableFunctionLibrary::DoesDataTableRowExist(table, name);
        }

        std::wstring pickRichStyle(const SDK::UDataTable* styleSet,
                                   std::initializer_list<const wchar_t*> candidates)
        {
            if (!styleSet) return {};
            for (const wchar_t* name : candidates)
            {
                if (hasDataTableRow(styleSet, name)) return name;
            }
            return {};
        }

        std::wstring wrapStyle(const std::wstring& tag, std::wstring_view text)
        {
            if (tag.empty()) return std::wstring(text);
            std::wstring out;
            out.reserve(tag.size() + text.size() + 5);
            out += L'<';
            out += tag;
            out += L'>';
            out += text;
            out += L"</>";
            return out;
        }

        std::wstring buildMessage(const SDK::USPRichTextBlock& content)
        {
            const std::wstring dangerStyle =
                pickRichStyle(content.TextStyleSet,
                              {L"S_Red24", L"S_Red24_O", L"S_Red20", L"H_Red24_A", L"H_Red_30_A"});
            std::wstring out = wrapStyle(dangerStyle, popupWarning);
            out += popupBodySuffix;
            return out;
        }

        bool isBlackBoardBlocking(const SDK::UWBP_SPGameMainUI_C& mainUi)
        {
            if (mainUi.WBP_MainUI_BlackBoard &&
                mainUi.WBP_MainUI_BlackBoard->Image_SimpleBlackBoard &&
                umg::isShown(mainUi.WBP_MainUI_BlackBoard->Image_SimpleBlackBoard) &&
                mainUi.WBP_MainUI_BlackBoard->Image_SimpleBlackBoard->RenderOpacity > 0.05f)
                return true;
            if (mainUi.WBP_MainUI_WhiteBoard &&
                mainUi.WBP_MainUI_WhiteBoard->Image_SimpleWhiteBoard &&
                umg::isShown(mainUi.WBP_MainUI_WhiteBoard->Image_SimpleWhiteBoard) &&
                mainUi.WBP_MainUI_WhiteBoard->Image_SimpleWhiteBoard->RenderOpacity > 0.05f)
                return true;
            return mainUi.UMG_WaitingLoading && umg::isShown(mainUi.UMG_WaitingLoading);
        }

        void applyPresentation(SDK::UUMG_Popup_Decision_C& popup)
        {
            auto* top = popup.UMG_Popup_Top_Decision;
            auto* bottom = popup.UMG_Popup_Bottom_Button;
            auto* frame = popup.UMG_Common_Frame_Popup;
            auto* content = popup.TextBlock_Content;
            auto* title = top ? top->TextBlock_Title : nullptr;
            auto* primary = bottom ? bottom->Btn_1 : nullptr;
            auto* secondary = bottom ? bottom->Btn_2 : nullptr;
            auto* tertiary = bottom ? bottom->Btn_3 : nullptr;
            auto* clickArea = primary ? primary->Btn_ClickArea : nullptr;

            // Visible on the root modal absorbs stray clicks behind the dialog while still passing
            // pointer events to Btn_1.
            popup.SetVisibility(SDK::ESlateVisibility::Visible);
            frame->SetVisibility(SDK::ESlateVisibility::SelfHitTestInvisible);
            top->SetVisibility(SDK::ESlateVisibility::SelfHitTestInvisible);
            if (top->Title_Root)
                top->Title_Root->SetVisibility(SDK::ESlateVisibility::SelfHitTestInvisible);
            title->SetVisibility(SDK::ESlateVisibility::SelfHitTestInvisible);
            content->SetVisibility(SDK::ESlateVisibility::SelfHitTestInvisible);
            bottom->SetVisibility(SDK::ESlateVisibility::SelfHitTestInvisible);
            primary->SetVisibility(SDK::ESlateVisibility::SelfHitTestInvisible);
            secondary->SetVisibility(SDK::ESlateVisibility::Collapsed);
            tertiary->SetVisibility(SDK::ESlateVisibility::Collapsed);
            if (top->UMG_Common_Btn_CloseGroup)
                top->UMG_Common_Btn_CloseGroup->SetVisibility(SDK::ESlateVisibility::Collapsed);
            if (frame->Btn_Close) frame->Btn_Close->SetVisibility(SDK::ESlateVisibility::Collapsed);

            primary->NativeSetDisable(false);
            primary->NativeSetDisableNotHit(false);
            primary->SetIsEnabled(true);
            clickArea->SetVisibility(SDK::ESlateVisibility::Visible);
            clickArea->SetIsEnabled(true);
            clickArea->SetEnableInteraction(true);
            clickArea->ResetPressedState();

            popup.SetRenderOpacity(1.0f);
            frame->SetRenderOpacity(1.0f);
            top->SetRenderOpacity(1.0f);
            bottom->SetRenderOpacity(1.0f);
            content->SetRenderOpacity(1.0f);
            title->SetRenderOpacity(1.0f);
            primary->SetRenderOpacity(1.0f);
        }

    } // namespace

    WelcomePopup::WelcomePopup()
        : Feature({
              .id = "welcome_popup",
              .name = "Welcome Popup",
              // Empty section hides the panel from every menu tab; toggleable = false keeps it
              // always active and out of the Active overlay.
              .section = "",
              .configSection = sections::visual,
              .description =
                  "Shows a built-in native welcome popup once after entering the world from login.",
              .toggleable = false,
          })
    {
    }

    void WelcomePopup::onEnable()
    {
        const bool inGameplay = gameplayActive();
        if (!inGameplay) m_shownInCurrentLogin = false;
        m_phase = (inGameplay && m_shownInCurrentLogin) ? Phase::dismissed : Phase::waitingForWorld;
        m_busyLogged = false;
        m_failureLogged = false;
        m_confirmArmed = false;
        m_spawnAttempts = 0;
        m_nextScan = {};
        m_readyAt = {};
        m_retryAt = {};
        m_outOfWorldSince = {};
        m_popup = {};
    }

    void WelcomePopup::onDisable()
    {
        destroyPopup();
        releaseInput();
        m_confirmArmed = false;
        m_phase = Phase::waitingForWorld;
    }

    bool WelcomePopup::gameplayActive()
    {
        const auto* roles = sdk::getSystem<SDK::USPRoleManagerSystem>();
        return roles && roles->Ca_GetCurrentCharacter() != nullptr;
    }

    bool WelcomePopup::isTransitioning(Clock::time_point now)
    {
        if (const auto* transmit = sdk::getSystem<SDK::USPTransmitSystem>();
            transmit && transmit->bTransmitting)
            return true;

        auto* ui = sdk::getSystem<SDK::USPGameUIManager>();
        if (auto* mainUi = sdk::cast<SDK::UWBP_SPGameMainUI_C>(ui ? ui->GetMainWidget() : nullptr);
            mainUi && isBlackBoardBlocking(*mainUi))
            return true;

        auto* loading = m_loadingUi.get();
        if (!loading && now >= m_nextScan)
        {
            for (const auto& weak : umg::findWidgets<SDK::UUMG_Common_LoadingUI_C>())
            {
                if (auto* candidate = weak.get())
                {
                    m_loadingUi = candidate;
                    loading = candidate;
                    break;
                }
            }
        }
        return loading && umg::isShown(loading);
    }

    bool WelcomePopup::gamePopupBusy(Clock::time_point now)
    {
        auto* existing = m_gamePopup.get();
        if (!existing && now >= m_nextScan)
        {
            auto* ui = sdk::getSystem<SDK::USPGameUIManager>();
            const SDK::USPGamePersistUI* main = ui ? ui->GetMainWidget() : nullptr;
            if (main && main->WidgetTree)
            {
                for (const auto& weak : umg::findWidgets<SDK::UUMG_Popup_Decision_C>())
                {
                    auto* candidate = weak.get();
                    if (!candidate || candidate == m_popup.get()) continue;
                    if (candidate->Outer == main->WidgetTree)
                    {
                        m_gamePopup = candidate;
                        existing = candidate;
                        break;
                    }
                }
            }
        }
        return existing && existing != m_popup.get() && umg::isShown(existing);
    }

    SDK::UClass* WelcomePopup::resolvePopupClass(Clock::time_point now)
    {
        if (auto* cls = m_popupClass.get()) return cls;
        if (auto* existing = m_gamePopup.get(); existing && existing->Class)
        {
            m_popupClass = existing->Class;
            return existing->Class;
        }
        if (now < m_nextScan) return nullptr;
        SDK::UClass* cls = SDK::UUMG_Popup_Decision_C::StaticClass();
        if (cls) m_popupClass = cls;
        return cls;
    }

    bool WelcomePopup::spawnPopup(SDK::UClass& popupClass, SDK::APlayerController& controller,
                                  SDK::UWorld& world)
    {
        if (!canCreateWidget()) return false;

        SDK::UUserWidget* created =
            SDK::UWidgetBlueprintLibrary::Create(&world, &popupClass, &controller);
        auto* popup = sdk::cast<SDK::UUMG_Popup_Decision_C>(created);
        if (!popup) return false;

        auto* top = popup->UMG_Popup_Top_Decision;
        auto* bottom = popup->UMG_Popup_Bottom_Button;
        auto* frame = popup->UMG_Common_Frame_Popup;
        auto* content = popup->TextBlock_Content;
        auto* title = top ? top->TextBlock_Title : nullptr;
        auto* primary = bottom ? bottom->Btn_1 : nullptr;
        auto* secondary = bottom ? bottom->Btn_2 : nullptr;
        auto* tertiary = bottom ? bottom->Btn_3 : nullptr;
        auto* confirm = primary ? primary->Text_Info : nullptr;
        auto* clickArea = primary ? primary->Btn_ClickArea : nullptr;
        if (!top || !bottom || !frame || !content || !title || !primary || !confirm || !secondary ||
            !tertiary || !clickArea)
        {
            popup->RemoveFromParent();
            return false;
        }

        // Configure template switches before mounting so PreConstruct builds a single-button modal.
        bottom->ShowBtn2 = false;
        bottom->ShowBtn3 = false;
        top->Title = true;
        top->Btn = false;
        frame->ShowBottom = true;
        frame->BlankClick = false;

        const char* mountTarget = "Viewport";
        auto* ui = sdk::getSystem<SDK::USPGameUIManager>();
        auto* mainUi = sdk::cast<SDK::UWBP_SPGameMainUI_C>(ui ? ui->GetMainWidget() : nullptr);
        bool mountedInLayer = false;
        if (mainUi && mainUi->CanvasPanel_LayerTop)
        {
            if (auto* slot = mainUi->CanvasPanel_LayerTop->AddChildToCanvas(popup))
            {
                slot->SetAnchors({{0.0, 0.0}, {1.0, 1.0}});
                slot->SetOffsets({0.0f, 0.0f, 0.0f, 0.0f});
                slot->SetAutoSize(false);
                slot->SetZOrder(popupZOrder);
                mountedInLayer = true;
                mountTarget = "LayerTop";
            }
        }
        if (!mountedInLayer) popup->AddToViewport(popupZOrder);

        const std::wstring titleText(popupTitle);
        const std::wstring messageText = buildMessage(*content);
        const std::wstring confirmText(popupConfirm);
        const bool textsOk = setPlainText(title, titleText) && setRichText(content, messageText) &&
                             setButtonLabel(primary, confirmText) &&
                             verifiedText(title->Text, titleText, maxTitleLength) &&
                             verifiedText(content->Text, messageText, maxMessageLength) &&
                             verifiedText(confirm->Text, confirmText, maxConfirmLength);
        if (!textsOk)
        {
            popup->RemoveFromParent();
            return false;
        }

        applyPresentation(*popup);

        // If LayerTop itself is hidden, fall back to mounting directly in the game viewport.
        if (mountedInLayer && (!umg::isShown(popup) || !umg::isClickable(clickArea)))
        {
            popup->RemoveFromParent();
            popup->AddToViewport(popupZOrder);
            mountTarget = "Viewport";
            applyPresentation(*popup);
        }

        if (!umg::isShown(popup) || !umg::isClickable(clickArea))
        {
            popup->RemoveFromParent();
            return false;
        }

        m_popup = popup;
        m_labelRefreshes = 0;
        m_confirmArmed = false;
        m_enterWasDown = core::input::isKeyDown(VK_RETURN);
        m_escapeWasDown = core::input::isKeyDown(VK_ESCAPE);
        acquireInput(controller, *popup);
        LOG_INFO("Welcome Popup: shown via standalone UMG_Popup_Decision_C ({})", mountTarget);
        return true;
    }

    void WelcomePopup::destroyPopup()
    {
        if (auto* popup = m_popup.get())
        {
            popup->SetVisibility(SDK::ESlateVisibility::Collapsed);
            popup->RemoveFromParent();
        }
        m_popup = {};
        m_confirmArmed = false;
    }

    void WelcomePopup::acquireInput(SDK::APlayerController& controller,
                                    SDK::UUMG_Popup_Decision_C& popup)
    {
        if (m_inputOwned) return;
        controller.SetIgnoreMoveInput(true);
        controller.SetIgnoreLookInput(true);
        SDK::UWidgetBlueprintLibrary::SetInputMode_UIOnlyEx(
            &controller, &popup, SDK::EMouseLockMode::DoNotLock, true);

        if (auto* inputHub = sdk::getSystem<SDK::USPInputHubSystem>())
        {
            inputHub->ShowMouseCursorWithInstigator(true, SDK::FString(cursorInstigator));
            m_usedInputHubCursor = true;
        }
        else
        {
            m_previousShowCursor = controller.bShowMouseCursor;
            controller.bShowMouseCursor = true;
            m_usedInputHubCursor = false;
        }

        m_controller = &controller;
        m_inputOwned = true;
    }

    void WelcomePopup::releaseInput()
    {
        if (!m_inputOwned) return;
        m_inputOwned = false;

        // SPInputHubSystem lives on UGameInstance across world transitions, so always release our
        // instigator even if the world changed while the popup was open.
        if (m_usedInputHubCursor)
        {
            if (auto* inputHub = sdk::getSystem<SDK::USPInputHubSystem>())
                inputHub->ShowMouseCursorWithInstigator(false, SDK::FString(cursorInstigator));
        }

        if (auto* controller = m_controller.get())
        {
            controller->SetIgnoreMoveInput(false);
            controller->SetIgnoreLookInput(false);
            if (!m_usedInputHubCursor) controller->bShowMouseCursor = m_previousShowCursor;
            if (!controller->bShowMouseCursor)
                SDK::UWidgetBlueprintLibrary::SetInputMode_GameOnly(controller, true);
            else
                SDK::UWidgetBlueprintLibrary::SetInputMode_GameAndUIEx(
                    controller, nullptr, SDK::EMouseLockMode::DoNotLock, false, false);
        }

        m_usedInputHubCursor = false;
        m_controller = {};
    }

    void WelcomePopup::onTick(float)
    {
        const auto now = Clock::now();
        const bool inGameplay = gameplayActive();
        if (!inGameplay)
        {
            destroyPopup();
            releaseInput();
            m_readyAt = {};
            const bool transitioning = isTransitioning(now);
            if (now >= m_nextScan) m_nextScan = now + scanInterval;

            // Only reset the once-per-login latch once we are genuinely out of world (not mid-map
            // transmit or loading screen).
            if (transitioning)
            {
                m_outOfWorldSince = {};
            }
            else if (m_outOfWorldSince == Clock::time_point{})
            {
                m_outOfWorldSince = now;
            }
            else if (now - m_outOfWorldSince >= logoutGrace)
            {
                m_shownInCurrentLogin = false;
                m_spawnAttempts = 0;
                if (m_phase != Phase::waitingForWorld)
                {
                    m_phase = Phase::waitingForWorld;
                    m_busyLogged = false;
                    m_failureLogged = false;
                }
            }
            return;
        }

        m_outOfWorldSince = {};

        if (m_phase == Phase::waitingForWorld)
            m_phase = m_shownInCurrentLogin ? Phase::dismissed : Phase::readyToShow;

        if (m_phase == Phase::readyToShow)
        {
            if (now < m_retryAt) return;

            auto* controller = sdk::getLocalPlayerController();
            auto* world = sdk::getWorld();
            if (!controller || !world || isTransitioning(now))
            {
                m_readyAt = {};
                if (now >= m_nextScan) m_nextScan = now + scanInterval;
                return;
            }

            if (gamePopupBusy(now))
            {
                m_readyAt = {};
                if (!std::exchange(m_busyLogged, true))
                    LOG_INFO("Welcome Popup: waiting for the game's open popup to close");
                if (now >= m_nextScan) m_nextScan = now + scanInterval;
                return;
            }

            SDK::UClass* popupClass = resolvePopupClass(now);
            if (now >= m_nextScan) m_nextScan = now + scanInterval;
            if (!popupClass)
            {
                m_readyAt = {};
                return;
            }

            if (m_readyAt == Clock::time_point{})
            {
                m_readyAt = now;
                return;
            }
            if (now - m_readyAt < showDelay) return;

            ++m_spawnAttempts;
            if (!spawnPopup(*popupClass, *controller, *world))
            {
                m_retryAt = now + retryBackoff;
                if (!std::exchange(m_failureLogged, true))
                    LOG_WARNING("Welcome Popup: could not create standalone UMG_Popup_Decision_C");
                if (m_spawnAttempts >= maxSpawnAttempts)
                {
                    LOG_WARNING("Welcome Popup: giving up after {} attempts", m_spawnAttempts);
                    m_shownInCurrentLogin = true;
                    m_phase = Phase::dismissed;
                }
                return;
            }

            m_shownInCurrentLogin = true;
            m_readyAt = {};
            m_phase = Phase::visible;
            return;
        }

        if (m_phase == Phase::visible)
        {
            auto* popup = m_popup.get();
            if (!popup || !umg::isShown(popup))
            {
                // The UI tree or viewport was torn down while the modal was open.
                destroyPopup();
                releaseInput();
                m_phase = Phase::dismissed;
                return;
            }

            auto* primary =
                popup->UMG_Popup_Bottom_Button ? popup->UMG_Popup_Bottom_Button->Btn_1 : nullptr;
            if (primary && primary->Text_Info && m_labelRefreshes < maxLabelRefreshes)
            {
                const std::wstring wantedConfirm(popupConfirm);
                const auto current = readTextValue(primary->Text_Info->Text, maxConfirmLength);
                if (!current || *current != wantedConfirm)
                {
                    setButtonLabel(primary, wantedConfirm);
                    ++m_labelRefreshes;
                }
            }

            bool dismiss = false;
            if (auto* clickArea = primary ? primary->Btn_ClickArea : nullptr)
            {
                const bool pressed = clickArea->IsPressed();
                const bool hovered = clickArea->IsHovered();
                if (pressed)
                {
                    m_confirmArmed = true;
                }
                else if (m_confirmArmed)
                {
                    m_confirmArmed = false;
                    if (hovered) dismiss = true;
                }
            }

            const bool menuOpen = core::ui::menu::isOpen();
            const bool enterDown = core::input::isKeyDown(VK_RETURN);
            const bool escapeDown = core::input::isKeyDown(VK_ESCAPE);
            if (!menuOpen && ((enterDown && !m_enterWasDown) || (escapeDown && !m_escapeWasDown)))
                dismiss = true;
            m_enterWasDown = enterDown;
            m_escapeWasDown = escapeDown;

            if (!dismiss) return;

            destroyPopup();
            releaseInput();
            auto* controller = sdk::getLocalPlayerController();
            const bool cursorAfter =
                controller ? static_cast<bool>(controller->bShowMouseCursor) : false;
            m_phase = Phase::dismissed;
            LOG_INFO("Welcome Popup: dismissed (label refreshes {}, cursor {})",
                     m_labelRefreshes,
                     cursorAfter);
            return;
        }
    }

} // namespace cheat::features
