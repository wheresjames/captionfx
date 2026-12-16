// Picks the overlay backend for this session. CAPTIONFX_OVERLAY=x11|kwin|gnome forces one
// on Linux; Windows has the one; macOS has none (its windows have no title bar to fill:
// the desktop widget and the menu bar item show the effect there).

#include "backends.hpp"

#include <cstdlib>
#include <string_view>

namespace captionfx {

#if CAPTIONFX_HAVE_WIN32

std::unique_ptr<OverlayBackend> make_overlay_backend(std::string* error) { return make_win32_overlay(error); }

#elif defined(__APPLE__)

std::unique_ptr<OverlayBackend> make_overlay_backend(std::string* error) {
  if (error) *error = "not on macOS (its windows have no title bar for the effect)";
  return nullptr;
}

#else

namespace {

std::string_view env(const char* name) {
  const char* v = std::getenv(name);
  return v ? v : "";
}

bool gnome_wayland_session() {
  if (env("WAYLAND_DISPLAY").empty()) return false;
  return env("XDG_CURRENT_DESKTOP").find("GNOME") != std::string_view::npos;  // also "ubuntu:GNOME"
}

/// Tries a Wayland backend; on failure falls back to X11 through Xwayland (which only
/// decorates X11 windows), keeping the reason. forced: no fallback.
std::unique_ptr<OverlayBackend> wayland_or_x11(std::unique_ptr<OverlayBackend> (*make)(std::string*),
                                               const char* name, bool forced, std::string* error) {
  std::string why;
  if (auto backend = make(&why)) return backend;
  if (forced) {
    if (error) *error = std::string(name) + " overlay: " + why;
    return nullptr;
  }
  auto x11 = make_x11_overlay(error);
  if (!x11 && error) *error = std::string(name) + " overlay: " + why + "; X11: " + *error;
  return x11;
}

bool kde_wayland_session() {
  if (env("WAYLAND_DISPLAY").empty()) return false;
  const std::string_view desktop = env("XDG_CURRENT_DESKTOP");
  return desktop.find("KDE") != std::string_view::npos || !env("KDE_FULL_SESSION").empty();
}

}  // namespace

std::unique_ptr<OverlayBackend> make_overlay_backend(std::string* error) {
  const std::string_view forced = env("CAPTIONFX_OVERLAY");
#if CAPTIONFX_HAVE_KWIN
  if (forced == "kwin" || (forced.empty() && kde_wayland_session()))
    return wayland_or_x11(make_kwin_overlay, "KWin", forced == "kwin", error);
#endif
#if CAPTIONFX_HAVE_GNOME
  if (forced == "gnome" || (forced.empty() && gnome_wayland_session()))
    return wayland_or_x11(make_gnome_overlay, "GNOME Shell", forced == "gnome", error);
#endif
  if (forced == "kwin" || forced == "gnome") {
    if (error) *error = "built without the " + std::string(forced) + " overlay (CAPTIONFX_BACKEND_KWIN / _GNOME)";
    return nullptr;
  }
  return make_x11_overlay(error);
}

#endif  // CAPTIONFX_HAVE_WIN32

}  // namespace captionfx
