#pragma once

#include <Windows.h>

#include <functional>
#include <mutex>

namespace core::input
{

    bool initialize(HWND window, std::function<bool()> shouldBlockInput);
    // Returns false when another module subclassed the window after us; our procedure then stays in
    // the chain.
    bool shutdown();
    void menuVisibilityChanged(bool open);

    // Keyboard state as the game window saw it; cleared when the window loses focus.
    bool isKeyDown(int vk);

    // Keeps keyboard and mouse input from the game, as an open menu does, while the caller steers
    // something of its own.
    void captureInput(bool capture);

    // Mouse movement in pixels since the last call, measured by re-centering the cursor. Window
    // thread, while capturing; zero while the menu is open or the window is in the background.
    POINT takeMouseDelta();

    // Replays the window messages collected on the game thread into ImGui's Win32 handler. Must run
    // on the render thread, before ImGui_ImplWin32_NewFrame.
    void drainInputMessages();

    // Runs task on the window thread, which is the game thread, at its next message pump. A task
    // already pending is replaced.
    void postToWindowThread(void (*task)());

    // Serializes ImGui input events (window thread) with frame setup (render thread).
    std::mutex& imguiMutex();

} // namespace core::input
