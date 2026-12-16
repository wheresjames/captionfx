// GNOME on Wayland. Clients cannot see other windows or draw over them there, so
// CaptionFX's GNOME Shell extension (resources/gnome-shell/) does that part: it reports the
// focused window and shows the frames this process renders in an actor right above it,
// which the shell moves together with the window. They talk over a Unix socket the
// extension listens on; the frames themselves go through a shared-memory file passed once
// at connect (protocol: see the extension's header comment).

#include "backends.hpp"
#include "reported_target.hpp"

#include <captionfx/protocol.hpp>

#include <captionfx/version.hpp>

#include <systemd/sd-bus.h>

#include <poll.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace captionfx {
namespace {

constexpr const char* kUuid = "captionfx@wheresjames.com";
constexpr const char* kSocketName = "captionfx-shell.sock";
constexpr int kSlots = 3;
// Room for any title strip: 8192 x 256 device pixels per slot (one shared file each). The
// files are sparse, so only the pages frames actually use take memory.
constexpr size_t kSlotBytes = size_t{8192} * 256 * 4;
// After that, the desktop widget's frame (protocol: "widget"): up to 16384 x 512 device px.
constexpr size_t kWidgetOffset = kSlotBytes;
constexpr size_t kWidgetBytes = size_t{16384} * 512 * 4;
constexpr size_t kFileBytes = kWidgetOffset + kWidgetBytes;

/// Where the extension listens: GLib.get_user_runtime_dir(), which falls back to the user's
/// cache directory (never a shared /tmp) when XDG_RUNTIME_DIR is unset.
std::string socket_path() {
  std::string dir;
  if (const char* runtime = std::getenv("XDG_RUNTIME_DIR"); runtime && *runtime) dir = runtime;
  else if (const char* cache = std::getenv("XDG_CACHE_HOME"); cache && *cache) dir = cache;
  else if (const char* home = std::getenv("HOME"); home && *home) dir = std::string(home) + "/.cache";
  else return {};
  return dir + "/" + kSocketName;
}

class GnomeOverlay final : public OverlayBackend {
 public:
  ~GnomeOverlay() override {
    disconnect();
    for (int i = 0; i < kSlots; ++i) {
      if (pixels_[static_cast<size_t>(i)]) munmap(pixels_[static_cast<size_t>(i)], kFileBytes);
      if (memfd_[static_cast<size_t>(i)] >= 0) ::close(memfd_[static_cast<size_t>(i)]);
    }
    if (epoll_ >= 0) ::close(epoll_);
  }

  bool open(std::string* error) {
    for (int i = 0; i < kSlots; ++i) {
      int& fd = memfd_[static_cast<size_t>(i)];
      fd = memfd_create("captionfx-frame", MFD_CLOEXEC);
      if (fd < 0 || ftruncate(fd, static_cast<off_t>(kFileBytes)) < 0)
        return fail(error, "cannot create the shared frame buffers");
      void* p = mmap(nullptr, kFileBytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
      if (p == MAP_FAILED) return fail(error, "cannot map the shared frame buffers");
      pixels_[static_cast<size_t>(i)] = static_cast<std::uint8_t*>(p);
    }
    // The app polls this; it stays the same across reconnects (the socket inside changes).
    epoll_ = epoll_create1(EPOLL_CLOEXEC);
    if (epoll_ < 0) return fail(error, "epoll_create1 failed");

    if (!connect_to_shell()) {
      // Not running: enable it (GNOME loads extensions at login, so this works when it
      // was installed before this session started), then try again.
      const std::string why = enable_extension();
      for (int i = 0; i < 20 && !connect_to_shell(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
      if (fd_ < 0) {
        return fail(error, "the GNOME Shell extension " + std::string(kUuid) + " is not running" +
                               (why.empty() ? "" : " (" + why + ")") +
                               "; if it was just installed, log out and in once");
      }
    }
    // The extension reports the focused window right after hello.
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (!have_report_ && fd_ >= 0 && std::chrono::steady_clock::now() < until) {
      pollfd pfd{fd_, POLLIN, 0};
      ::poll(&pfd, 1, 50);
      process_events();
    }
    return true;
  }

  [[nodiscard]] int event_fd() const override { return epoll_; }

  void process_events() override {
    if (fd_ < 0) return;
    char buf[8192];
    for (;;) {
      const ssize_t n = ::recv(fd_, buf, sizeof buf, MSG_DONTWAIT);
      if (n > 0) {
        for (const ShellMessage& m : messages_.feed(std::string_view(buf, static_cast<size_t>(n)))) handle(m);
        if (fd_ < 0) break;  // handle() may have disconnected
        continue;
      }
      if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) disconnect();
      break;
    }
  }

  void set_policy(const OverlayPolicy& policy) override { policy_ = policy; }

  std::optional<TargetInfo> update_target() override {
    if (fd_ < 0) reconnect();
    process_events();
    if (!report_) return std::nullopt;
    return reported_target(*report_, policy_, decor(*report_));
  }

  void present(const Surface& surface, const TargetInfo& target, float opacity) override {
    if (fd_ < 0 || !report_) return;
    const int w = surface.width(), h = surface.height();
    const size_t stride = static_cast<size_t>(w) * 4;
    if (w <= 0 || h <= 0 || stride * static_cast<size_t>(h) > kSlotBytes) return hide();
    int slot = -1;
    for (int i = 0; i < kSlots; ++i)
      if (!busy_[static_cast<size_t>(i)]) slot = i;
    if (slot < 0) return;  // the shell has not taken the earlier frames yet: drop this one
    auto* px = reinterpret_cast<std::uint32_t*>(pixels_[static_cast<size_t>(slot)]);
    surface.to_argb32(std::span<std::uint32_t>(px, static_cast<size_t>(w) * h), opacity);
    // The strip relative to the window's frame (logical): the shell keeps it there as the
    // window moves, so a move never waits for the next frame from here.
    const ReportedWindow& rw = *report_;
    const Rect l = logical_rect(target.strip, rw.scale, rw.frame.x, rw.frame.y);
    busy_[static_cast<size_t>(slot)] = true;
    shown_ = true;
    send("frame " + std::to_string(slot) + " " + std::to_string(w) + " " + std::to_string(h) + " " +
         std::to_string(stride) + " " + rw.id + " " + std::to_string(l.x) + " " + std::to_string(l.y) + " " +
         std::to_string(l.w) + " " + std::to_string(l.h));
  }

  void hide() override {
    if (!shown_) return;
    shown_ = false;
    send("hide");
  }

  [[nodiscard]] std::string focused_app_id() const override { return report_ ? report_->app : std::string(); }
  [[nodiscard]] float scale() const override { return report_ ? report_->scale : 1.0f; }

  [[nodiscard]] std::string status() const override {
    std::string s = "GNOME Shell (Wayland), extension " + std::string(kUuid);
    if (fd_ < 0) s += ", not connected";
    else if (!have_report_) s += ", no report from the extension yet";
    return s;
  }

  [[nodiscard]] bool provides_menu() const override { return true; }

  std::vector<std::string> take_commands() override {
    std::vector<std::string> out(commands_.begin(), commands_.end());
    commands_.clear();
    return out;
  }

  [[nodiscard]] bool hosts_widget() const override { return fd_ >= 0 && caps_widget_; }

  void present_widget(std::span<const std::uint32_t> pixels, int width, int height, int stride_px,
                      const ShellWidgetPlace& place) override {
    if (!hosts_widget() || width <= 0 || height <= 0 || stride_px < width) return;
    const size_t stride = static_cast<size_t>(stride_px) * 4;
    if (stride * static_cast<size_t>(height) > kWidgetBytes ||
        pixels.size() < static_cast<size_t>(stride_px) * static_cast<size_t>(height - 1) + static_cast<size_t>(width))
      return;
    int slot = -1;
    for (int i = 0; i < kSlots; ++i)
      if (!widget_busy_[static_cast<size_t>(i)]) slot = i;
    if (slot < 0) return;  // the shell has not taken the earlier frames yet
    std::memcpy(pixels_[static_cast<size_t>(slot)] + kWidgetOffset, pixels.data(),
                std::min(pixels.size() * 4, stride * static_cast<size_t>(height)));
    widget_busy_[static_cast<size_t>(slot)] = true;
    widget_shown_ = true;
    const Rect& r = place.rect;
    send("widget " + std::to_string(slot) + " " + std::to_string(width) + " " + std::to_string(height) + " " +
         std::to_string(stride) + " " + std::to_string(r.x) + " " + std::to_string(r.y) + " " + std::to_string(r.w) +
         " " + std::to_string(r.h) + " " + std::string(to_string(place.dock)) + " " + (place.reserve_space ? "1" : "0") +
         " " + (place.on_top ? "1" : "0") + " " + (place.click_through ? "1" : "0") + " " +
         (place.hide_fullscreen ? "1" : "0"));
  }

  void hide_widget() override {
    if (!widget_shown_) return;
    widget_shown_ = false;
    send("widget-hide");
  }

  [[nodiscard]] std::optional<Rect> widget_rect() const override { return widget_rect_; }

  void show_enabled(bool on) override {
    enabled_ = on;
    send(on ? "enabled 1" : "enabled 0");
  }

 private:
  static bool fail(std::string* error, const std::string& why) {
    if (error) *error = why;
    return false;
  }

  bool connect_to_shell() {
    const std::string path = socket_path();
    if (path.empty()) return false;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (path.size() >= sizeof addr.sun_path) return false;
    std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) < 0) {
      ::close(fd);
      return false;
    }
    // First messages: the frame slots' files, each with one byte of data.
    for (const int memfd : memfd_) {
      char byte = 'F';
      iovec iov{&byte, 1};
      alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))] = {};
      msghdr msg{};
      msg.msg_iov = &iov;
      msg.msg_iovlen = 1;
      msg.msg_control = control;
      msg.msg_controllen = sizeof control;
      cmsghdr* cm = CMSG_FIRSTHDR(&msg);
      cm->cmsg_level = SOL_SOCKET;
      cm->cmsg_type = SCM_RIGHTS;
      cm->cmsg_len = CMSG_LEN(sizeof(int));
      std::memcpy(CMSG_DATA(cm), &memfd, sizeof(int));
      if (::sendmsg(fd, &msg, MSG_NOSIGNAL) != 1) {
        ::close(fd);
        return false;
      }
    }
    fd_ = fd;
    epoll_event ev{};
    ev.events = EPOLLIN;
    ev.data.fd = fd_;
    epoll_ctl(epoll_, EPOLL_CTL_ADD, fd_, &ev);
    messages_.reset();
    busy_.fill(false);
    widget_busy_.fill(false);
    shown_ = false;
    widget_shown_ = false;
    send(std::string("hello ") + CAPTIONFX_VERSION_STRING);
    send(enabled_ ? "enabled 1" : "enabled 0");
    return true;
  }

  void disconnect() {
    if (fd_ >= 0) {
      if (epoll_ >= 0) epoll_ctl(epoll_, EPOLL_CTL_DEL, fd_, nullptr);
      ::close(fd_);
    }
    fd_ = -1;
    messages_.reset();  // a report cut off by the disconnect must not swallow the next one
    report_.reset();
    have_report_ = false;
    shown_ = false;
    caps_widget_ = false;  // whatever reconnects may be an older extension
    widget_shown_ = false;
    widget_rect_.reset();
  }

  void reconnect() {
    const auto now = std::chrono::steady_clock::now();
    if (now < next_retry_) return;
    next_retry_ = now + std::chrono::seconds(2);  // e.g. after the shell restarted the extension
    connect_to_shell();
  }

  /// Asks GNOME Shell to enable the extension; the error text if that failed.
  static std::string enable_extension() {
    sd_bus* bus = nullptr;
    if (sd_bus_open_user(&bus) < 0) return "no session bus";
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message* reply = nullptr;
    std::string why;
    if (sd_bus_call_method(bus, "org.gnome.Shell.Extensions", "/org/gnome/Shell/Extensions",
                           "org.gnome.Shell.Extensions", "EnableExtension", &err, &reply, "s", kUuid) < 0) {
      why = err.message ? err.message : "GNOME Shell did not answer";
    } else {
      int ok = 0;
      sd_bus_message_read(reply, "b", &ok);
      if (!ok) why = "GNOME Shell does not know it yet";
    }
    sd_bus_message_unref(reply);
    sd_bus_error_free(&err);
    sd_bus_flush_close_unref(bus);
    return why;
  }

  void send(const std::string& line) {
    if (fd_ < 0) return;
    const std::string data = line + "\n";
    size_t sent = 0;
    while (sent < data.size()) {
      const ssize_t n = ::send(fd_, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
      if (n > 0) {
        sent += static_cast<size_t>(n);
      } else if (n < 0 && errno == EINTR) {
        continue;
      } else {
        disconnect();
        return;
      }
    }
  }

  void handle(const ShellMessage& m) {
    const auto slot = static_cast<size_t>(m.slot);
    switch (m.kind) {
      case ShellMessage::Kind::Report:
        have_report_ = true;
        report_ = parse_window_report(m.text);
        break;
      case ShellMessage::Kind::Done:
        if (m.slot < kSlots) busy_[slot] = false;
        break;
      case ShellMessage::Kind::WidgetDone:
        if (m.slot < kSlots) widget_busy_[slot] = false;
        break;
      case ShellMessage::Kind::WidgetRect: widget_rect_ = m.rect; break;
      // What this extension can do (an older one says nothing). CAPTIONFX_SHELL_WIDGET=0
      // ignores the widget, as with an older extension (for testing that fallback).
      case ShellMessage::Kind::Caps: {
        const char* env = std::getenv("CAPTIONFX_SHELL_WIDGET");
        caps_widget_ = has_cap(m.text, "widget") && !(env && std::string_view(env) == "0");
        break;
      }
      case ShellMessage::Kind::Command: commands_.push_back(m.text); break;
    }
  }

  const FrameDecor& decor(const ReportedWindow& w) {
    const std::string key = w.button_layout + '|' + w.titlebar_font + '|' + w.color_scheme + '|' +
                            std::to_string(w.scale) + '|' + std::to_string(w.shell_version);
    if (!decor_ || key != decor_key_) {
      decor_ = mutter_frame_decor(w.button_layout, w.titlebar_font, w.scale);
      decor_->bar_color = adwaita_titlebar_color(w.color_scheme, w.shell_version);
      decor_->corner_radius = mutter_corner_radius(w.shell_version);
      decor_->style.color = w.color_scheme == "prefer-dark" ? Rgb{1.0f, 1.0f, 1.0f} : Rgb{0.18f, 0.19f, 0.20f};
      decor_->text_color_from_bar = false;
      decor_key_ = key;
    }
    return *decor_;
  }

  std::array<int, kSlots> memfd_{-1, -1, -1};
  std::array<std::uint8_t*, kSlots> pixels_{};
  int epoll_ = -1;
  int fd_ = -1;
  ShellMessages messages_;
  bool have_report_ = false;
  std::optional<ReportedWindow> report_;
  std::array<bool, kSlots> busy_{};
  bool shown_ = false;
  bool caps_widget_ = false;  ///< The extension draws the desktop widget ("caps widget").
  std::array<bool, kSlots> widget_busy_{};
  bool widget_shown_ = false;
  std::optional<Rect> widget_rect_;
  bool enabled_ = true;
  std::deque<std::string> commands_;
  std::chrono::steady_clock::time_point next_retry_{};
  OverlayPolicy policy_;
  std::optional<FrameDecor> decor_;
  std::string decor_key_;
};

}  // namespace

std::unique_ptr<OverlayBackend> make_gnome_overlay(std::string* error) {
  auto overlay = std::make_unique<GnomeOverlay>();
  if (!overlay->open(error)) return nullptr;
  return overlay;
}

}  // namespace captionfx
