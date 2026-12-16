#include "widget_win32.hpp"

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cwchar>

namespace captionfx::win {
namespace {

HWND hwnd(std::uintptr_t w) { return reinterpret_cast<HWND>(w); }  // NOLINT(performance-no-int-to-ptr)

Rect to_rect(const RECT& r) { return {r.left, r.top, r.right - r.left, r.bottom - r.top}; }

bool monitor_at(int x, int y, MONITORINFO& info) {
  info = {};
  info.cbSize = sizeof info;
  const HMONITOR m = MonitorFromPoint(POINT{x, y}, MONITOR_DEFAULTTOPRIMARY);
  return m && GetMonitorInfoW(m, &info);
}

APPBARDATA bar(std::uintptr_t window) {
  APPBARDATA abd{};
  abd.cbSize = sizeof abd;
  abd.hWnd = hwnd(window);
  return abd;
}

std::uintptr_t g_registered = 0;  ///< The window registered as an AppBar (one widget per process).

}  // namespace

unsigned appbar_callback_message() {
  static const UINT id = RegisterWindowMessageW(L"CaptionFX.AppBar");
  return id;
}

std::optional<AppBarPlace> appbar_set(std::uintptr_t window, bool top, int height, int point_x, int point_y) {
  if (!window) return std::nullopt;
  MONITORINFO info;
  if (!monitor_at(point_x, point_y, info)) return std::nullopt;
  if (g_registered != window) {
    if (g_registered) appbar_remove(g_registered);
    APPBARDATA abd = bar(window);
    abd.uCallbackMessage = appbar_callback_message();
    if (!SHAppBarMessage(ABM_NEW, &abd)) return std::nullopt;
    g_registered = window;
  }
  // Propose the whole edge of the monitor; the shell moves it clear of other AppBars (the
  // taskbar), then the height is applied from the edge it settled on.
  APPBARDATA abd = bar(window);
  abd.uEdge = top ? ABE_TOP : ABE_BOTTOM;
  abd.rc = info.rcMonitor;
  if (top) abd.rc.bottom = abd.rc.top + height;
  else abd.rc.top = abd.rc.bottom - height;
  SHAppBarMessage(ABM_QUERYPOS, &abd);
  if (top) abd.rc.bottom = abd.rc.top + height;
  else abd.rc.top = abd.rc.bottom - height;
  SHAppBarMessage(ABM_SETPOS, &abd);
  return AppBarPlace{to_rect(abd.rc), to_rect(info.rcMonitor)};
}

void appbar_remove(std::uintptr_t window) {
  if (!window || g_registered != window) return;
  APPBARDATA abd = bar(window);
  SHAppBarMessage(ABM_REMOVE, &abd);
  g_registered = 0;
}

AppBarEvent appbar_event(std::uintptr_t window, const void* msg) {
  const MSG* m = static_cast<const MSG*>(msg);
  if (!m || !window || g_registered != window || m->hwnd != hwnd(window)) return AppBarEvent::None;
  APPBARDATA abd = bar(window);
  if (m->message == WM_ACTIVATE) {
    SHAppBarMessage(ABM_ACTIVATE, &abd);
  } else if (m->message == WM_WINDOWPOSCHANGED) {
    SHAppBarMessage(ABM_WINDOWPOSCHANGED, &abd);
  } else if (m->message == appbar_callback_message()) {
    if (m->wParam == ABN_POSCHANGED) return AppBarEvent::Moved;
    if (m->wParam == ABN_FULLSCREENAPP) return m->lParam ? AppBarEvent::Fullscreen : AppBarEvent::NoFullscreen;
  }
  return AppBarEvent::None;
}

bool fullscreen_in_front(int point_x, int point_y) {
  const HWND fg = GetForegroundWindow();
  if (!fg || !IsWindowVisible(fg) || IsIconic(fg)) return false;
  DWORD pid = 0;
  GetWindowThreadProcessId(fg, &pid);
  if (pid == GetCurrentProcessId()) return false;  // its own windows (settings, the widget)
  wchar_t cls[64] = {};
  GetClassNameW(fg, cls, 64);
  // The desktop and the taskbar cover the screen too, without being "fullscreen".
  for (const wchar_t* shell : {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"})
    if (std::wcscmp(cls, shell) == 0) return false;
  MONITORINFO here;
  if (!monitor_at(point_x, point_y, here)) return false;
  MONITORINFO its{};
  its.cbSize = sizeof its;
  if (!GetMonitorInfoW(MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST), &its)) return false;
  if (!EqualRect(&its.rcMonitor, &here.rcMonitor)) return false;  // on another monitor
  RECT r{};
  if (!GetWindowRect(fg, &r)) return false;
  const RECT& m = its.rcMonitor;
  return r.left <= m.left && r.top <= m.top && r.right >= m.right && r.bottom >= m.bottom;
}

}  // namespace captionfx::win

#else

namespace captionfx::win {

unsigned appbar_callback_message() { return 0; }
std::optional<AppBarPlace> appbar_set(std::uintptr_t, bool, int, int, int) { return std::nullopt; }
void appbar_remove(std::uintptr_t) {}
AppBarEvent appbar_event(std::uintptr_t, const void*) { return AppBarEvent::None; }
bool fullscreen_in_front(int, int) { return false; }

}  // namespace captionfx::win

#endif
