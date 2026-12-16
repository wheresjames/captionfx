#pragma once

// What the desktop widget needs from Windows that Qt doesn't offer: docking as an AppBar
// (the taskbar's mechanism: the strip is taken out of the work area, so maximized windows
// stay clear of it) and noticing a fullscreen window in front. Kept apart from the Qt code
// so <windows.h> stays out of it. Everything is a no-op (or nullopt) off Windows.

#include <captionfx/rect.hpp>

#include <cstdint>
#include <optional>

namespace captionfx::win {

/// What SHAppBarMessage granted: the strip (device px) on its monitor.
struct AppBarPlace {
  Rect strip;    ///< Where the widget goes.
  Rect monitor;  ///< The whole monitor, device px.
};

/// The message id the shell sends AppBar notifications with (one per process).
unsigned appbar_callback_message();
/// Registers window (an HWND) as an AppBar, once, then claims a strip `height` device px
/// tall at the top or bottom of the monitor holding `point` (device px), next to other
/// AppBars such as the taskbar. nullopt if the shell refused.
std::optional<AppBarPlace> appbar_set(std::uintptr_t window, bool top, int height, int point_x, int point_y);
/// Unregisters it: its strip goes back to the work area.
void appbar_remove(std::uintptr_t window);
enum class AppBarEvent { None, Moved, Fullscreen, NoFullscreen };
/// Reads a message to window (a MSG*, from nativeEvent): the shell's AppBar notifications
/// (other AppBars or the taskbar moved; a fullscreen app opened or closed on its monitor).
/// Also passes WM_ACTIVATE and WM_WINDOWPOSCHANGED on to the shell, as AppBars must.
AppBarEvent appbar_event(std::uintptr_t window, const void* msg);

/// A fullscreen window is in front on the monitor holding `point` (device px): the
/// foreground window covers its whole monitor, and it is not the desktop or CaptionFX.
bool fullscreen_in_front(int point_x, int point_y);

}  // namespace captionfx::win
