// X11 overlay: a click-through, override-redirect ARGB window kept directly
// above the focused window's frame and sized to its title strip.

#include "backends.hpp"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xresource.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/shape.h>
#include <sys/ipc.h>
#include <sys/shm.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace captionfx {
namespace {

// Windows can disappear between any two requests; such errors are expected.
int ignore_x_errors(Display*, XErrorEvent*) { return 0; }

bool g_x_error = false;
int record_x_error(Display*, XErrorEvent*) {
  g_x_error = true;
  return 0;
}

class X11Overlay final : public OverlayBackend {
 public:
  ~X11Overlay() override {
    if (!dpy_) return;
    destroy_image();
    if (gc_) XFreeGC(dpy_, gc_);
    if (win_) XDestroyWindow(dpy_, win_);
    if (cmap_) XFreeColormap(dpy_, cmap_);
    XCloseDisplay(dpy_);
  }

  bool open(std::string* error) {
    dpy_ = XOpenDisplay(nullptr);
    if (!dpy_) {
      if (error) *error = "cannot open X display (is DISPLAY set?)";
      return false;
    }
    XSetErrorHandler(ignore_x_errors);
    int shape_event = 0, shape_error = 0;
    if (!XShapeQueryExtension(dpy_, &shape_event, &shape_error)) {
      if (error) *error = "X server lacks the SHAPE extension needed for click-through";
      return false;
    }
    screen_ = DefaultScreen(dpy_);
    root_ = RootWindow(dpy_, screen_);
    intern_atoms();
    read_scale();

    XVisualInfo vinfo{};
    argb_ = XMatchVisualInfo(dpy_, screen_, 32, TrueColor, &vinfo) != 0;
    visual_ = argb_ ? vinfo.visual : DefaultVisual(dpy_, screen_);
    depth_ = argb_ ? 32 : DefaultDepth(dpy_, screen_);
    cmap_ = XCreateColormap(dpy_, root_, visual_, AllocNone);

    XSetWindowAttributes attrs{};
    attrs.override_redirect = True;
    attrs.colormap = cmap_;
    attrs.border_pixel = 0;
    attrs.background_pixel = 0;
    win_ = XCreateWindow(dpy_, root_, 0, 0, 1, 1, 0, depth_, InputOutput, visual_,
                         CWOverrideRedirect | CWColormap | CWBorderPixel | CWBackPixel, &attrs);
    // Empty input region: every click goes to the window underneath.
    XShapeCombineRectangles(dpy_, win_, ShapeInput, 0, 0, nullptr, 0, ShapeSet, Unsorted);

    XClassHint hint{const_cast<char*>("captionfx"), const_cast<char*>("CaptionFX")};
    XSetClassHint(dpy_, win_, &hint);
    XStoreName(dpy_, win_, "CaptionFX overlay");
    const Atom type = atom("_NET_WM_WINDOW_TYPE_NOTIFICATION");
    XChangeProperty(dpy_, win_, atom("_NET_WM_WINDOW_TYPE"), XA_ATOM, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(&type), 1);
    const long no_shadow = 0;  // honoured by picom/compton-style compositors
    XChangeProperty(dpy_, win_, atom("_COMPTON_SHADOW"), XA_CARDINAL, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(&no_shadow), 1);
    gc_ = XCreateGC(dpy_, win_, 0, nullptr);

    // Shared-memory uploads avoid pushing every frame through the X socket.
    // Remote displays (or servers without MIT-SHM) fall back to XPutImage.
    int shm_major = 0, shm_minor = 0;
    Bool shm_pixmaps = False;
    use_shm_ = XShmQueryVersion(dpy_, &shm_major, &shm_minor, &shm_pixmaps) == True &&
               std::getenv("CAPTIONFX_NO_SHM") == nullptr;
    shm_completion_ = XShmGetEventBase(dpy_) + ShmCompletion;

    wm_name_ = read_wm_name();
    frame_kind_ = wm_name_ == "Mutter" || wm_name_ == "GNOME Shell" ? FrameKind::Mutter
                  : wm_name_ == "KWin"                              ? FrameKind::KWin
                                                                    : FrameKind::Other;
    XSelectInput(dpy_, root_, PropertyChangeMask | SubstructureNotifyMask);
    XFlush(dpy_);
    active_dirty_ = true;
    return true;
  }

  [[nodiscard]] int event_fd() const override { return ConnectionNumber(dpy_); }

  void process_events() override {
    while (XPending(dpy_)) {
      XEvent ev;
      XNextEvent(dpy_, &ev);
      if (use_shm_ && ev.type == shm_completion_) {
        shm_busy_ = false;
      } else if (ev.type == PropertyNotify) {
        const Atom a = ev.xproperty.atom;
        if (ev.xproperty.window == root_) {
          if (a == atom("_NET_ACTIVE_WINDOW")) active_dirty_ = true;
          else if (a == atom("RESOURCE_MANAGER")) read_scale();
        } else if (ev.xproperty.window == active_) {
          props_dirty_ = true;
        }
      } else if (ev.type == ConfigureNotify && ev.xconfigure.window != win_) {
        restack_ = true;  // a top-level moved or changed stacking order
        if (ev.xconfigure.window == active_ || ev.xconfigure.window == frame_) geometry_dirty_ = true;
      } else if ((ev.type == DestroyNotify && ev.xdestroywindow.window == active_) ||
                 (ev.type == UnmapNotify && ev.xunmap.window == frame_) ||
                 (ev.type == ReparentNotify && ev.xreparent.window == active_)) {
        active_dirty_ = true;  // refresh_active() also finds a new frame for the same window
      } else if ((ev.type == MapNotify && ev.xmap.window == active_) ||
                 (ev.type == UnmapNotify && ev.xunmap.window == active_)) {
        geometry_dirty_ = true;
      }
    }
  }

  void set_policy(const OverlayPolicy& policy) override {
    policy_ = policy;
    props_dirty_ = true;
  }

  std::optional<TargetInfo> update_target() override {
    if (active_dirty_ || ++frames_since_active_check_ > 120) refresh_active();
    if (!active_ || active_ == win_) return std::nullopt;
    if (props_dirty_) refresh_properties();
    if (skip_type_) return std::nullopt;

    // Geometry is event-driven (ConfigureNotify on the client and its frame); the
    // slow re-poll only guards against window managers that skip notifications.
    if (geometry_dirty_ || ++frames_since_geometry_ > 30) refresh_geometry();
    if (!viewable_) return std::nullopt;

    auto strip = compute_title_strip(facts_, policy_, scale_);
    if (!strip) return std::nullopt;
    TargetInfo t;
    t.id = active_;
    t.strip = *strip;
    t.scale = scale_;
    t.app_id = facts_.app_id;
    t.title = title_;
    t.csd = facts_.frame.top == 0;
    if (policy_.recreate_title_bar && facts_.wm_title && *strip == *facts_.wm_title) {
      // Recreated title bar: buttons become holes, the title goes between them.
      t.title_style = title_style(strip->h);
      t.title_area = title_holes_and_area(*strip, facts_.buttons, static_cast<int>(4 * scale_), t.holes);
      refresh_bar_sample();
      t.bar_rows = bar_rows_;
      // Not sampled (no compositor yet, or a moment after a focus change): the colour the
      // WM's settings give, when they give one (KWin).
      if (t.bar_rows.empty() && frame_kind_ != FrameKind::Other && decor_ && decor_->bar_color)
        t.bar_rows.assign(static_cast<size_t>(std::max(0, strip->h)), *decor_->bar_color);
      if (decor_ && frame_kind_ != FrameKind::Other && decor_->text_color_from_bar && !bar_rows_.empty())
        t.title_style->color = contrast_text_color(bar_rows_);
      // Rounded top corners: Mutter's and KWin's frames have them; elsewhere only when the
      // user sets a radius.
      const float wm_radius = frame_kind_ != FrameKind::Other && decor_ ? decor_->corner_radius : 0.0f;
      t.corner_radius_left = t.corner_radius_right = title_corner_radius(policy_, wm_radius, scale_, facts_.maximized);
    }
    return t;
  }

  void present(const Surface& surface, const TargetInfo& target, float opacity) override {
    const int w = surface.width();
    const int h = surface.height();
    if (w <= 0 || h <= 0) return hide();
    if (shm_busy_) {
      process_events();  // the server may have finished with the segment meanwhile
      if (shm_busy_) return;  // still reading the previous frame: drop this one
    }
    if (!image_ || image_->width != w || image_->height != h) {
      destroy_image();
      if (!create_image(w, h)) return;
    }
    const std::span<std::uint32_t> pixels(reinterpret_cast<std::uint32_t*>(image_->data),
                                          static_cast<size_t>(w) * h);
    surface.to_argb32(pixels, opacity);
    if (!argb_) {
      for (auto& px : pixels) px |= 0xff000000u;  // no alpha visual: opaque fallback
    }

    const Rect& r = target.strip;
    if (r != shown_rect_) {
      XMoveResizeWindow(dpy_, win_, r.x, r.y, static_cast<unsigned>(r.w), static_cast<unsigned>(r.h));
      shown_rect_ = r;
      restack_ = true;
    }
    if (!mapped_) {
      XMapWindow(dpy_, win_);
      mapped_ = true;
      restack_ = true;
    }
    if (restack_ || ++frames_since_restack_ > 60) restack();
    if (shm_attached_) {
      XShmPutImage(dpy_, win_, gc_, image_, 0, 0, 0, 0, static_cast<unsigned>(w), static_cast<unsigned>(h), True);
      shm_busy_ = true;
    } else {
      XPutImage(dpy_, win_, gc_, image_, 0, 0, 0, 0, static_cast<unsigned>(w), static_cast<unsigned>(h));
    }
    XFlush(dpy_);
  }

  void hide() override {
    if (!mapped_) return;
    XUnmapWindow(dpy_, win_);
    XFlush(dpy_);
    mapped_ = false;
  }

  [[nodiscard]] float scale() const override { return scale_; }
  [[nodiscard]] std::string focused_app_id() const override { return active_ ? facts_.app_id : std::string(); }

  [[nodiscard]] std::string status() const override {
    std::string s = "X11";
    s += shm_attached_ || use_shm_ ? ", MIT-SHM" : ", XPutImage";
    if (!wm_name_.empty()) s += ", " + wm_name_;
    if (frame_kind_ != FrameKind::Other) s += " (title bar from frame extents and button layout)";
    if (!argb_) s += ", no 32-bit visual (opaque overlay)";
    if (!compositing()) s += ", no compositor running: transparency unavailable";
    else if (bar_window_ && bar_rows_.empty()) s += ", title bar colour not readable";
    return s;
  }

 private:
  Atom atom(const char* name) { return XInternAtom(dpy_, name, False); }

  [[nodiscard]] bool compositing() const {
    return XGetSelectionOwner(dpy_, atom_const("_NET_WM_CM_S" + std::to_string(screen_))) != None;
  }

  /**
   * Samples the WM's title area into bar_rows_ (per-row median, see title_bar_rows).
   * It is read out of the frame window, not the title window: xfwm4 lays a thin resize
   * edge over the top of the title window, and a window's own capture leaves such
   * overlapped rows black, while the frame's holds what is actually shown. Only with a
   * compositor: then every top-level renders offscreen and XGetImage returns the
   * frame's own pixels, never the overlay on top of it (even when the window is
   * partly covered by others). Sampled a moment after focus or geometry changes (the
   * WM repaints the bar as active first), then every few seconds to follow theme
   * changes. Until a new sample arrives the previous one stays in use: it is the same
   * theme, so switching windows or dragging a resize never flashes another colour.
   */
  void refresh_bar_sample() {
    const auto now = std::chrono::steady_clock::now();
    const Rect& t = *facts_.wm_title;
    if (bar_window_ != title_window_ || bar_w_ != t.w || bar_h_ != t.h) {
      bar_window_ = title_window_;
      bar_w_ = t.w;
      bar_h_ = t.h;
      bar_due_ = now + std::chrono::milliseconds(150);
    }
    if (now < bar_due_ || !bar_window_ || !frame_) return;
    bar_due_ = now + std::chrono::seconds(3);
    if (!compositing()) {
      bar_rows_.clear();
      return;
    }
    // The title area in frame coordinates, clipped to the screen: a bar dragged half off
    // screen still gives a fair sample, but every row is needed.
    int rx = 0, ry = 0;
    Window child = 0;
    if (!XTranslateCoordinates(dpy_, frame_, root_, 0, 0, &rx, &ry, &child)) return;
    const int sw = DisplayWidth(dpy_, screen_), sh = DisplayHeight(dpy_, screen_);
    const int x0 = std::max(t.x, 0), x1 = std::min(t.right(), sw);
    if (x1 - x0 < 8 || t.y < 0 || t.y + t.h > sh) return;
    XImage* img = XGetImage(dpy_, frame_, x0 - rx, t.y - ry, static_cast<unsigned>(x1 - x0), static_cast<unsigned>(t.h),
                            AllPlanes, ZPixmap);
    if (!img) return;
    std::vector<Rgb> pixels;
    if (img->red_mask && img->green_mask && img->blue_mask) {
      auto channel = [](unsigned long px, unsigned long mask) {
        int shift = 0;
        while (!((mask >> shift) & 1ul)) ++shift;
        const unsigned long max = mask >> shift;
        return static_cast<float>((px & mask) >> shift) / static_cast<float>(max);
      };
      pixels.reserve(static_cast<size_t>(img->width) * img->height);
      for (int y = 0; y < img->height; ++y)
        for (int x = 0; x < img->width; ++x) {
          const unsigned long px = XGetPixel(img, x, y);
          pixels.push_back({channel(px, img->red_mask), channel(px, img->green_mask), channel(px, img->blue_mask)});
        }
      bar_rows_ = title_bar_rows(pixels, img->width, img->height);
    }
    XDestroyImage(img);
  }
  Atom atom_const(const std::string& name) const { return XInternAtom(dpy_, name.c_str(), False); }

  void intern_atoms() {
    for (const char* name : {"_NET_ACTIVE_WINDOW", "_NET_FRAME_EXTENTS", "_GTK_FRAME_EXTENTS",
                             "_NET_WM_STATE", "_NET_WM_STATE_FULLSCREEN", "_NET_WM_STATE_HIDDEN",
                             "_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_DESKTOP",
                             "_NET_WM_WINDOW_TYPE_DOCK", "_NET_WM_NAME", "UTF8_STRING"})
      atom(name);  // the server caches interned atoms; warm them once
  }

  /// _NET_WM_NAME of the window manager (via _NET_SUPPORTING_WM_CHECK), e.g. "Xfwm4".
  std::string read_wm_name() {
    auto check = get_cardinals(root_, atom("_NET_SUPPORTING_WM_CHECK"), XA_WINDOW, 1);
    return check.empty() ? std::string() : get_text(static_cast<Window>(check[0]));
  }

  void read_scale() {
    scale_ = 1.0f;
    XrmInitialize();
    const char* rms = XResourceManagerString(dpy_);
    if (!rms) return;
    XrmDatabase db = XrmGetStringDatabase(rms);
    char* type = nullptr;
    XrmValue value{};
    if (XrmGetResource(db, "Xft.dpi", "Xft.Dpi", &type, &value) && value.addr) {
      const float dpi = std::strtof(value.addr, nullptr);
      if (dpi > 0.0f) scale_ = dpi / 96.0f;
    }
    XrmDestroyDatabase(db);
  }

  std::vector<long> get_cardinals(Window w, Atom prop, Atom type, size_t want) {
    Atom actual = 0;
    int format = 0;
    unsigned long n = 0, after = 0;
    unsigned char* data = nullptr;
    std::vector<long> out;
    if (XGetWindowProperty(dpy_, w, prop, 0, static_cast<long>(want), False, type, &actual, &format,
                           &n, &after, &data) == Success && data) {
      if (format == 32) {
        const long* v = reinterpret_cast<const long*>(data);
        out.assign(v, v + n);
      }
      XFree(data);
    }
    return out;
  }

  std::string get_text(Window w) {
    Atom actual = 0;
    int format = 0;
    unsigned long n = 0, after = 0;
    unsigned char* data = nullptr;
    std::string out;
    if (XGetWindowProperty(dpy_, w, atom("_NET_WM_NAME"), 0, 1024, False, atom("UTF8_STRING"),
                           &actual, &format, &n, &after, &data) == Success && data) {
      out.assign(reinterpret_cast<const char*>(data), n);
      XFree(data);
    }
    if (out.empty()) {
      char* name = nullptr;
      if (XFetchName(dpy_, w, &name) && name) {
        out = name;
        XFree(name);
      }
    }
    return out;
  }

  void refresh_geometry() {
    geometry_dirty_ = false;
    frames_since_geometry_ = 0;
    viewable_ = false;
    XWindowAttributes wa{};
    if (!XGetWindowAttributes(dpy_, active_, &wa) || wa.map_state != IsViewable) return;
    int rx = 0, ry = 0;
    Window child = 0;
    if (!XTranslateCoordinates(dpy_, active_, root_, 0, 0, &rx, &ry, &child)) return;
    facts_.client = {rx, ry, wa.width, wa.height};
    viewable_ = true;
    refresh_frame_parts();
  }

  /**
   * xfwm4 (and similar WMs) give the title area and each title-bar button their
   * own child windows of the frame. Their geometry gives exactly what to cover
   * and which buttons to leave visible, independent of the theme.
   */
  void refresh_frame_parts() {
    facts_.wm_title.reset();
    facts_.buttons.clear();
    title_window_ = 0;
    if (!frame_ || frame_ == active_ || facts_.frame.top <= 0) return;
    Window root_ret = 0, parent = 0;
    Window* children = nullptr;
    unsigned int count = 0;
    if (!XQueryTree(dpy_, frame_, &root_ret, &parent, &children, &count)) return;
    const int top = facts_.frame.top;
    const int frame_w = facts_.client.w + facts_.frame.left + facts_.frame.right;
    const int fx = facts_.client.x - facts_.frame.left;
    const int fy = facts_.client.y - facts_.frame.top;
    for (unsigned int i = 0; i < count; ++i) {
      if (children[i] == active_) continue;
      XWindowAttributes a{};
      if (!XGetWindowAttributes(dpy_, children[i], &a) || a.map_state == IsUnmapped) continue;
      if (a.y < 0 || a.y + a.height > top + 1 || a.width < 4 || a.height < 4) continue;
      const Rect r{fx + a.x, fy + a.y, a.width, a.height};
      if (a.height >= top - 1 && a.width > frame_w / 2) {
        if (!facts_.wm_title || r.w > facts_.wm_title->w) {  // the title area
          facts_.wm_title = r;
          title_window_ = children[i];
        }
      } else if (a.width <= 3 * top && a.x > 0 && a.x + a.width < frame_w) {
        facts_.buttons.push_back(r);  // a button (corners/sides touch the frame edge)
      }
    }
    if (children) XFree(children);
    if (facts_.wm_title) return;
    // Mutter and KWin draw the whole frame as one surface: the title area is the top
    // frame extent, the buttons follow the WM's button layout.
    facts_.buttons.clear();
    if (const FrameDecor* decor = frame_decor()) {
      const Rect t{fx, fy, frame_w, top};
      facts_.wm_title = t;
      facts_.buttons = frame_button_rects(t, *decor);
      title_window_ = frame_;  // the bar is sampled out of the frame
    }
  }

  /// How a WM that draws its title bar as one surface lays it out (Mutter, KWin);
  /// null for others. Re-read every few seconds to follow settings changes.
  const FrameDecor* frame_decor() {
    if (frame_kind_ == FrameKind::Other) return nullptr;
    const auto now = std::chrono::steady_clock::now();
    if (decor_ && now - decor_checked_ < std::chrono::seconds(2) && decor_scale_ == scale_) return &*decor_;
    decor_checked_ = now;
    decor_scale_ = scale_;
    if (frame_kind_ == FrameKind::Mutter) {
      decor_ = mutter_frame_decor(xsetting("Gtk/DecorationLayout"), xsetting("Gtk/FontName"), scale_);
      decor_->corner_radius = mutter_corner_radius(gnome_major_version());
    } else {
      const auto desktops = get_cardinals(root_, atom("_NET_NUMBER_OF_DESKTOPS"), XA_CARDINAL, 1);
      decor_ = load_kwin_frame_decor(scale_, desktops.empty() ? 1 : static_cast<int>(desktops[0]));
    }
    return &*decor_;
  }

  /// GNOME's major version (gnome-shell, or a lone mutter), asked once; 0 when unknown.
  int gnome_major_version() {
    if (gnome_major_ >= 0) return gnome_major_;
    gnome_major_ = 0;
    for (const char* cmd : {"gnome-shell --version 2>/dev/null", "mutter --version 2>/dev/null"}) {
      if (FILE* p = ::popen(cmd, "r")) {
        char line[128] = {};
        const bool got = std::fgets(line, sizeof line, p) != nullptr;
        ::pclose(p);
        if (!got) continue;
        for (const char* c = line; *c; ++c)  // "GNOME Shell 46.0", "mutter 46.2"
          if (*c >= '0' && *c <= '9') {
            gnome_major_ = std::atoi(c);
            break;
          }
        if (gnome_major_ > 0) break;
      }
    }
    return gnome_major_;
  }

  /// A string from the XSETTINGS manager (GTK's settings on X11); empty without one.
  std::string xsetting(std::string_view name) {
    const Window owner = XGetSelectionOwner(dpy_, atom_const("_XSETTINGS_S" + std::to_string(screen_)));
    if (!owner) return {};
    Atom actual = 0;
    int format = 0;
    unsigned long n = 0, after = 0;
    unsigned char* data = nullptr;
    std::string out;
    const Atom prop = atom("_XSETTINGS_SETTINGS");
    if (XGetWindowProperty(dpy_, owner, prop, 0, 1 << 16, False, prop, &actual, &format, &n, &after, &data) ==
            Success && data) {
      if (format == 8) out = xsettings_string(std::span<const unsigned char>(data, n), name).value_or("");
      XFree(data);
    }
    return out;
  }

  /// The WM's title style; xfwm4's is re-read when its settings file changes.
  const TitleStyle& title_style(int title_height) {
    const auto now = std::chrono::steady_clock::now();
    if (now - style_checked_ > std::chrono::seconds(2) || style_scale_ != scale_ || !style_) {
      style_checked_ = now;
      if (wm_name_ == "Xfwm4") {
        std::error_code ec;
        const char* cfg = std::getenv("XDG_CONFIG_HOME");
        const std::filesystem::path base = cfg && *cfg ? std::filesystem::path(cfg)
                                                       : std::filesystem::path(std::getenv("HOME") ? std::getenv("HOME") : "") / ".config";
        const auto mtime = std::filesystem::last_write_time(base / "xfce4/xfconf/xfce-perchannel-xml/xfwm4.xml", ec);
        if (!style_ || mtime != style_mtime_ || style_scale_ != scale_) {
          style_ = load_xfwm4_title_style(scale_);
          style_mtime_ = mtime;
        }
      } else if (const FrameDecor* decor = frame_decor()) {
        style_ = decor->style;
      } else {
        style_ = default_title_style(title_height);
      }
      style_scale_ = scale_;
    }
    return *style_;
  }

  void refresh_active() {
    active_dirty_ = false;
    frames_since_active_check_ = 0;
    auto v = get_cardinals(root_, atom("_NET_ACTIVE_WINDOW"), XA_WINDOW, 1);
    const Window w = v.empty() ? 0 : static_cast<Window>(v[0]);
    if (w == active_) {
      // Same window, but its frame may be new: the window manager restarted or redecorated
      // it (reparenting it into another frame), which also unmaps the old frame.
      if (active_) {
        const Window frame = find_toplevel(active_);
        if (frame != frame_) {
          frame_ = frame;
          geometry_dirty_ = true;
          restack_ = true;
        }
      }
      return;
    }
    if (active_) XSelectInput(dpy_, active_, NoEventMask);
    active_ = w;
    frame_ = 0;
    if (active_) {
      XSelectInput(dpy_, active_, PropertyChangeMask | StructureNotifyMask);
      frame_ = find_toplevel(active_);
    }
    props_dirty_ = true;
    geometry_dirty_ = true;
    restack_ = true;
  }

  Window find_toplevel(Window w) {
    for (int depth = 0; depth < 16 && w; ++depth) {
      Window root_ret = 0, parent = 0;
      Window* children = nullptr;
      unsigned int count = 0;
      if (!XQueryTree(dpy_, w, &root_ret, &parent, &children, &count)) return 0;
      if (children) XFree(children);
      if (parent == root_ret || parent == 0) return w;
      w = parent;
    }
    return 0;
  }

  void refresh_properties() {
    props_dirty_ = false;
    // Geometry-derived facts survive a property refresh (titles change often);
    // re-read them right away in case the frame extents changed too.
    const Rect client = facts_.client;
    auto wm_title = facts_.wm_title;
    auto buttons = std::move(facts_.buttons);
    facts_ = {};
    facts_.client = client;
    facts_.wm_title = wm_title;
    facts_.buttons = std::move(buttons);
    geometry_dirty_ = true;
    skip_type_ = false;
    XClassHint hint{};
    if (XGetClassHint(dpy_, active_, &hint)) {
      facts_.app_id = hint.res_class ? hint.res_class : (hint.res_name ? hint.res_name : "");
      // Exclude lists may name either the instance or the class.
      if (hint.res_name && is_excluded(policy_, hint.res_name)) facts_.app_id = hint.res_name;
      if (hint.res_name) XFree(hint.res_name);
      if (hint.res_class) XFree(hint.res_class);
    }
    for (long t : get_cardinals(active_, atom("_NET_WM_WINDOW_TYPE"), XA_ATOM, 16)) {
      const auto a = static_cast<Atom>(t);
      if (a == atom("_NET_WM_WINDOW_TYPE_DESKTOP") || a == atom("_NET_WM_WINDOW_TYPE_DOCK"))
        skip_type_ = true;
    }
    bool maximized_vert = false, maximized_horz = false;
    for (long s : get_cardinals(active_, atom("_NET_WM_STATE"), XA_ATOM, 32)) {
      const auto a = static_cast<Atom>(s);
      if (a == atom("_NET_WM_STATE_FULLSCREEN")) facts_.fullscreen = true;
      if (a == atom("_NET_WM_STATE_MAXIMIZED_VERT")) maximized_vert = true;
      if (a == atom("_NET_WM_STATE_MAXIMIZED_HORZ")) maximized_horz = true;
      if (a == atom("_NET_WM_STATE_HIDDEN")) facts_.hidden = true;
    }
    facts_.maximized = maximized_vert && maximized_horz;
    if (auto e = get_cardinals(active_, atom("_NET_FRAME_EXTENTS"), XA_CARDINAL, 4); e.size() == 4)
      facts_.frame = {static_cast<int>(e[0]), static_cast<int>(e[1]), static_cast<int>(e[2]),
                      static_cast<int>(e[3])};
    if (auto e = get_cardinals(active_, atom("_GTK_FRAME_EXTENTS"), XA_CARDINAL, 4); e.size() == 4)
      facts_.csd_shadow = {static_cast<int>(e[0]), static_cast<int>(e[1]), static_cast<int>(e[2]),
                           static_cast<int>(e[3])};
    title_ = get_text(active_);
  }

  void restack() {
    restack_ = false;
    frames_since_restack_ = 0;
    if (frame_) {
      XWindowChanges changes{};
      changes.sibling = frame_;
      changes.stack_mode = Above;
      XConfigureWindow(dpy_, win_, CWSibling | CWStackMode, &changes);
    } else {
      XRaiseWindow(dpy_, win_);
    }
  }

  bool create_image(int w, int h) {
    if (use_shm_) {
      image_ = XShmCreateImage(dpy_, visual_, static_cast<unsigned>(depth_), ZPixmap, nullptr, &shm_, static_cast<unsigned>(w),
                               static_cast<unsigned>(h));
      if (image_) {
        shm_.shmid = shmget(IPC_PRIVATE, static_cast<size_t>(image_->bytes_per_line) * h, IPC_CREAT | 0600);
        void* addr = shm_.shmid >= 0 ? shmat(shm_.shmid, nullptr, 0) : reinterpret_cast<void*>(-1);
        if (addr != reinterpret_cast<void*>(-1)) {
          shm_.shmaddr = image_->data = static_cast<char*>(addr);
          shm_.readOnly = True;
          XErrorHandler previous = XSetErrorHandler(record_x_error);
          g_x_error = false;
          XShmAttach(dpy_, &shm_);
          XSync(dpy_, False);  // attach fails on remote displays; find out now
          XSetErrorHandler(previous);
          shmctl(shm_.shmid, IPC_RMID, nullptr);  // freed automatically once both sides detach
          if (!g_x_error) {
            shm_attached_ = true;
            return true;
          }
          shmdt(shm_.shmaddr);
        } else if (shm_.shmid >= 0) {
          shmctl(shm_.shmid, IPC_RMID, nullptr);
        }
        image_->data = nullptr;
        XDestroyImage(image_);
        image_ = nullptr;
      }
      use_shm_ = false;  // don't retry every frame
    }
    buffer_.assign(static_cast<size_t>(w) * h, 0);
    image_ = XCreateImage(dpy_, visual_, static_cast<unsigned>(depth_), ZPixmap, 0, reinterpret_cast<char*>(buffer_.data()),
                          static_cast<unsigned>(w), static_cast<unsigned>(h), 32, w * 4);
    return image_ != nullptr;
  }

  void destroy_image() {
    if (!image_) return;
    if (shm_attached_) {
      XShmDetach(dpy_, &shm_);
      XSync(dpy_, False);
      shmdt(shm_.shmaddr);
      shm_attached_ = false;
      shm_busy_ = false;
    }
    image_->data = nullptr;  // pixels are owned by buffer_ or the shm segment
    XDestroyImage(image_);
    image_ = nullptr;
  }

  Display* dpy_ = nullptr;
  int screen_ = 0;
  Window root_ = 0;
  Window win_ = 0;
  Visual* visual_ = nullptr;
  int depth_ = 24;
  Colormap cmap_ = 0;
  GC gc_ = nullptr;
  bool argb_ = false;
  float scale_ = 1.0f;

  OverlayPolicy policy_;
  Window active_ = 0;
  Window frame_ = 0;
  bool active_dirty_ = true;
  bool props_dirty_ = true;
  bool skip_type_ = false;
  int frames_since_active_check_ = 0;
  bool geometry_dirty_ = true;
  int frames_since_geometry_ = 0;
  bool viewable_ = false;
  WindowFacts facts_;
  std::string title_;
  Window title_window_ = 0;  ///< The WM's title-area child of frame_, if it has one.

  // Native title bar colours (refresh_bar_sample).
  Window bar_window_ = 0;
  int bar_w_ = 0;  ///< Title area size when bar_window_ was (re)selected.
  int bar_h_ = 0;
  std::chrono::steady_clock::time_point bar_due_{};
  std::vector<Rgb> bar_rows_;

  std::string wm_name_;
  enum class FrameKind { Other, Mutter, KWin };
  FrameKind frame_kind_ = FrameKind::Other;  ///< WMs that draw the title bar as one surface.
  std::optional<FrameDecor> decor_;
  std::chrono::steady_clock::time_point decor_checked_{};
  float decor_scale_ = 0.0f;
  int gnome_major_ = -1;  ///< GNOME's major version, -1 until asked.
  std::optional<TitleStyle> style_;
  std::chrono::steady_clock::time_point style_checked_{};
  std::filesystem::file_time_type style_mtime_{};
  float style_scale_ = 0.0f;

  bool mapped_ = false;
  bool restack_ = true;
  int frames_since_restack_ = 0;
  Rect shown_rect_;
  XImage* image_ = nullptr;
  std::vector<std::uint32_t> buffer_;
  bool use_shm_ = false;
  bool shm_attached_ = false;
  bool shm_busy_ = false;
  int shm_completion_ = -1;
  XShmSegmentInfo shm_{};
};

}  // namespace

std::unique_ptr<OverlayBackend> make_x11_overlay(std::string* error) {
  auto overlay = std::make_unique<X11Overlay>();
  if (!overlay->open(error)) return nullptr;
  return overlay;
}

}  // namespace captionfx
