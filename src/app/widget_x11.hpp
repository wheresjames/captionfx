#pragma once

// What the desktop widget needs from X11 that Qt doesn't offer: reserving its strip
// (_NET_WM_STRUT_PARTIAL), the work area without its own strip, the active window's
// fullscreen state, and being on every workspace. Kept apart from the Qt code because
// Xlib's macros (Status, None, Bool) clash with other names. Everything is a no-op
// (or nullopt) when the session isn't X11.

#include <captionfx/geometry.hpp>
#include <captionfx/rect.hpp>

#include <optional>

namespace captionfx::x11 {

/// The Qt session is X11 (xcb) and Xlib is reachable.
bool available();
/// Root window size, device px.
std::optional<Rect> root_size();
/// Sets the window's _NET_WM_STRUT_PARTIAL and _NET_WM_STRUT; an all-zero strut removes them.
void set_strut(unsigned long window, const StrutPartial& strut);
/// The screen's work area (device px), trimmed by the struts of every managed window except
/// `self`: so the widget's own reserved strip never pushes it further in.
std::optional<Rect> work_area_without(unsigned long self, const Rect& screen);
/// The active window's frame (device px) when it is fullscreen; nullopt otherwise.
std::optional<Rect> active_fullscreen_window();
/// Tells the window manager (Motif hints) the window can be moved and resized but not
/// maximized, so it isn't maximized or tiled when dragged to a screen edge; no decorations.
void forbid_maximize(unsigned long window);
/// Asks the window manager to show the window on every workspace.
void set_on_all_desktops(unsigned long window);

}  // namespace captionfx::x11
