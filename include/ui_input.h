#pragma once
#include <Windows.h>

namespace nyx::ui
{
// The HUD must ignore input. The menu needs both mouse input and activation
// so that Windows can route text entry and wheel events to it.
inline constexpr LONG passiveStyles = WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;

class MenuInput
{
    HWND previous = nullptr;

public:
    bool SetOpen(HWND window, bool open)
    {
        const LONG before = GetWindowLongW(window, GWL_EXSTYLE);
        const LONG after = open ? before & ~passiveStyles : before | passiveStyles;
        if (before == after) return true;
        SetLastError(ERROR_SUCCESS);
        if (!SetWindowLongW(window, GWL_EXSTYLE, after) && GetLastError()) return false;
        constexpr UINT flags = SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE |
                               SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
        if (!SetWindowPos(window, nullptr, 0, 0, 0, 0, flags))
        {
            const DWORD error = GetLastError();
            SetWindowLongW(window, GWL_EXSTYLE, before);
            SetLastError(error);
            return false;
        }
        if (open)
        {
            previous = GetForegroundWindow();
            // Request focus once on a user action. If Windows declines,
            // the next click can still activate the menu normally.
            if (IsWindowVisible(window)) SetForegroundWindow(window);
        }
        else
        {
            if (GetCapture() == window) ReleaseCapture();
            if (GetForegroundWindow() == window && previous != window && IsWindow(previous))
                SetForegroundWindow(previous);
            previous = nullptr;
        }
        return true;
    }
};
}
