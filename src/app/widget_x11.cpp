#include "widget_x11.hpp"

#include <QGuiApplication>

#if CAPTIONFX_HAVE_X11
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#endif

#include <vector>

namespace captionfx::x11 {

#if CAPTIONFX_HAVE_X11
namespace {

Display* display() {
  if (QGuiApplication::platformName() != QLatin1String("xcb")) return nullptr;
  auto* native = qApp ? qApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
  return native ? native->display() : nullptr;
}

Atom atom(Display* d, const char* name) { return XInternAtom(d, name, False); }

int ignore_error(Display*, XErrorEvent*) { return 0; }

/**
 * Windows can go away between two requests (the active window closing, say). Xlib's default
 * handler exits the process on such an error, so each call here ignores errors itself instead
 * of relying on a handler some other part of the program may or may not have installed. The
 * XSync makes errors from this call's requests arrive while the guard is still in place.
 */
class ErrorGuard {
 public:
  explicit ErrorGuard(Display* d) : d_(d), previous_(XSetErrorHandler(ignore_error)) {}
  ~ErrorGuard() {
    XSync(d_, False);
    XSetErrorHandler(previous_);
  }
  ErrorGuard(const ErrorGuard&) = delete;
  ErrorGuard& operator=(const ErrorGuard&) = delete;

 private:
  Display* d_;
  XErrorHandler previous_;
};

/// A property of 32-bit items (CARDINAL, WINDOW, ATOM): as longs, Xlib's format-32 type.
std::vector<long> get_longs(Display* d, Window w, Atom property, Atom type) {
  Atom actual = 0;
  int format = 0;
  unsigned long count = 0, after = 0;
  unsigned char* data = nullptr;
  std::vector<long> out;
  if (XGetWindowProperty(d, w, property, 0, 1024, False, type, &actual, &format, &count, &after, &data) == Success &&
      data && format == 32) {
    const long* items = reinterpret_cast<const long*>(data);
    out.assign(items, items + count);
  }
  if (data) XFree(data);
  return out;
}

}  // namespace

bool available() { return display() != nullptr; }

std::optional<Rect> root_size() {
  Display* d = display();
  if (!d) return std::nullopt;
  const ErrorGuard guard(d);
  XWindowAttributes a{};
  if (!XGetWindowAttributes(d, DefaultRootWindow(d), &a)) return std::nullopt;
  return Rect{0, 0, a.width, a.height};
}

void set_strut(unsigned long window, const StrutPartial& strut) {
  Display* d = display();
  if (!d || !window) return;
  const ErrorGuard guard(d);
  const Atom partial = atom(d, "_NET_WM_STRUT_PARTIAL"), plain = atom(d, "_NET_WM_STRUT");
  bool any = false;
  for (long v : strut) any = any || v != 0;
  if (!any) {
    XDeleteProperty(d, window, partial);
    XDeleteProperty(d, window, plain);
  } else {
    long values[12];
    for (int i = 0; i < 12; ++i) values[i] = strut[static_cast<size_t>(i)];
    XChangeProperty(d, window, partial, XA_CARDINAL, 32, PropModeReplace, reinterpret_cast<unsigned char*>(values), 12);
    XChangeProperty(d, window, plain, XA_CARDINAL, 32, PropModeReplace, reinterpret_cast<unsigned char*>(values), 4);
  }
  XFlush(d);
}

std::optional<Rect> work_area_without(unsigned long self, const Rect& screen) {
  Display* d = display();
  if (!d) return std::nullopt;
  const ErrorGuard guard(d);
  const Window root = DefaultRootWindow(d);
  XWindowAttributes ra{};
  if (!XGetWindowAttributes(d, root, &ra)) return std::nullopt;
  const Atom partial = atom(d, "_NET_WM_STRUT_PARTIAL"), plain = atom(d, "_NET_WM_STRUT");
  std::vector<StrutPartial> struts;
  for (long id : get_longs(d, root, atom(d, "_NET_CLIENT_LIST"), XA_WINDOW)) {
    const auto w = static_cast<Window>(id);
    if (w == self) continue;
    StrutPartial s{};
    std::vector<long> v = get_longs(d, w, partial, XA_CARDINAL);
    if (v.size() >= 12) {
      for (size_t i = 0; i < 12; ++i) s[i] = v[i];
    } else {
      // The older _NET_WM_STRUT: the whole edge.
      v = get_longs(d, w, plain, XA_CARDINAL);
      if (v.size() < 4) continue;
      for (size_t i = 0; i < 4; ++i) s[i] = v[i];
      s[4] = s[6] = s[8] = s[10] = 0;
      s[5] = s[7] = ra.height - 1;
      s[9] = s[11] = ra.width - 1;
    }
    struts.push_back(s);
  }
  return work_area_from_struts(screen, ra.width, ra.height, struts);
}

std::optional<Rect> active_fullscreen_window() {
  Display* d = display();
  if (!d) return std::nullopt;
  const ErrorGuard guard(d);
  const Window root = DefaultRootWindow(d);
  const std::vector<long> active = get_longs(d, root, atom(d, "_NET_ACTIVE_WINDOW"), XA_WINDOW);
  if (active.empty() || active[0] == 0) return std::nullopt;
  const auto w = static_cast<Window>(active[0]);
  const Atom fullscreen = atom(d, "_NET_WM_STATE_FULLSCREEN");
  bool is_fullscreen = false;
  for (long a : get_longs(d, w, atom(d, "_NET_WM_STATE"), XA_ATOM)) is_fullscreen = is_fullscreen || static_cast<Atom>(a) == fullscreen;
  if (!is_fullscreen) return std::nullopt;
  XWindowAttributes a{};
  int x = 0, y = 0;
  Window child = 0;
  if (!XGetWindowAttributes(d, w, &a) || !XTranslateCoordinates(d, w, root, 0, 0, &x, &y, &child)) return std::nullopt;
  return Rect{x, y, a.width, a.height};
}

void forbid_maximize(unsigned long window) {
  Display* d = display();
  if (!d || !window) return;
  const ErrorGuard guard(d);
  // _MOTIF_WM_HINTS: flags (functions | decorations), functions (resize | move), decorations
  // (none), input mode, status.
  long hints[5] = {1 | 2, 2 | 4, 0, 0, 0};
  const Atom motif = atom(d, "_MOTIF_WM_HINTS");
  XChangeProperty(d, window, motif, motif, 32, PropModeReplace, reinterpret_cast<unsigned char*>(hints), 5);
  XFlush(d);
}

void set_on_all_desktops(unsigned long window) {
  Display* d = display();
  if (!d || !window) return;
  const ErrorGuard guard(d);
  XEvent e{};
  e.xclient.type = ClientMessage;
  e.xclient.window = window;
  e.xclient.message_type = atom(d, "_NET_WM_DESKTOP");
  e.xclient.format = 32;
  e.xclient.data.l[0] = 0xFFFFFFFF;  // every desktop
  e.xclient.data.l[1] = 2;           // from a pager-like tool: honour it
  XSendEvent(d, DefaultRootWindow(d), False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
  XFlush(d);
}

#else

bool available() { return false; }
std::optional<Rect> root_size() { return std::nullopt; }
void set_strut(unsigned long, const StrutPartial&) {}
std::optional<Rect> work_area_without(unsigned long, const Rect&) { return std::nullopt; }
std::optional<Rect> active_fullscreen_window() { return std::nullopt; }
void forbid_maximize(unsigned long) {}
void set_on_all_desktops(unsigned long) {}

#endif

}  // namespace captionfx::x11
