#pragma once

// The overlay backends; overlay.cpp picks one for the session.

#include <captionfx/overlay.hpp>

#include <memory>
#include <string>

namespace captionfx {

#if CAPTIONFX_HAVE_X11
/// X11 (and XWayland): an override-redirect window above the focused frame.
std::unique_ptr<OverlayBackend> make_x11_overlay(std::string* error);
#endif

#if CAPTIONFX_HAVE_WIN32
/// Windows: a layered, click-through window above the foreground window's title bar.
std::unique_ptr<OverlayBackend> make_win32_overlay(std::string* error);
#endif

#if CAPTIONFX_HAVE_GNOME
/// GNOME on Wayland: CaptionFX's GNOME Shell extension reports the focused window and
/// shows the frames above it.
std::unique_ptr<OverlayBackend> make_gnome_overlay(std::string* error);
#endif

#if CAPTIONFX_HAVE_KWIN
/// KDE Plasma on Wayland: a KWin script reports the active window, a layer-shell
/// surface shows the frames.
std::unique_ptr<OverlayBackend> make_kwin_overlay(std::string* error);
#endif

}  // namespace captionfx
