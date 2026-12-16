// KDE Plasma on Wayland. Clients cannot see other windows there, so CaptionFX loads a
// small KWin script (org.kde.kwin.Scripting) that reports the active window to this
// process over D-Bus whenever it changes, and shows its frames in a wlr-layer-shell
// surface placed over that window's title bar, with an empty input region so every
// click goes through. The script is written per instance (it carries this process's
// D-Bus name) and unloaded again on exit, so nothing is installed into KWin.

#include "backends.hpp"
#include "reported_target.hpp"

#include <captionfx/window_report.hpp>
#include <captionfx/title_style.hpp>

#include <systemd/sd-bus.h>
#include <wayland-client.h>

#include "viewporter-client-protocol.h"
// The generated header names a parameter `namespace` (fine in C, a keyword in C++).
#define namespace namespace_
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#undef namespace

#include <fcntl.h>
#include <poll.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

namespace captionfx {
namespace {

constexpr const char* kObjectPath = "/com/wheresjames/CaptionFX/KWin";
constexpr const char* kInterface = "com.wheresjames.CaptionFX.KWin";

// The KWin script (KWin 6 scripting API). @SERVICE@ is this process's D-Bus name.
constexpr const char* kScript = R"JS(// CaptionFX: reports KWin's active window to CaptionFX over D-Bus.
// Loaded by CaptionFX at start (org.kde.kwin.Scripting.loadScript), unloaded when it quits.
const SERVICE = "@SERVICE@";
const PATH = "/com/wheresjames/CaptionFX/KWin";
const IFACE = "com.wheresjames.CaptionFX.KWin";
const SIGNALS = ["frameGeometryChanged", "captionChanged", "fullScreenChanged", "minimizedChanged", "outputChanged"];
let tracked = null;

function esc(s) {
  return String(s === undefined || s === null ? "" : s)
      .replace(/\\/g, "\\\\").replace(/\n/g, "\\n").replace(/\t/g, "\\t");
}
function rect(r) { return r ? [r.x, r.y, r.width, r.height].join(",") : "0,0,0,0"; }

function report() {
  const w = workspace.activeWindow;
  let lines = [];
  if (w) {
    const o = w.output;
    lines = [
      "id\t" + esc(w.internalId),
      "caption\t" + esc(w.caption),
      "app\t" + esc(w.resourceClass),
      "frame\t" + rect(w.frameGeometry),
      "client\t" + rect(w.clientGeometry),
      "fullscreen\t" + (w.fullScreen ? 1 : 0),
      "minimized\t" + (w.minimized ? 1 : 0),
      "normal\t" + ((w.normalWindow || w.dialog) ? 1 : 0),
      "decorated\t" + (w.noBorder ? 0 : 1),
      "output\t" + esc(o ? o.name : ""),
      "output_geometry\t" + rect(o ? o.geometry : null),
      "scale\t" + (o ? (o.devicePixelRatio || o.scale || 1) : 1),
      "desktops\t" + (workspace.desktops ? workspace.desktops.length : 1),
    ];
  }
  callDBus(SERVICE, PATH, IFACE, "Update", lines.join("\n"));
}

function track(w) {
  if (tracked) {
    for (const s of SIGNALS) {
      try { if (tracked[s]) tracked[s].disconnect(report); } catch (e) {}
    }
  }
  tracked = w;
  if (w) {
    for (const s of SIGNALS) if (w[s]) w[s].connect(report);
  }
  report();
}

workspace.windowActivated.connect(track);
track(workspace.activeWindow);
)JS";

std::string replace_all(std::string s, std::string_view from, std::string_view to) {
  for (size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size()))
    s.replace(at, from.size(), to);
  return s;
}

/// A shared-memory buffer the compositor reads frames from.
struct ShmBuffer {
  wl_buffer* buffer = nullptr;
  std::uint32_t* pixels = nullptr;
  size_t bytes = 0;
  int width = 0;
  int height = 0;
  bool busy = false;
};

struct Output {
  wl_output* output = nullptr;
  std::uint32_t global = 0;
  std::string name;
};

class KwinOverlay final : public OverlayBackend {
 public:
  ~KwinOverlay() override {
    disconnect_all();
    if (epoll_ >= 0) ::close(epoll_);
  }

  bool open(std::string* error) {
    // The app polls this one descriptor; it stays the same across reconnects.
    epoll_ = epoll_create1(EPOLL_CLOEXEC);
    if (epoll_ < 0) return fail(error, "epoll_create1 failed");
    if (!connect_all(error)) {
      disconnect_all();
      return false;
    }
    return true;
  }

  [[nodiscard]] int event_fd() const override { return epoll_; }

  void process_events() override { pump(); }

  void set_policy(const OverlayPolicy& policy) override { policy_ = policy; }

  std::optional<TargetInfo> update_target() override {
    if (!bus_ || !display_) reconnect();
    pump();
    return report_ ? target_for(*report_) : std::nullopt;
  }

  std::optional<TargetInfo> target_for(const ReportedWindow& w) { return reported_target(w, policy_, frame_decor(w)); }

  void present(const Surface& surface, const TargetInfo& target, float opacity) override {
    if (!display_ || !report_ || surface.width() <= 0 || surface.height() <= 0) return hide();
    const ReportedWindow& w = *report_;
    const Rect l = logical_placement(target.strip, w);
    const int lx = l.x, ly = l.y, lw = l.w, lh = l.h;

    if (layer_ && surface_output_ != w.output) destroy_surface();
    if (!layer_ && !create_surface(w.output)) return;
    if (lx != placed_.x || ly != placed_.y) {
      zwlr_layer_surface_v1_set_margin(layer_, ly, 0, 0, lx);
      placed_.x = lx;
      placed_.y = ly;
    }
    if (lw != placed_.w || lh != placed_.h) {
      zwlr_layer_surface_v1_set_size(layer_, static_cast<std::uint32_t>(lw), static_cast<std::uint32_t>(lh));
      if (viewport_) wp_viewport_set_destination(viewport_, lw, lh);
      placed_.w = lw;
      placed_.h = lh;
    }
    if (!configured_) {
      wl_surface_commit(surface_);  // the first commit has no buffer; wait for configure
      wl_display_roundtrip(display_);
      if (!configured_) return;
    }
    ShmBuffer* buf = free_buffer(surface.width(), surface.height());
    if (!buf) return;  // the compositor still holds every buffer: drop this frame
    surface.to_argb32(std::span<std::uint32_t>(buf->pixels, static_cast<size_t>(buf->width) * buf->height), opacity);
    if (!viewport_) wl_surface_set_buffer_scale(surface_, std::max(1, static_cast<int>(std::lround(w.scale))));
    wl_surface_attach(surface_, buf->buffer, 0, 0);
    wl_surface_damage_buffer(surface_, 0, 0, buf->width, buf->height);
    wl_surface_commit(surface_);
    buf->busy = true;
    shown_id_ = target.id;
    shown_strip_ = target.strip;
    wl_display_flush(display_);
  }

  /// A strip (device pixels, global) as layer-surface margins and size (logical pixels,
  /// relative to the window's output).
  static Rect logical_placement(const Rect& strip, const ReportedWindow& w) {
    return logical_rect(strip, w.scale, w.output_geometry.x, w.output_geometry.y);
  }

  /**
   * Called as soon as the script reports: when the window on screen only moved, move the
   * surface now with the frame it already shows, instead of on the next frame tick. A move
   * then trails the window by about one compositor frame rather than a tick plus a frame.
   * Other changes (size, another window) wait for the tick, which renders anew.
   */
  void follow_move() {
    if (!report_ || !layer_ || !configured_ || shown_id_ == 0) return;
    if (report_window_id(report_->id) != shown_id_ || report_->output != surface_output_) return;
    const auto t = target_for(*report_);
    if (!t || t->strip.w != shown_strip_.w || t->strip.h != shown_strip_.h || t->strip == shown_strip_) return;
    const Rect l = logical_placement(t->strip, *report_);
    if (l.w != placed_.w || l.h != placed_.h) return;
    zwlr_layer_surface_v1_set_margin(layer_, l.y, 0, 0, l.x);
    placed_.x = l.x;
    placed_.y = l.y;
    shown_strip_ = t->strip;
    wl_surface_commit(surface_);  // no new buffer: the current frame, at the new place
    wl_display_flush(display_);
  }

  void hide() override {
    if (!surface_ || !display_) return;
    destroy_surface();
    wl_display_flush(display_);
  }

  [[nodiscard]] std::string focused_app_id() const override { return report_ ? report_->app : std::string(); }
  [[nodiscard]] float scale() const override { return report_ ? report_->scale : 1.0f; }

  [[nodiscard]] std::string status() const override {
    std::string s = "KWin (Wayland), layer-shell";
    s += viewport_ || viewporter_ ? ", viewporter" : "";
    s += ", script " + plugin_;
    if (!lost_.empty()) s += ", disconnected (" + lost_ + "), reconnecting";
    else if (!have_report_) s += ", no report from the script yet";
    return s;
  }

 private:
  static bool fail(std::string* error, const std::string& why) {
    if (error) *error = why;
    return false;
  }

  /// Connects to the session bus, the Wayland display and KWin's scripting, and waits a
  /// moment for the script's first report.
  bool connect_all(std::string* error) {
    // ---- D-Bus: CaptionFX's object the script calls ---------------------------------------
    if (sd_bus_open_user(&bus_) < 0) return fail(error, "cannot connect to the session bus");
    sd_bus_set_method_call_timeout(bus_, 2000000);
    service_ = "com.wheresjames.CaptionFX.p" + std::to_string(::getpid());
    plugin_ = "captionfx-" + std::to_string(::getpid());
    if (sd_bus_add_object_vtable(bus_, &slot_, kObjectPath, kInterface, kVtable, this) < 0 ||
        sd_bus_request_name(bus_, service_.c_str(), 0) < 0)
      return fail(error, "cannot register " + service_ + " on the session bus");

    // ---- Wayland: layer-shell ----------------------------------------------------
    buffers_.reserve(3);  // buffer listeners hold pointers into it
    display_ = wl_display_connect(nullptr);
    if (!display_) return fail(error, "cannot connect to the Wayland display (WAYLAND_DISPLAY)");
    registry_ = wl_display_get_registry(display_);
    wl_registry_add_listener(registry_, &kRegistryListener, this);
    wl_display_roundtrip(display_);
    wl_display_roundtrip(display_);  // output names
    if (!compositor_ || !shm_) return fail(error, "the compositor lacks wl_compositor or wl_shm");
    if (!layer_shell_) return fail(error, "the compositor does not offer wlr-layer-shell");

    // ---- KWin: load the script ---------------------------------------------------
    if (!load_script(error)) return false;

    epoll_event ev{};
    ev.events = EPOLLIN;
    ev.data.fd = wl_display_get_fd(display_);
    epoll_ctl(epoll_, EPOLL_CTL_ADD, ev.data.fd, &ev);
    ev.data.fd = sd_bus_get_fd(bus_);
    epoll_ctl(epoll_, EPOLL_CTL_ADD, ev.data.fd, &ev);

    // The script reports the current window as soon as it runs.
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (!have_report_ && bus_ && std::chrono::steady_clock::now() < until) {
      sd_bus_wait(bus_, 50000);
      pump();
    }
    return bus_ != nullptr;
  }

  /// Releases everything connect_all() made (any part of it), leaving the epoll set empty so
  /// a dead connection never keeps it readable.
  void disconnect_all() {
    destroy_surface();
    for (auto& b : buffers_) destroy_buffer(b);
    buffers_.clear();
    if (bus_ && script_loaded_) {
      sd_bus_error err = SD_BUS_ERROR_NULL;
      sd_bus_call_method(bus_, "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "unloadScript", &err, nullptr,
                         "s", plugin_.c_str());
      sd_bus_error_free(&err);
    }
    script_loaded_ = false;
    if (!script_path_.empty()) {
      std::error_code ec;
      std::filesystem::remove(script_path_, ec);
      script_path_.clear();
    }
    for (auto& o : outputs_)
      if (o.output) wl_output_destroy(o.output);
    outputs_.clear();
    if (viewporter_) wp_viewporter_destroy(viewporter_);
    if (layer_shell_) zwlr_layer_shell_v1_destroy(layer_shell_);
    if (shm_) wl_shm_destroy(shm_);
    if (compositor_) wl_compositor_destroy(compositor_);
    if (registry_) wl_registry_destroy(registry_);
    if (display_) {
      if (epoll_ >= 0) epoll_ctl(epoll_, EPOLL_CTL_DEL, wl_display_get_fd(display_), nullptr);
      wl_display_disconnect(display_);
    }
    viewporter_ = nullptr;
    layer_shell_ = nullptr;
    shm_ = nullptr;
    compositor_ = nullptr;
    registry_ = nullptr;
    display_ = nullptr;
    if (slot_) sd_bus_slot_unref(slot_);
    slot_ = nullptr;
    if (bus_) {
      if (epoll_ >= 0) epoll_ctl(epoll_, EPOLL_CTL_DEL, sd_bus_get_fd(bus_), nullptr);
      sd_bus_flush_close_unref(bus_);
    }
    bus_ = nullptr;
    report_.reset();
    have_report_ = false;
  }

  /// The compositor or the bus went away (KWin restarted): drop it all and try again
  /// every two seconds from update_target().
  void lost_connection(const char* what) {
    lost_ = what;
    disconnect_all();
    next_retry_ = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  }

  void reconnect() {
    const auto now = std::chrono::steady_clock::now();
    if (now < next_retry_) return;
    next_retry_ = now + std::chrono::seconds(2);
    std::string error;
    if (connect_all(&error)) {
      lost_.clear();
    } else {
      disconnect_all();
      lost_ = error;
    }
  }

  bool load_script(std::string* error) {
    // The user's own runtime directory; without one, their cache directory (as GLib does),
    // never a shared /tmp where another user could plant a link at this predictable name.
    std::filesystem::path dir;
    if (const char* runtime = std::getenv("XDG_RUNTIME_DIR"); runtime && *runtime) {
      dir = runtime;
    } else if (const char* cache = std::getenv("XDG_CACHE_HOME"); cache && *cache) {
      dir = cache;
    } else if (const char* home = std::getenv("HOME"); home && *home) {
      dir = std::filesystem::path(home) / ".cache";
    } else {
      return fail(error, "neither XDG_RUNTIME_DIR nor HOME is set");
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    script_path_ = (dir / (plugin_ + ".js")).string();
    {
      std::ofstream out(script_path_, std::ios::trunc);
      out << replace_all(kScript, "@SERVICE@", service_);
      if (!out) return fail(error, "cannot write " + script_path_);
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message* reply = nullptr;
    // A copy left by a crashed instance with the same pid would block the name.
    sd_bus_call_method(bus_, "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "unloadScript", &err, nullptr, "s",
                       plugin_.c_str());
    sd_bus_error_free(&err);
    err = SD_BUS_ERROR_NULL;
    if (sd_bus_call_method(bus_, "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "loadScript", &err, &reply,
                           "ss", script_path_.c_str(), plugin_.c_str()) < 0) {
      const std::string why = err.message ? err.message : "no answer";
      sd_bus_error_free(&err);
      return fail(error, "KWin scripting is not available over D-Bus (" + why + ")");
    }
    std::int32_t id = -1;
    sd_bus_message_read(reply, "i", &id);
    sd_bus_message_unref(reply);
    if (id < 0) return fail(error, "KWin refused to load the script " + script_path_);
    script_loaded_ = true;
    const std::string path = "/Scripting/Script" + std::to_string(id);
    err = SD_BUS_ERROR_NULL;
    if (sd_bus_call_method(bus_, "org.kde.KWin", path.c_str(), "org.kde.kwin.Script", "run", &err, nullptr, "") < 0) {
      const std::string why = err.message ? err.message : "no answer";
      sd_bus_error_free(&err);
      return fail(error, "KWin did not run the script (" + why + ")");
    }
    return true;
  }

  void pump() {
    if (bus_) {
      int r = 0;
      while ((r = sd_bus_process(bus_, nullptr)) > 0) {
      }
      if (r < 0) return lost_connection("session bus");
    }
    if (!display_) return;
    // A connection with an error never empties its queue: stop rather than loop forever.
    while (wl_display_prepare_read(display_) != 0)
      if (wl_display_dispatch_pending(display_) < 0) return lost_connection("Wayland display");
    wl_display_flush(display_);
    pollfd p{wl_display_get_fd(display_), POLLIN, 0};
    if (::poll(&p, 1, 0) > 0) {
      if (wl_display_read_events(display_) < 0 || (p.revents & (POLLHUP | POLLERR)))
        return lost_connection("Wayland display");
    } else {
      wl_display_cancel_read(display_);
    }
    if (wl_display_dispatch_pending(display_) < 0 || wl_display_get_error(display_))
      return lost_connection("Wayland display");
  }

  void on_report(const char* text) {
    have_report_ = true;
    report_ = parse_window_report(text ? text : "");
    follow_move();
  }

  const FrameDecor& frame_decor(const ReportedWindow& w) {
    const auto now = std::chrono::steady_clock::now();
    if (!decor_ || now - decor_checked_ > std::chrono::seconds(2) || decor_scale_ != w.scale ||
        decor_desktops_ != w.desktops) {
      decor_ = load_kwin_frame_decor(w.scale, w.desktops);
      decor_checked_ = now;
      decor_scale_ = w.scale;
      decor_desktops_ = w.desktops;
    }
    return *decor_;
  }

  // ---- surface ------------------------------------------------------------------

  bool create_surface(const std::string& output_name) {
    wl_output* output = nullptr;
    for (const auto& o : outputs_)
      if (o.name == output_name) output = o.output;
    surface_ = wl_compositor_create_surface(compositor_);
    if (!surface_) return false;
    wl_region* empty = wl_compositor_create_region(compositor_);
    wl_surface_set_input_region(surface_, empty);  // clicks go through
    wl_region_destroy(empty);
    if (viewporter_) viewport_ = wp_viewporter_get_viewport(viewporter_, surface_);
    layer_ = zwlr_layer_shell_v1_get_layer_surface(layer_shell_, surface_, output, ZWLR_LAYER_SHELL_V1_LAYER_TOP,
                                                   "captionfx");
    zwlr_layer_surface_v1_add_listener(layer_, &kLayerListener, this);
    zwlr_layer_surface_v1_set_anchor(layer_, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
    zwlr_layer_surface_v1_set_exclusive_zone(layer_, -1);  // margins from the output's edge, ignoring panels
    zwlr_layer_surface_v1_set_keyboard_interactivity(layer_, 0);
    surface_output_ = output_name;
    configured_ = false;
    placed_ = {-1, -1, -1, -1};
    return true;
  }

  void destroy_surface() {
    if (layer_) zwlr_layer_surface_v1_destroy(layer_);
    if (viewport_) wp_viewport_destroy(viewport_);
    if (surface_) wl_surface_destroy(surface_);
    layer_ = nullptr;
    viewport_ = nullptr;
    surface_ = nullptr;
    configured_ = false;
    surface_output_.clear();
    shown_id_ = 0;
  }

  ShmBuffer* free_buffer(int w, int h) {
    for (auto& b : buffers_)
      if (!b.busy && b.buffer && b.width == w && b.height == h) return &b;
    // Replace a free buffer of another size, or add one (at most three in flight).
    ShmBuffer* slot = nullptr;
    for (auto& b : buffers_)
      if (!b.busy) slot = &b;
    if (!slot) {
      if (buffers_.size() >= 3) return nullptr;
      buffers_.emplace_back();
      slot = &buffers_.back();
    }
    destroy_buffer(*slot);
    const int stride = w * 4;
    const size_t bytes = static_cast<size_t>(stride) * h;
    const int fd = memfd_create("captionfx", MFD_CLOEXEC);
    if (fd < 0) return nullptr;
    if (ftruncate(fd, static_cast<off_t>(bytes)) < 0) {
      ::close(fd);
      return nullptr;
    }
    void* data = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) {
      ::close(fd);
      return nullptr;
    }
    wl_shm_pool* pool = wl_shm_create_pool(shm_, fd, static_cast<std::int32_t>(bytes));
    slot->buffer = wl_shm_pool_create_buffer(pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);  // premultiplied
    wl_shm_pool_destroy(pool);
    ::close(fd);
    slot->pixels = static_cast<std::uint32_t*>(data);
    slot->bytes = bytes;
    slot->width = w;
    slot->height = h;
    slot->busy = false;
    wl_buffer_add_listener(slot->buffer, &kBufferListener, slot);
    return slot;
  }

  static void destroy_buffer(ShmBuffer& b) {
    if (b.buffer) wl_buffer_destroy(b.buffer);
    if (b.pixels) munmap(b.pixels, b.bytes);
    b = {};
  }

  // ---- listeners ----------------------------------------------------------------

  static int on_update(sd_bus_message* m, void* self, sd_bus_error*) {
    const char* text = nullptr;
    if (sd_bus_message_read(m, "s", &text) < 0) return -EINVAL;
    static_cast<KwinOverlay*>(self)->on_report(text);
    return sd_bus_reply_method_return(m, "");
  }

  static void on_global(void* self, wl_registry* reg, std::uint32_t name, const char* iface, std::uint32_t version) {
    auto* o = static_cast<KwinOverlay*>(self);
    const std::string_view i = iface;
    if (i == wl_compositor_interface.name) {
      o->compositor_ = static_cast<wl_compositor*>(wl_registry_bind(reg, name, &wl_compositor_interface, std::min(version, 4u)));
    } else if (i == wl_shm_interface.name) {
      o->shm_ = static_cast<wl_shm*>(wl_registry_bind(reg, name, &wl_shm_interface, 1));
    } else if (i == zwlr_layer_shell_v1_interface.name) {
      o->layer_shell_ = static_cast<zwlr_layer_shell_v1*>(
          wl_registry_bind(reg, name, &zwlr_layer_shell_v1_interface, std::min(version, 4u)));
    } else if (i == wp_viewporter_interface.name) {
      o->viewporter_ = static_cast<wp_viewporter*>(wl_registry_bind(reg, name, &wp_viewporter_interface, 1));
    } else if (i == wl_output_interface.name && version >= 4) {
      Output out;
      out.global = name;
      out.output = static_cast<wl_output*>(wl_registry_bind(reg, name, &wl_output_interface, 4));
      o->outputs_.push_back(out);
      wl_output_add_listener(out.output, &kOutputListener, o);
    }
  }
  static void on_global_remove(void* self, wl_registry*, std::uint32_t name) {
    auto* o = static_cast<KwinOverlay*>(self);
    for (auto it = o->outputs_.begin(); it != o->outputs_.end(); ++it)
      if (it->global == name) {
        wl_output_destroy(it->output);
        o->outputs_.erase(it);
        o->destroy_surface();  // it may have been on that output
        break;
      }
  }
  static void on_output_name(void* self, wl_output* output, const char* name) {
    for (auto& o : static_cast<KwinOverlay*>(self)->outputs_)
      if (o.output == output) o.name = name;
  }
  static void on_configure(void* self, zwlr_layer_surface_v1* layer, std::uint32_t serial, std::uint32_t, std::uint32_t) {
    zwlr_layer_surface_v1_ack_configure(layer, serial);
    static_cast<KwinOverlay*>(self)->configured_ = true;
  }
  static void on_closed(void* self, zwlr_layer_surface_v1*) {
    static_cast<KwinOverlay*>(self)->destroy_surface();  // recreated on the next frame
  }
  static void on_release(void* buffer, wl_buffer*) { static_cast<ShmBuffer*>(buffer)->busy = false; }

  static constexpr sd_bus_vtable kVtable[] = {
      SD_BUS_VTABLE_START(0),
      SD_BUS_METHOD("Update", "s", "", on_update, SD_BUS_VTABLE_UNPRIVILEGED),
      SD_BUS_VTABLE_END,
  };
  static constexpr wl_registry_listener kRegistryListener = {on_global, on_global_remove};
  static constexpr wl_output_listener kOutputListener = {
      [](void*, wl_output*, std::int32_t, std::int32_t, std::int32_t, std::int32_t, std::int32_t, const char*,
         const char*, std::int32_t) {},
      [](void*, wl_output*, std::uint32_t, std::int32_t, std::int32_t, std::int32_t) {},
      [](void*, wl_output*) {},
      [](void*, wl_output*, std::int32_t) {},
      on_output_name,
      [](void*, wl_output*, const char*) {},
  };
  static constexpr zwlr_layer_surface_v1_listener kLayerListener = {on_configure, on_closed};
  static constexpr wl_buffer_listener kBufferListener = {on_release};

  // D-Bus
  sd_bus* bus_ = nullptr;
  sd_bus_slot* slot_ = nullptr;
  std::string service_;
  std::string plugin_;
  std::string script_path_;
  bool script_loaded_ = false;
  bool have_report_ = false;
  std::optional<ReportedWindow> report_;

  // Wayland
  wl_display* display_ = nullptr;
  wl_registry* registry_ = nullptr;
  wl_compositor* compositor_ = nullptr;
  wl_shm* shm_ = nullptr;
  zwlr_layer_shell_v1* layer_shell_ = nullptr;
  wp_viewporter* viewporter_ = nullptr;
  std::vector<Output> outputs_;
  wl_surface* surface_ = nullptr;
  zwlr_layer_surface_v1* layer_ = nullptr;
  wp_viewport* viewport_ = nullptr;
  std::string surface_output_;
  bool configured_ = false;
  Rect placed_{-1, -1, -1, -1};
  std::uint64_t shown_id_ = 0;  ///< The window the surface shows (0: none).
  Rect shown_strip_;            ///< Its strip as last placed.
  std::vector<ShmBuffer> buffers_;  // never reallocated beyond 3, so listener pointers stay valid
  int epoll_ = -1;
  std::string lost_;  ///< Why the connection was lost (empty while connected).
  std::chrono::steady_clock::time_point next_retry_{};

  OverlayPolicy policy_;
  std::optional<FrameDecor> decor_;
  std::chrono::steady_clock::time_point decor_checked_{};
  float decor_scale_ = 0.0f;
  int decor_desktops_ = 0;
};

}  // namespace

std::unique_ptr<OverlayBackend> make_kwin_overlay(std::string* error) {
  auto overlay = std::make_unique<KwinOverlay>();
  if (!overlay->open(error)) return nullptr;
  return overlay;
}

}  // namespace captionfx
