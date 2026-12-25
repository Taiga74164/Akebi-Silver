#include "pch.h"

#include "core/input.h"

#include "core/config/hotkey.h"
#include "core/cursor_restore.h"
#include "core/log.h"
#include "core/memory/hook.h"
#include "core/ui/menu.h"

#include <backends/imgui_impl_win32.h>
#include <utility>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam,
                                                             LPARAM lParam);

namespace core::input
{
    namespace
    {

        HWND g_window = nullptr;
        WNDPROC g_originalWndProc = nullptr;
        std::function<bool()> g_shouldBlock;
        std::mutex g_imguiMutex;
        std::atomic<bool> g_passthrough{false};
        UINT g_taskMessage = 0;
        std::array<std::atomic<bool>, 256> g_keysDown{};
        std::atomic<void (*)()> g_windowTask{nullptr};
        std::atomic<bool> g_capture{false};
        // Window thread. False until the cursor has been centered once, so the first delta is
        // not the distance from wherever the cursor was.
        bool g_cursorCentered = false;

        decltype(&ClipCursor) g_clipCursor = nullptr;
        decltype(&SetCursorPos) g_setCursorPos = nullptr;
        std::mutex g_cursorMutex;
        std::optional<CursorRestore> g_restore;
        bool g_restoredClip = false;

        std::optional<RECT> foregroundClient()
        {
            RECT rect{};
            POINT origin{};
            if (!g_window || GetForegroundWindow() != g_window || IsIconic(g_window) ||
                !GetClientRect(g_window, &rect) || !ClientToScreen(g_window, &origin) ||
                rect.right <= 0 || rect.bottom <= 0)
                return {};
            OffsetRect(&rect, origin.x, origin.y);
            return rect;
        }

        struct QueuedMessage
        {
            HWND hwnd;
            UINT msg;
            WPARAM wParam;
            LPARAM lParam;
        };
        std::mutex g_queueMutex;
        std::vector<QueuedMessage> g_messageQueue;

        bool blocking()
        {
            return g_capture || (ui::menu::isOpen() && g_shouldBlock && g_shouldBlock());
        }

        int keyFromMessage(UINT msg, WPARAM wParam, LPARAM lParam)
        {
            switch (msg)
            {
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN:
                return (lParam & (1 << 30)) ? 0 : static_cast<int>(wParam);
            case WM_MBUTTONDOWN:
                return VK_MBUTTON;
            case WM_XBUTTONDOWN:
                return GET_XBUTTON_WPARAM(wParam) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2;
            default:
                return 0;
            }
        }

        void trackKeyboard(UINT msg, WPARAM wParam)
        {
            switch (msg)
            {
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN:
            case WM_KEYUP:
            case WM_SYSKEYUP:
                if (wParam < g_keysDown.size())
                    g_keysDown[wParam] = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
                break;
            case WM_KILLFOCUS:
                for (auto& key : g_keysDown)
                    key = false;
                break;
            default:
                break;
            }
        }

        bool isReleaseMessage(UINT msg)
        {
            switch (msg)
            {
            case WM_KEYUP:
            case WM_SYSKEYUP:
            case WM_LBUTTONUP:
            case WM_RBUTTONUP:
            case WM_MBUTTONUP:
            case WM_XBUTTONUP:
                return true;
            default:
                return false;
            }
        }

        bool isInputMessage(UINT msg)
        {
            return (msg >= WM_KEYFIRST && msg <= WM_KEYLAST) ||
                   (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) || msg == WM_INPUT;
        }

        // ImGui's Win32 handler calls SetCapture/ReleaseCapture; running it inside the game's own
        // WndProc dispatch corrupts the game's mouse-capture state. Queue the messages and replay
        // them on the render thread, where the capture calls are inert.
        bool forwardToImGui(UINT msg)
        {
            return (isInputMessage(msg) && msg != WM_INPUT) || msg == WM_SETFOCUS ||
                   msg == WM_KILLFOCUS;
        }

        LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
        {
            if (msg == WM_KILLFOCUS || (msg == WM_ACTIVATEAPP && !wParam) ||
                msg == WM_ENTERSIZEMOVE || msg == WM_DESTROY)
            {
                const std::scoped_lock lock(g_cursorMutex);
                if (g_restoredClip) g_clipCursor(nullptr);
                g_restoredClip = false;
                g_restore.reset();
            }
            if ((msg == WM_SETFOCUS || msg == WM_EXITSIZEMOVE) && ui::menu::isOpen())
                menuVisibilityChanged(true);
            if (msg == g_taskMessage && g_taskMessage != 0)
            {
                if (void (*task)() = g_windowTask.exchange(nullptr)) task();
                return 0;
            }

            trackKeyboard(msg, wParam);
            if (const int vk = keyFromMessage(msg, wParam, lParam); vk != 0 && dispatchKeyDown(vk))
                return 0;

            if (forwardToImGui(msg))
            {
                std::scoped_lock lock(g_queueMutex);
                g_messageQueue.push_back({hwnd, msg, wParam, lParam});
            }

            // Releases always reach the game so keys held when the menu opened do not stick.
            if (blocking() && isInputMessage(msg) && !isReleaseMessage(msg))
            {
                if (msg == WM_INPUT) return DefWindowProcW(hwnd, msg, wParam, lParam);
                return 0;
            }
            if (msg == WM_SETCURSOR && ui::menu::isOpen() && LOWORD(lParam) == HTCLIENT)
            {
                SetCursor(nullptr);
                return TRUE;
            }

            return CallWindowProcW(g_originalWndProc, hwnd, msg, wParam, lParam);
        }

        LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
        {
            hook::InFlight inFlight;
            if (g_passthrough) return CallWindowProcW(g_originalWndProc, hwnd, msg, wParam, lParam);
            try
            {
                return handleMessage(hwnd, msg, wParam, lParam);
            }
            catch (const std::exception& e)
            {
                LOG_ERROR("Window message 0x{:X} failed: {}", msg, e.what());
                return DefWindowProcW(hwnd, msg, wParam, lParam);
            }
        }

        BOOL WINAPI clipCursorDetour(const RECT* rect)
        {
            hook::InFlight inFlight;
            const std::scoped_lock lock(g_cursorMutex);
            if (ui::menu::isOpen())
            {
                if (const auto bounds = foregroundClient())
                {
                    if (!g_restore)
                    {
                        g_restore.emplace();
                        g_clipCursor(nullptr);
                        g_restoredClip = false;
                    }
                    g_restore->remember(rect, *bounds);
                }
                return TRUE;
            }
            g_restore.reset();
            g_restoredClip = false;
            return g_clipCursor(rect);
        }

        BOOL WINAPI setCursorPosDetour(int x, int y)
        {
            hook::InFlight inFlight;
            if (ui::menu::isOpen())
            {
                const std::scoped_lock lock(g_cursorMutex);
                if (g_restore) g_restore->position = POINT{x, y};
                return TRUE;
            }
            if (g_capture) return TRUE;
            return g_setCursorPos(x, y);
        }

    } // namespace

    void menuVisibilityChanged(bool open)
    {
        const std::scoped_lock lock(g_cursorMutex);
        if (!g_clipCursor || !g_setCursorPos) return;
        const auto bounds = foregroundClient();
        if (open)
        {
            if (!bounds || g_restore) return;
            RECT old{};
            g_restore.emplace();
            if (GetClipCursor(&old)) g_restore->remember(&old, *bounds);
            // Bypass our detour so the overlay's own unlock never replaces the saved clip.
            g_clipCursor(nullptr);
            g_restoredClip = false;
            return;
        }

        auto restore = std::exchange(g_restore, std::nullopt);
        if (!bounds || !restore) return;
        PostMessageW(g_window,
                     WM_SETCURSOR,
                     reinterpret_cast<WPARAM>(g_window),
                     MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
        const auto rect = restore->restore(*bounds);
        if (!rect) return;
        if (restore->position && PtInRect(&*bounds, *restore->position))
            g_setCursorPos(restore->position->x, restore->position->y);
        if (GetForegroundWindow() == g_window) g_restoredClip = g_clipCursor(&*rect) != FALSE;
    }

    bool initialize(HWND window, std::function<bool()> shouldBlockInput)
    {
        g_window = window;
        g_shouldBlock = std::move(shouldBlockInput);
        g_taskMessage = RegisterWindowMessageW(L"AkebiSilver.Task");

        // user32 is delay-loaded, so &ClipCursor may still be a load thunk in this image.
        const HMODULE user32 = GetModuleHandleW(L"user32.dll");
        // A request made while the menu is open may be the game's only lock request.
        hook::create(reinterpret_cast<void*>(GetProcAddress(user32, "ClipCursor")),
                     &clipCursorDetour,
                     g_clipCursor);
        hook::create(reinterpret_cast<void*>(GetProcAddress(user32, "SetCursorPos")),
                     &setCursorPosDetour,
                     g_setCursorPos);

        g_originalWndProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&wndProc)));
        if (!g_originalWndProc)
        {
            LOG_ERROR("Failed to subclass window: {}", GetLastError());
            return false;
        }
        return true;
    }

    bool shutdown()
    {
        g_passthrough = true;
        {
            const std::scoped_lock lock(g_cursorMutex);
            if (g_restoredClip) g_clipCursor(nullptr);
            g_restoredClip = false;
            g_restore.reset();
        }
        if (!g_originalWndProc) return true;
        if (reinterpret_cast<WNDPROC>(GetWindowLongPtrW(g_window, GWLP_WNDPROC)) != &wndProc)
        {
            LOG_ERROR("Window procedure was subclassed after ours; it cannot be restored safely");
            return false;
        }
        SetWindowLongPtrW(g_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_originalWndProc));
        return true;
    }

    bool isKeyDown(int vk)
    {
        return vk >= 0 && static_cast<std::size_t>(vk) < g_keysDown.size() && g_keysDown[vk];
    }

    void captureInput(bool capture)
    {
        g_capture = capture;
        if (!capture) g_cursorCentered = false;
    }

    POINT takeMouseDelta()
    {
        const auto bounds = foregroundClient();
        POINT cursor{};
        if (!g_capture || !g_setCursorPos || !bounds || ui::menu::isOpen() ||
            !GetCursorPos(&cursor))
        {
            g_cursorCentered = false;
            return {};
        }
        const POINT center{(bounds->left + bounds->right) / 2, (bounds->top + bounds->bottom) / 2};
        g_setCursorPos(center.x, center.y);
        if (!std::exchange(g_cursorCentered, true)) return {};
        return {cursor.x - center.x, cursor.y - center.y};
    }

    void drainInputMessages()
    {
        if (!ImGui::GetCurrentContext()) return;
        std::vector<QueuedMessage> messages;
        {
            std::scoped_lock lock(g_queueMutex);
            messages.swap(g_messageQueue);
        }
        for (const QueuedMessage& m : messages)
            ImGui_ImplWin32_WndProcHandler(m.hwnd, m.msg, m.wParam, m.lParam);
    }

    void postToWindowThread(void (*task)())
    {
        if (!g_windowTask.exchange(task) && !PostMessageW(g_window, g_taskMessage, 0, 0))
            g_windowTask = nullptr;
    }

    std::mutex& imguiMutex()
    {
        return g_imguiMutex;
    }

} // namespace core::input
