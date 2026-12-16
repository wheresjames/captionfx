// Windows overlay: a layered, click-through, never-activated window kept directly above
// the foreground window's title bar (docs/captionfx.md §9).
//
// Geometry comes from DWM: the visible frame (DWMWA_EXTENDED_FRAME_BOUNDS) above the client
// area is the title bar, DWMWA_CAPTION_BUTTON_BOUNDS gives the caption buttons, and the
// window icon sits at the left. The title font is the system caption font, the bar's colour
// is sampled from the window's own rendering (PrintWindow with PW_RENDERFULLCONTENT returns
// the DWM-drawn caption, never the overlay on top of it). Frames are pushed with
// UpdateLayeredWindow as premultiplied BGRA, which is what Surface::to_argb32 writes.
//
// Focus and geometry are read every frame (a handful of cheap calls). Moves don't wait for
// the next frame: a WinEvent hook for location changes moves the overlay with its window as
// soon as Windows reports the move, keeping the frame already shown (a resize waits for the
// next frame, which renders at the new size).

#include "backends.hpp"

#include <windows.h>

#include <dwmapi.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace captionfx {
namespace {

constexpr const wchar_t* kClassName = L"CaptionFX.Overlay";

std::string narrow(std::wstring_view s) {
  if (s.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
  std::string out(static_cast<size_t>(std::max(0, n)), '\0');
  if (n > 0) WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
  return out;
}

Rect to_rect(const RECT& r) { return {r.left, r.top, r.right - r.left, r.bottom - r.top}; }

/// Windows 11 (build 22000 on) rounds window corners; Windows 10 does not.
bool rounded_corners_os() {
  using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
  static const bool win11 = [] {
    OSVERSIONINFOW v{};
    v.dwOSVersionInfoSize = sizeof(v);
    if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll"))
      if (auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"))) fn(&v);
    return v.dwBuildNumber >= 22000;
  }();
  return win11;
}

/// Windows that are part of the shell, never decorated: the desktop, the taskbars, the
/// Start menu and task switcher hosts.
bool shell_window(HWND hwnd) {
  wchar_t cls[64] = {};
  GetClassNameW(hwnd, cls, 64);
  static constexpr std::array<std::wstring_view, 10> kShell = {
      L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"Windows.UI.Core.CoreWindow",
      L"XamlExplorerHostIslandWindow", L"ForegroundStaging", L"MultitaskingViewFrame", L"TaskListThumbnailWnd",
      L"NotifyIconOverflowWindow"};
  return std::find(kShell.begin(), kShell.end(), std::wstring_view(cls)) != kShell.end();
}

class Win32Overlay;
Win32Overlay* g_overlay = nullptr;  // the WinEvent callback's way back (one overlay per process)
void CALLBACK on_location_change(HWINEVENTHOOK, DWORD, HWND hwnd, LONG object, LONG child, DWORD, DWORD);

LRESULT CALLBACK overlay_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  // Never take focus or the mouse: clicks go to the window underneath.
  if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
  if (msg == WM_NCHITTEST) return HTTRANSPARENT;
  return DefWindowProcW(hwnd, msg, wp, lp);
}

class Win32Overlay final : public OverlayBackend {
 public:
  ~Win32Overlay() override {
    if (location_hook_) UnhookWinEvent(location_hook_);
    if (g_overlay == this) g_overlay = nullptr;
    if (hwnd_) DestroyWindow(hwnd_);
    if (bitmap_) DeleteObject(bitmap_);
    if (mem_dc_) DeleteDC(mem_dc_);
  }

  bool open(std::string* error) {
    // Device pixels everywhere (Qt already asks for this; the headless daemon needs it here).
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = overlay_proc;
    wc.hInstance = instance;
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);  // fails harmlessly when a previous overlay registered it
    // Layered + transparent: drawn with per-pixel alpha, invisible to the mouse. No
    // activation, no taskbar button.
    hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kClassName,
                            L"CaptionFX overlay", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance, nullptr);
    if (!hwnd_) {
      if (error) *error = "cannot create the overlay window (error " + std::to_string(GetLastError()) + ")";
      return false;
    }
    // DWM would draw a shadow and Windows 11 corners around a popup otherwise.
    const DWM_WINDOW_CORNER_PREFERENCE square = DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &square, sizeof(square));
    mem_dc_ = CreateCompatibleDC(nullptr);
    // Delivered through this thread's message loop (Qt's, or the headless loop's).
    g_overlay = this;
    location_hook_ = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr,
                                     on_location_change, 0, 0, WINEVENT_OUTOFCONTEXT);
    BOOL composition = FALSE;
    DwmIsCompositionEnabled(&composition);
    composition_ = composition != FALSE;
    return true;
  }

  [[nodiscard]] int event_fd() const override { return -1; }

  void process_events() override {
    MSG msg;
    while (PeekMessageW(&msg, hwnd_, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }

  void set_policy(const OverlayPolicy& policy) override { policy_ = policy; }

  std::optional<TargetInfo> update_target() override {
    focused_app_.clear();
    HWND fg = GetForegroundWindow();
    if (!fg || fg == hwnd_ || shell_window(fg)) return std::nullopt;
    target_ = fg;
    focused_app_ = app_id(fg);
    if (!IsWindowVisible(fg) || IsIconic(fg)) return std::nullopt;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(fg, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return std::nullopt;

    const UINT dpi = GetDpiForWindow(fg);
    scale_ = dpi ? static_cast<float>(dpi) / 96.0f : 1.0f;
    WindowFacts facts;
    if (!read_facts(fg, dpi, facts)) return std::nullopt;
    auto strip = compute_title_strip(facts, policy_, scale_);
    if (!strip) return std::nullopt;

    TargetInfo t;
    t.id = static_cast<unsigned long>(reinterpret_cast<std::uintptr_t>(fg));
    t.strip = *strip;
    t.scale = scale_;
    t.app_id = facts.app_id;
    t.title = window_title(fg);
    t.csd = facts.frame.top == 0;
    if (policy_.recreate_title_bar && facts.wm_title && *strip == *facts.wm_title) {
      t.title_style = caption_style(dpi, strip->h);
      t.title_area = title_holes_and_area(*strip, facts.buttons, static_cast<int>(std::lround(4 * scale_)), t.holes);
      refresh_bar_sample(fg, *facts.wm_title, t.title_area);
      t.bar_rows = bar_rows_;
      if (!bar_rows_.empty()) t.title_style->color = contrast_text_color(bar_rows_);
      // Windows 11 rounds the top corners of windows that are not maximized (8 px, or 4 px
      // when the app asks for small ones); Windows 10 does not.
      float radius = 0.0f;
      if (rounded_corners_os()) {
        DWM_WINDOW_CORNER_PREFERENCE pref = DWMWCP_DEFAULT;
        DwmGetWindowAttribute(fg, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref));
        radius = pref == DWMWCP_DONOTROUND ? 0.0f : pref == DWMWCP_ROUNDSMALL ? 4.0f : 8.0f;
      }
      t.corner_radius_left = t.corner_radius_right = title_corner_radius(policy_, radius, scale_, facts.maximized);
    }
    return t;
  }

  void present(const Surface& surface, const TargetInfo& target, float opacity) override {
    const int w = surface.width();
    const int h = surface.height();
    if (w <= 0 || h <= 0) return hide();
    if (!ensure_bitmap(w, h)) return;
    surface.to_argb32(std::span<std::uint32_t>(bits_, static_cast<size_t>(w) * h), opacity);

    POINT pos{target.strip.x, target.strip.y};
    SIZE size{w, h};
    POINT origin{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    HGDIOBJ old = SelectObject(mem_dc_, bitmap_);
    HWND hwnd = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(target.id));
    // Where the window was for this frame, so a move can carry the overlay along at once.
    if (!visible_frame(hwnd, presented_frame_)) presented_frame_ = {};
    presented_ = hwnd;
    presented_pos_ = pos;
    UpdateLayeredWindow(hwnd_, nullptr, &pos, &size, mem_dc_, &origin, 0, &blend, ULW_ALPHA);
    SelectObject(mem_dc_, old);
    restack(hwnd);
    if (!shown_) {
      ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
      shown_ = true;
    }
  }

  /// The target moved (WinEvent): move the overlay by as much, now. A resize, or a frame that
  /// cannot be read, waits for the next frame.
  void follow(HWND hwnd) {
    if (!shown_ || hwnd != presented_ || presented_frame_.right <= presented_frame_.left) return;
    RECT now{};
    if (!visible_frame(hwnd, now)) return;
    if (now.right - now.left != presented_frame_.right - presented_frame_.left ||
        now.bottom - now.top != presented_frame_.bottom - presented_frame_.top)
      return;
    const int dx = now.left - presented_frame_.left, dy = now.top - presented_frame_.top;
    if (!dx && !dy) return;
    presented_frame_ = now;
    presented_pos_.x += dx;
    presented_pos_.y += dy;
    SetWindowPos(hwnd_, nullptr, presented_pos_.x, presented_pos_.y, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
  }

  void hide() override {
    if (!shown_) return;
    ShowWindow(hwnd_, SW_HIDE);
    shown_ = false;
  }

  [[nodiscard]] std::string focused_app_id() const override { return focused_app_; }
  [[nodiscard]] float scale() const override { return scale_; }

  [[nodiscard]] std::string status() const override {
    std::string s = "Windows, layered window over the DWM frame";
    if (!composition_) s += ", desktop composition off: transparency unavailable";
    if (sampled_ && bar_rows_.empty()) s += ", title bar colour not readable" + (sample_note_.empty() ? "" : " (" + sample_note_ + ")");
    return s;
  }

 private:
  static bool visible_frame(HWND hwnd, RECT& r) {
    return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))) || GetWindowRect(hwnd, &r);
  }

  bool read_facts(HWND hwnd, UINT dpi, WindowFacts& f) {
    RECT window{}, frame{}, client{};
    if (!GetWindowRect(hwnd, &window)) return false;
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame)))) frame = window;
    if (!GetClientRect(hwnd, &client)) return false;
    POINT tl{client.left, client.top}, br{client.right, client.bottom};
    ClientToScreen(hwnd, &tl);
    ClientToScreen(hwnd, &br);
    f.client = {tl.x, tl.y, br.x - tl.x, br.y - tl.y};
    f.app_id = focused_app_;

    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    const LONG_PTR ex_style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    f.maximized = IsZoomed(hwnd) != FALSE;
    // The visible frame around the client area. Windows that draw their own title bar
    // (browsers, most UWP/WinUI apps) extend the client area to the top: no WM title bar.
    const bool caption = (style & WS_CAPTION) == WS_CAPTION;
    f.frame.top = caption ? std::max(0, static_cast<int>(tl.y - frame.top)) : 0;
    // (Left and right as far as the border, which the strip leaves alone: see below.)
    const int edge = IsZoomed(hwnd) ? 0 : std::max(1, static_cast<int>(std::lround(scale_)));
    f.frame.left = std::max(0, static_cast<int>(tl.x - frame.left) - edge);
    f.frame.right = std::max(0, static_cast<int>(frame.right - br.x) - edge);
    f.frame.bottom = std::max(0, static_cast<int>(frame.bottom - br.y));
    // Fullscreen: no caption, covering its monitor.
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!caption && GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi))
      f.fullscreen = frame.left <= mi.rcMonitor.left && frame.top <= mi.rcMonitor.top &&
                     frame.right >= mi.rcMonitor.right && frame.bottom >= mi.rcMonitor.bottom;
    if (f.frame.top <= 0) return true;

    // The title bar: the visible frame above the client area, down to the caption's bottom
    // (a menu bar between caption and client area belongs to the app, not the title bar).
    int title_h = f.frame.top;
    TITLEBARINFO tbi{};
    tbi.cbSize = sizeof(tbi);
    if (GetTitleBarInfo(hwnd, &tbi) && tbi.rcTitleBar.bottom > frame.top && tbi.rcTitleBar.bottom < tl.y)
      title_h = tbi.rcTitleBar.bottom - frame.top;
    // Inside the window's own 1 px border (DWM draws it within the visible frame; maximized
    // windows have none).
    const int border = f.maximized ? 0 : std::max(1, static_cast<int>(std::lround(scale_)));
    title_h -= border;
    f.frame.top = title_h;  // what compute_title_strip covers
    const Rect title{frame.left + border, frame.top + border, frame.right - frame.left - 2 * border, title_h};
    f.wm_title = title;
    // For the strip's placement, everything under the title bar counts as client area (a
    // menu bar too), so the plain overlay lands on the title bar as well.
    f.client.h = f.client.bottom() - title.bottom();
    f.client.y = title.bottom();
    // Caption buttons, relative to the window rectangle (which includes the invisible
    // resize borders).
    RECT buttons{};
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CAPTION_BUTTON_BOUNDS, &buttons, sizeof(buttons))) &&
        buttons.right > buttons.left) {
      Rect b{window.left + buttons.left, window.top + buttons.top, buttons.right - buttons.left,
             buttons.bottom - buttons.top};
      // Up to the title bar's edges: the buttons' own hover areas reach them.
      b.y = title.y;
      b.h = title.h;
      if (b.right() > title.right() - 2) b.w = title.right() - b.x;
      f.buttons.push_back(b);
    }
    // The window icon (system menu) at the left, where Windows draws it for captioned
    // windows that are not dialogs or tool windows.
    if ((style & WS_SYSMENU) && !(ex_style & (WS_EX_DLGMODALFRAME | WS_EX_TOOLWINDOW))) {
      const int icon = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
      const int lead = static_cast<int>(std::lround(10 * scale_));
      f.buttons.push_back({title.x, title.y, lead + icon + static_cast<int>(std::lround(2 * scale_)), title.h});
    }
    return true;
  }

  /// The system caption font (what Windows draws titles with), left-aligned.
  const TitleStyle& caption_style(UINT dpi, int title_height) {
    const auto now = std::chrono::steady_clock::now();
    if (style_ && style_dpi_ == dpi && now - style_checked_ < std::chrono::seconds(2)) return *style_;
    style_checked_ = now;
    style_dpi_ = dpi;
    TitleStyle s = default_title_style(title_height);
    NONCLIENTMETRICSW m{};
    m.cbSize = sizeof(m);
    if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(m), &m, 0, dpi)) {
      s.font_family = narrow(m.lfCaptionFont.lfFaceName);
      s.bold = m.lfCaptionFont.lfWeight >= FW_SEMIBOLD;
      if (m.lfCaptionFont.lfHeight != 0) s.size_px = static_cast<float>(std::abs(m.lfCaptionFont.lfHeight));
    }
    s.align = TitleAlign::Left;
    s.color = {0.0f, 0.0f, 0.0f};
    s.shadow = false;
    style_ = s;
    return *style_;
  }

  /**
   * The bar's colour per row (title_bar_rows), from the window's own rendering of its title
   * area between the icon and the buttons. Sampled a moment after the target or its size
   * changes (Windows repaints the caption as active first), then every few seconds to
   * follow theme changes; the previous sample stays in use meanwhile.
   */
  void refresh_bar_sample(HWND hwnd, const Rect& title, const Rect& area) {
    const auto now = std::chrono::steady_clock::now();
    if (hwnd != bar_window_ || title.w != bar_w_ || title.h != bar_h_) {
      bar_window_ = hwnd;
      bar_w_ = title.w;
      bar_h_ = title.h;
      bar_due_ = now + std::chrono::milliseconds(150);
    }
    if (now < bar_due_) return;
    bar_due_ = now + std::chrono::seconds(3);
    sampled_ = true;
    sample_note_.clear();

    RECT window{};
    if (!GetWindowRect(hwnd, &window)) return;
    const int ww = window.right - window.left, wh = window.bottom - window.top;
    if (ww <= 0 || wh <= 0 || area.w < 8) {
      sample_note_ = "no title area";
      return;
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = ww;
    bi.bmiHeader.biHeight = -wh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp && bits) {
      HGDIOBJ old = SelectObject(dc, bmp);
      if (!PrintWindow(hwnd, dc, PW_RENDERFULLCONTENT)) {
        sample_note_ = "PrintWindow failed";
      } else {
        GdiFlush();
        const int x0 = title.x + area.x - window.left, y0 = title.y - window.top;
        const int w = std::min(area.w, ww - x0), h = std::min(title.h, wh - y0);
        if (x0 >= 0 && y0 >= 0 && w >= 8 && h > 0) {
          std::vector<Rgb> pixels;
          pixels.reserve(static_cast<size_t>(w) * h);
          const auto* px = static_cast<const std::uint32_t*>(bits);
          for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
              const std::uint32_t p = px[static_cast<size_t>(y0 + y) * ww + x0 + x];
              pixels.push_back({((p >> 16) & 0xff) / 255.0f, ((p >> 8) & 0xff) / 255.0f, (p & 0xff) / 255.0f});
            }
          auto rows = title_bar_rows(pixels, w, h);
          // An all-black capture is a window that cannot print itself, not a black bar.
          const bool black = std::all_of(rows.begin(), rows.end(), [](const Rgb& c) { return c.r + c.g + c.b < 0.01f; });
          if (!black) bar_rows_ = std::move(rows);
          else sample_note_ = "black capture";
        } else {
          sample_note_ = "title area outside the capture";
        }
      }
      SelectObject(dc, old);
    }
    if (bmp) DeleteObject(bmp);
    DeleteDC(dc);
  }

  /// Directly above the target in the z-order: under whatever covers the target, over the
  /// target itself. Topmost targets get a topmost overlay.
  void restack(HWND target) {
    const bool topmost = (GetWindowLongPtrW(target, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    const bool we_topmost = (GetWindowLongPtrW(hwnd_, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    constexpr UINT kFlags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
    if (topmost != we_topmost) SetWindowPos(hwnd_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, kFlags);
    HWND above = GetWindow(target, GW_HWNDPREV);
    if (above == hwnd_) return;  // already there
    SetWindowPos(hwnd_, above ? above : (topmost ? HWND_TOPMOST : HWND_TOP), 0, 0, 0, 0, kFlags);
  }

  bool ensure_bitmap(int w, int h) {
    if (bitmap_ && w == bitmap_w_ && h == bitmap_h_) return true;
    if (bitmap_) DeleteObject(bitmap_);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;  // top-down, like the Surface
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    bitmap_ = CreateDIBSection(mem_dc_, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    bits_ = static_cast<std::uint32_t*>(bits);
    bitmap_w_ = bitmap_ ? w : 0;
    bitmap_h_ = bitmap_ ? h : 0;
    return bitmap_ != nullptr;
  }

  /// The program's name, like WM_CLASS on X11: "notepad" for notepad.exe (cached per window).
  std::string app_id(HWND hwnd) {
    // Cached per window and process: a handle Windows hands out again (to another program's
    // window) gets its own name, not the closed window's.
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (auto it = apps_.find(hwnd); it != apps_.end() && it->second.first == pid) return it->second.second;
    if (apps_.size() > 256) apps_.clear();
    std::string name;
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
      wchar_t path[MAX_PATH] = {};
      DWORD size = MAX_PATH;
      if (QueryFullProcessImageNameW(process, 0, path, &size)) {
        std::wstring_view p(path, size);
        if (const auto slash = p.find_last_of(L"\\/"); slash != std::wstring_view::npos) p.remove_prefix(slash + 1);
        if (p.size() > 4 && _wcsicmp(std::wstring(p.substr(p.size() - 4)).c_str(), L".exe") == 0)
          p.remove_suffix(4);
        name = narrow(p);
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      }
      CloseHandle(process);
    }
    apps_[hwnd] = {pid, name};
    return name;
  }

  static std::string window_title(HWND hwnd) {
    wchar_t buffer[512];
    const int n = GetWindowTextW(hwnd, buffer, 512);
    return n > 0 ? narrow(std::wstring_view(buffer, static_cast<size_t>(n))) : std::string();
  }

  HWND hwnd_ = nullptr;
  HWINEVENTHOOK location_hook_ = nullptr;
  HWND presented_ = nullptr;     ///< The window the shown frame belongs to.
  RECT presented_frame_{};       ///< Its visible frame when the frame was shown (or moved along).
  POINT presented_pos_{};        ///< The overlay's position then.
  HDC mem_dc_ = nullptr;
  HBITMAP bitmap_ = nullptr;
  std::uint32_t* bits_ = nullptr;
  int bitmap_w_ = 0;
  int bitmap_h_ = 0;
  bool shown_ = false;
  bool composition_ = true;

  OverlayPolicy policy_;
  HWND target_ = nullptr;
  float scale_ = 1.0f;
  std::string focused_app_;
  std::unordered_map<HWND, std::pair<DWORD, std::string>> apps_;  ///< Window -> (its process, app name).

  std::optional<TitleStyle> style_;
  UINT style_dpi_ = 0;
  std::chrono::steady_clock::time_point style_checked_{};

  HWND bar_window_ = nullptr;
  int bar_w_ = 0;
  int bar_h_ = 0;
  std::chrono::steady_clock::time_point bar_due_{};
  std::vector<Rgb> bar_rows_;
  bool sampled_ = false;
  std::string sample_note_;
};

void CALLBACK on_location_change(HWINEVENTHOOK, DWORD, HWND hwnd, LONG object, LONG child, DWORD, DWORD) {
  if (g_overlay && object == OBJID_WINDOW && child == CHILDID_SELF && hwnd) g_overlay->follow(hwnd);
}

}  // namespace

std::unique_ptr<OverlayBackend> make_win32_overlay(std::string* error) {
  auto overlay = std::make_unique<Win32Overlay>();
  if (!overlay->open(error)) return nullptr;
  return overlay;
}

}  // namespace captionfx
