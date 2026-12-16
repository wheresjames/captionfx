#include "desktop_widget.hpp"

#include "widget_mac.hpp"
#include "widget_win32.hpp"
#include "widget_x11.hpp"

#include <captionfx/geometry.hpp>
#include <captionfx/overlay.hpp>

#include <QCursor>
#include <QGuiApplication>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QSurfaceFormat>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>  // GET_X_LPARAM
#endif

#if CAPTIONFX_HAVE_LAYERSHELL
#include <LayerShellQt/Window>
#include <wayland-client.h>
#endif

namespace captionfx {
namespace {

constexpr int kMaxHeight = 400;       ///< As [widget] height allows.
constexpr int kResizeGrip = 8;        ///< Logical px at the right and bottom edges that resize.
constexpr qreal kCornerRadius = 8.0;  ///< A floating widget's rounded corners.

Rect to_device(const QRect& r, qreal dpr) {
  return {static_cast<int>(std::lround(r.x() * dpr)), static_cast<int>(std::lround(r.y() * dpr)),
          static_cast<int>(std::lround(r.width() * dpr)), static_cast<int>(std::lround(r.height() * dpr))};
}

QRect to_logical(const Rect& r, qreal dpr) {
  return QRect(static_cast<int>(std::lround(r.x / dpr)), static_cast<int>(std::lround(r.y / dpr)),
               static_cast<int>(std::lround(r.w / dpr)), static_cast<int>(std::lround(r.h / dpr)));
}

Rect to_rect(const QRect& r) { return {r.x(), r.y(), r.width(), r.height()}; }

}  // namespace

bool DesktopWidget::on_wayland() { return QGuiApplication::platformName().startsWith(QLatin1String("wayland")); }

bool DesktopWidget::can_place() const { return !on_wayland() || layer_shell() || hosted(); }

bool DesktopWidget::hosted() const {
  // Only where nothing better exists: on X11 and with layer-shell the widget's own window can be placed.
  return shell_ && on_wayland() && !layer_shell() && shell_->hosts_widget();
}

void DesktopWidget::placed_by_shell(const QRect& rect) {
  if (docked() || !settings_.enabled || !rect.isValid()) return;
  placed_ = rect;
  placed_by_user();
}

void DesktopWidget::present_hosted() {
  QScreen* screen = target_screen();
  const qreal dpr = screen ? screen->devicePixelRatio() : 1.0;
  const QSize device(std::max(1, static_cast<int>(std::lround(placed_.width() * dpr))),
                     std::max(1, static_cast<int>(std::lround(placed_.height() * dpr))));
  if (hosted_image_.size() != device) hosted_image_ = QImage(device, QImage::Format_ARGB32_Premultiplied);
  hosted_image_.fill(Qt::transparent);
  hosted_image_.setDevicePixelRatio(dpr);
  {
    QPainter p(&hosted_image_);
    paint_widget(p, QSizeF(device) / dpr);
  }
  ShellWidgetPlace place;
  place.rect = to_rect(placed_);
  place.dock = settings_.dock;
  place.reserve_space = settings_.reserve_space;
  place.on_top = settings_.always_on_top;
  place.click_through = settings_.click_through;
  place.hide_fullscreen = settings_.hide_fullscreen;
  // Format_ARGB32_Premultiplied: 0xAARRGGBB words, as the shell's frames are.
  const auto* bits = reinterpret_cast<const std::uint32_t*>(hosted_image_.constBits());
  shell_->present_widget(std::span<const std::uint32_t>(bits, static_cast<size_t>(hosted_image_.sizeInBytes()) / 4),
                         hosted_image_.width(), hosted_image_.height(), static_cast<int>(hosted_image_.bytesPerLine() / 4),
                         place);
  hosted_shown_ = true;
}

bool DesktopWidget::layer_shell() {
#if CAPTIONFX_HAVE_LAYERSHELL
  // Asked over a separate Wayland connection (one round trip, once): LayerShellQt cannot make a
  // surface the compositor has no protocol for, and Qt does not say which globals exist.
  static const bool available = [] {
    if (!on_wayland()) return false;
    if (const char* v = std::getenv("CAPTIONFX_WIDGET_LAYERSHELL"); v && std::strcmp(v, "0") == 0) return false;
    wl_display* display = wl_display_connect(nullptr);
    if (!display) return false;
    bool found = false;
    static const wl_registry_listener listener = {
        [](void* data, wl_registry*, std::uint32_t, const char* interface, std::uint32_t) {
          if (std::strcmp(interface, "zwlr_layer_shell_v1") == 0) *static_cast<bool*>(data) = true;
        },
        [](void*, wl_registry*, std::uint32_t) {},
    };
    wl_registry* registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &listener, &found);
    wl_display_roundtrip(display);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return found;
  }();
  return available;
#else
  return false;
#endif
}

void DesktopWidget::place_layer() {
#if CAPTIONFX_HAVE_LAYERSHELL
  QScreen* screen = target_screen();
  if (!screen) return;
  using Layer = LayerShellQt::Window;
  Layer* lw = Layer::get(this);
  // The QWindow's screen: LayerShellQt uses it when the layer window names none (every
  // version; Window::setScreen only exists from 6.6, Debian 13 has 6.3).
  if (QWindow::screen() != screen) setScreen(screen);
  lw->setLayer(settings_.always_on_top || docked() ? Layer::LayerTop : Layer::LayerBottom);
  if (docked()) {
    // Across the screen's edge (next to any panel there); its strip reserved when asked.
    const Layer::Anchor edge = settings_.dock == WidgetDock::Top ? Layer::AnchorTop : Layer::AnchorBottom;
    lw->setAnchors(Layer::Anchors(edge) | Layer::AnchorLeft | Layer::AnchorRight);
    lw->setMargins({});
    lw->setExclusiveZone(settings_.reserve_space ? placed_.height() : 0);
  } else {
    // Its saved position, from the screen's own corner (-1: not pushed aside by panels).
    const QRect sg = screen->geometry();
    lw->setAnchors(Layer::Anchors(Layer::AnchorTop) | Layer::AnchorLeft);
    lw->setMargins(QMargins(placed_.x() - sg.x(), placed_.y() - sg.y(), 0, 0));
    lw->setExclusiveZone(-1);
  }
#endif
}

void DesktopWidget::apply_geometry() {
  if (layer_) {
    place_layer();
    if (size() != placed_.size()) resize(placed_.size());
  } else if (geometry() != placed_) {
    setGeometry(placed_);
  }
}

void DesktopWidget::park() {
  if (parked_) return;
  parked_ = true;
  blank_ = true;
  setFlag(Qt::WindowTransparentForInput, true);  // clicks go to what is underneath
#if CAPTIONFX_HAVE_LAYERSHELL
  if (layer_) LayerShellQt::Window::get(this)->setExclusiveZone(0);  // nothing to keep windows out of
#endif
  update_strut();
  update();
}

void DesktopWidget::unpark() {
  if (!parked_) return;
  parked_ = false;
  setFlag(Qt::WindowTransparentForInput, settings_.click_through);
  if (layer_) place_layer();  // its exclusive zone again
  update_strut();
}

DesktopWidget::DesktopWidget(QMenu* menu) : menu_(menu) {
  QSurfaceFormat format;
  format.setAlphaBufferSize(8);  // transparent where there is no effect
  setFormat(format);
  setTitle(QStringLiteral("CaptionFX"));
  settle_timer_.setSingleShot(true);
  settle_timer_.setInterval(400);
  connect(&settle_timer_, &QTimer::timeout, this, &DesktopWidget::placed_by_user);
  // Screens come and go, panels change size: place it again.
  auto watch = [this](QScreen* screen) {
    connect(screen, &QScreen::geometryChanged, this, &DesktopWidget::relayout);
    connect(screen, &QScreen::availableGeometryChanged, this, &DesktopWidget::relayout);
  };
  for (QScreen* screen : QGuiApplication::screens()) watch(screen);
  connect(qApp, &QGuiApplication::screenAdded, this, [this, watch](QScreen* screen) {
    watch(screen);
    relayout();
  });
  connect(qApp, &QGuiApplication::screenRemoved, this, [this] { QTimer::singleShot(0, this, &DesktopWidget::relayout); });
  connect(qApp, &QGuiApplication::primaryScreenChanged, this, &DesktopWidget::relayout);
  // Maximized or made fullscreen anyway (a window manager that ignores the hint): back to
  // where it was. It is a strip, not a window to fill the screen with.
  connect(this, &QWindow::windowStateChanged, this, [this](Qt::WindowState state) {
    if (state == Qt::WindowMaximized || state == Qt::WindowFullScreen) {
      settle_timer_.stop();
      QTimer::singleShot(0, this, [this] {
        setWindowStates(Qt::WindowNoState);
        apply_geometry();
      });
    }
  });
}

DesktopWidget::~DesktopWidget() { release_strip(); }

void DesktopWidget::release_strip() {
  if (reserved_ && handle()) {
#ifdef _WIN32
    win::appbar_remove(winId());
#else
    x11::set_strut(winId(), {});
#endif
  }
  reserved_ = false;
  appbar_fullscreen_ = false;
}

void DesktopWidget::apply(const WidgetSettings& settings) {
  settings_ = settings;
  if (!settings_.enabled) {
    reason_ = "switched off";
    if (layer_ && isVisible()) {
      park();  // never hidden: see hide_frame()
    } else {
      release_strip();
      parked_ = false;
      QWindow::hide();
    }
    if (hosted_shown_ && shell_) shell_->hide_widget();
    hosted_shown_ = false;
    return;
  }
  reason_.clear();
  if (!can_place() && docked()) settings_.dock = WidgetDock::None;  // floating is all Wayland allows (without layer-shell)
  relayout();
  // A layer surface changes kind in place (place_layer(), the input flag): remade, it would come
  // back as an ordinary window (see hide_frame()).
  if (layer_) {
    created_docked_ = docked();
    created_click_through_ = settings_.click_through;
    created_on_top_ = settings_.always_on_top;
    if (!parked_) setFlag(Qt::WindowTransparentForInput, settings_.click_through);
  }
  const bool kind_changed = made_ && (docked() != created_docked_ || settings_.click_through != created_click_through_ ||
                                      settings_.always_on_top != created_on_top_);
  if (kind_changed && isVisible() && !hosted()) show_window();  // remade as the new kind
  else if (kind_changed) made_ = false;
  update();
}

QScreen* DesktopWidget::target_screen() const {
  if (!settings_.screen.empty())
    for (QScreen* s : QGuiApplication::screens())
      if (s->name().toStdString() == settings_.screen) return s;
  return QGuiApplication::primaryScreen();
}

void DesktopWidget::relayout() {
  if (!settings_.enabled) return;
  QScreen* screen = target_screen();
  if (!screen) return;
#ifdef _WIN32
  // An AppBar: the shell says where its strip goes (the work area already leaves it out).
  if (docked() && settings_.reserve_space && handle() && isVisible()) {
    update_strut();
    return;
  }
#endif
  // A docked layer surface is anchored to the edge by the compositor (which keeps it clear of
  // panels): only its height matters, so the whole screen is its area.
  QRect area = docked() && (layer_shell() || hosted()) ? screen->geometry() : screen->availableGeometry();
  if (docked() && x11::available()) {
    // The work area without the widget's own strip, so reserving it doesn't push it further in.
    const qreal dpr = screen->devicePixelRatio();
    if (auto work = x11::work_area_without(handle() ? winId() : 0, to_device(screen->geometry(), dpr)))
      area = to_logical(*work, dpr);
  }
  const Rect r = widget_rect(settings_, to_rect(area));
  placed_ = QRect(r.x, r.y, r.w, r.h);
  apply_geometry();
  update_strut();
}

void DesktopWidget::show_window() {
  const bool remake = !made_ || docked() != created_docked_ || settings_.click_through != created_click_through_ ||
                      settings_.always_on_top != created_on_top_;
  if (remake) {
    if (handle()) {
      release_strip();
      QWindow::hide();
      destroy();  // made again on show(), with the new type and flags
    }
    Qt::WindowFlags flags = Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus;
#ifdef _WIN32
    flags |= Qt::Tool;  // no taskbar button, docked or not
#else
    flags |= docked() ? Qt::Window : Qt::Tool;  // Tool: no taskbar entry; docked: a dock window
#endif
    if (settings_.always_on_top || docked()) flags |= Qt::WindowStaysOnTopHint;
    if (settings_.click_through) flags |= Qt::WindowTransparentForInput;
    setFlags(flags);
    // Qt's xcb plugin reads this when it makes the window: 0x4 is QXcbWindow::Dock
    // (_NET_WM_WINDOW_TYPE_DOCK), which window managers keep above and let reserve space.
    setProperty("_q_xcb_wm_window_type", docked() ? QVariant(0x000004) : QVariant());
#if CAPTIONFX_HAVE_LAYERSHELL
    if (layer_shell()) {
      // Before the native window exists: it is made as a layer surface that never takes
      // keyboard focus (so the decorated window keeps it).
      using Layer = LayerShellQt::Window;
      Layer* lw = Layer::get(this);
      lw->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);  // never activated on show either
      lw->setCloseOnDismissed(false);
      lw->setScope(QStringLiteral("captionfx-widget"));
      layer_ = true;
    }
#endif
    parked_ = false;
    created_docked_ = docked();
    created_click_through_ = settings_.click_through;
    created_on_top_ = settings_.always_on_top;
    made_ = true;
  }
  relayout();
  QWindow::show();
  apply_geometry();  // the window manager may have placed it elsewhere
  update_strut();
#ifdef __APPLE__
  mac::setup_widget_window(winId(), !settings_.hide_fullscreen);
#endif
  if (!docked()) {
    // Not maximizable: xfwm4 would maximize or tile it when dragged to a screen edge.
    x11::forbid_maximize(winId());
    x11::set_on_all_desktops(winId());
  }
}

void DesktopWidget::update_strut() {
  const bool want = settings_.enabled && docked() && settings_.reserve_space && isVisible() && !parked_;
#ifdef _WIN32
  if (!handle()) return;
  if (!want) {
    release_strip();
    return;
  }
  QScreen* screen = target_screen();
  if (!screen) return;
  const qreal dpr = screen->devicePixelRatio();
  // On Windows a screen's logical origin is its native one; sizes are scaled.
  const QPoint origin = screen->geometry().topLeft();
  const int height = static_cast<int>(std::lround(settings_.height * dpr));
  const auto place = win::appbar_set(winId(), settings_.dock == WidgetDock::Top, height, origin.x() + 1, origin.y() + 1);
  if (!place) return;
  reserved_ = true;
  const QRect strip(origin.x() + static_cast<int>(std::lround((place->strip.x - place->monitor.x) / dpr)),
                    origin.y() + static_cast<int>(std::lround((place->strip.y - place->monitor.y) / dpr)),
                    static_cast<int>(std::lround(place->strip.w / dpr)),
                    static_cast<int>(std::lround(place->strip.h / dpr)));
  placed_ = strip;
  if (geometry() != placed_) setGeometry(placed_);
  return;
#else
  if (layer_) {  // the exclusive zone (place_layer()) is the reservation
    reserved_ = want;
    return;
  }
  if (!handle() || !x11::available()) return;
  if (want) {
    const auto root = x11::root_size();
    if (!root) return;
    x11::set_strut(winId(), widget_strut(settings_.dock, to_device(placed_, devicePixelRatio()), root->h));
    reserved_ = true;
  } else if (reserved_) {
    x11::set_strut(winId(), {});
    reserved_ = false;
  }
#endif
}

bool DesktopWidget::fullscreen_in_the_way() {
  const auto now = std::chrono::steady_clock::now();
  if (now - fullscreen_checked_ < std::chrono::milliseconds(250)) return fullscreen_;
  fullscreen_checked_ = now;
  fullscreen_ = false;
#ifdef _WIN32
  if (QScreen* screen = target_screen()) {
    const QPoint origin = screen->geometry().topLeft();
    fullscreen_ = appbar_fullscreen_ || win::fullscreen_in_front(origin.x() + 1, origin.y() + 1);
  }
  return fullscreen_;
#endif
  if (QScreen* screen = target_screen()) {
    if (const auto window = x11::active_fullscreen_window()) {
      const Rect s = to_device(screen->geometry(), screen->devicePixelRatio());
      fullscreen_ = window->x < s.right() && window->right() > s.x && window->y < s.bottom() && window->bottom() > s.y;
    }
  }
  return fullscreen_;
}

std::optional<DisplayRequest> DesktopWidget::request() {
  if (!settings_.enabled) return std::nullopt;
  if (settings_.hide_fullscreen && fullscreen_in_the_way()) {
    reason_ = "hidden: a fullscreen window is active on its screen";
    return std::nullopt;
  }
  reason_ = can_place() ? "" : "the compositor places it (Wayland): it can't be docked or put at a saved position";
  QScreen* screen = target_screen();
  const qreal dpr = screen ? screen->devicePixelRatio() : devicePixelRatio();
  DisplayRequest r;
  r.width = static_cast<int>(std::lround(placed_.width() * dpr));
  r.height = static_cast<int>(std::lround(placed_.height() * dpr));
  r.scale = static_cast<float>(dpr);
  r.song = settings_.show_song;
  return r;
}

void DesktopWidget::present(const Surface& frame, float opacity) {
  unpark();
  frame_w_ = frame.width();
  frame_h_ = frame.height();
  frame_dpr_ = static_cast<float>(placed_.width() > 0 ? static_cast<qreal>(frame_w_) / placed_.width() : 1.0);
  pixels_.resize(static_cast<size_t>(frame_w_) * frame_h_);
  frame.to_argb32(pixels_, opacity * settings_.opacity);
  blank_ = false;
  if (hosted()) {
    if (isVisible()) {  // was a window until the shell could draw it
      release_strip();
      QWindow::hide();
    }
    present_hosted();
    return;
  }
  if (hosted_shown_) {  // the shell went away (its extension reloaded): a window again
    if (shell_) shell_->hide_widget();
    hosted_shown_ = false;
  }
  if (!isVisible()) show_window();
  update();
}

void DesktopWidget::hide_frame() {
  if (hosted()) {
    // Docked with its strip reserved: stays, blank, so maximized windows don't jump.
    if (settings_.enabled && docked() && settings_.reserve_space && hosted_shown_) {
      blank_ = true;
      present_hosted();
      return;
    }
    if (hosted_shown_) shell_->hide_widget();
    hosted_shown_ = false;
    return;
  }
  // A docked widget that reserves its strip stays (blank) while there is nothing to show,
  // so maximized windows don't jump each time the music pauses.
  if (settings_.enabled && docked() && settings_.reserve_space && !fullscreen_ && isVisible()) {
    blank_ = true;
    update();
    return;
  }
  // Wayland: showing it again could take focus from the window being decorated (the compositor
  // decides), and a layer surface hidden once comes back as an ordinary window (LayerShellQt
  // sets the shell up only for the window's first showing): it stays mapped, invisible and
  // click-through.
  if (settings_.enabled && on_wayland() && isVisible()) {
    park();
    return;
  }
  QWindow::hide();
#ifdef _WIN32
  release_strip();  // an AppBar keeps its strip even hidden
#endif
}

void DesktopWidget::describe(StatusDisplay& out) const {
  out.enabled = settings_.enabled;
  if (hosted()) {
    // Where the shell put it (docked: below its top bar), else where it was asked to go.
    QScreen* screen = target_screen();
    const qreal dpr = screen ? screen->devicePixelRatio() : 1.0;
    const auto at = shell_->widget_rect();
    if (hosted_shown_) out.rect = at ? to_device(QRect(at->x, at->y, at->w, at->h), dpr) : to_device(placed_, dpr);
    out.docked = docked();
    out.reserved = hosted_shown_ && docked() && settings_.reserve_space;
    out.positioned = true;
    out.reason = reason_;
    return;
  }
  const bool shown = isVisible() && !parked_;  // parked: mapped, but nothing to see
  if (shown) out.rect = to_device(placed_, devicePixelRatio());
  out.docked = docked();
  out.reserved = reserved_ && shown;
  out.positioned = can_place();
  out.reason = reason_;
}

bool DesktopWidget::nativeEvent(const QByteArray& type, void* message, qintptr* result) {
#ifdef _WIN32
  if (handle() && type == "windows_generic_MSG") {
    // Floating, it is moved and resized by Windows itself, as a title bar is: the hit test says
    // caption (and its grips at the right and bottom edges). Windows then starts the move from
    // the button press. (QWindow::startSystemMove posts the move, and Windows measures it from
    // where the pointer is when the post is handled: the widget would lag behind the pointer.)
    const MSG* m = static_cast<const MSG*>(message);
    if (!docked() && !settings_.click_through) {
      if (m->message == WM_NCHITTEST) {
        RECT rc{};
        GetWindowRect(m->hwnd, &rc);
        const int x = GET_X_LPARAM(m->lParam) - rc.left, y = GET_Y_LPARAM(m->lParam) - rc.top;
        const int grip = static_cast<int>(std::lround(kResizeGrip * devicePixelRatio()));
        const bool right = x >= rc.right - rc.left - grip, bottom = y >= rc.bottom - rc.top - grip;
        *result = right && bottom ? HTBOTTOMRIGHT : right ? HTRIGHT : bottom ? HTBOTTOM : HTCAPTION;
        return true;
      }
      if (m->message == WM_NCRBUTTONUP) {  // a right click on that "caption": the menu, not Windows' own
        if (menu_) menu_->popup(QCursor::pos());
        *result = 0;
        return true;
      }
      if (m->message == WM_NCLBUTTONDBLCLK) {  // a caption's double click would maximize it
        *result = 0;
        return true;
      }
    }
    switch (win::appbar_event(winId(), message)) {
      case win::AppBarEvent::Moved:  // the taskbar or another AppBar moved: claim the strip again
        QTimer::singleShot(0, this, &DesktopWidget::relayout);
        break;
      case win::AppBarEvent::Fullscreen:
        appbar_fullscreen_ = true;
        break;
      case win::AppBarEvent::NoFullscreen:
        appbar_fullscreen_ = false;
        break;
      case win::AppBarEvent::None:
        break;
    }
  }
#endif
  return QRasterWindow::nativeEvent(type, message, result);
}

void DesktopWidget::paintEvent(QPaintEvent*) {
  QPainter p(this);
  p.setCompositionMode(QPainter::CompositionMode_Source);
  p.fillRect(QRect(QPoint(0, 0), size()), Qt::transparent);
  p.setCompositionMode(QPainter::CompositionMode_SourceOver);
  if (parked_) return;  // invisible until the next frame
  paint_widget(p, QSizeF(size()));
}

void DesktopWidget::paint_widget(QPainter& p, const QSizeF& size) {
  p.setRenderHint(QPainter::Antialiasing);
  const QRectF area(QPointF(0, 0), size);
  QPainterPath shape;
  const qreal radius = docked() ? 0.0 : kCornerRadius;
  shape.addRoundedRect(area, radius, radius);
  if (settings_.background == WidgetBackground::Panel)
    p.fillPath(shape, QColor(18, 20, 28, static_cast<int>(235 * settings_.opacity)));
  if (blank_ || frame_w_ <= 0 || pixels_.empty()) return;
  p.setClipPath(shape);
  QImage image(reinterpret_cast<const uchar*>(pixels_.data()), frame_w_, frame_h_, frame_w_ * 4,
               QImage::Format_ARGB32_Premultiplied);
  image.setDevicePixelRatio(frame_dpr_);
  p.drawImage(area, image);
}

void DesktopWidget::mousePressEvent(QMouseEvent* event) {
  if (event->button() == Qt::RightButton) {
    if (menu_) menu_->popup(event->globalPosition().toPoint());
    return;
  }
  if (event->button() != Qt::LeftButton || docked()) return;
  const QPointF pos = event->position();
  Qt::Edges edges;
  if (pos.x() >= width() - kResizeGrip) edges |= Qt::RightEdge;
  if (pos.y() >= height() - kResizeGrip) edges |= Qt::BottomEdge;
  if (layer_) {
    // A layer surface is moved by CaptionFX itself: resized as the pointer goes, moved when the button
    // comes up (pointer events arrive relative to where the compositor last put it, so
    // moving it along the way would overshoot).
    dragging_ = true;
    drag_edges_ = edges;
    press_pos_ = pos;
    press_size_ = size();
    if (!edges) setCursor(Qt::ClosedHandCursor);
    return;
  }
  // The window manager moves or resizes it (smoothly, and snapping where it does).
  if (edges) startSystemResize(edges);
  else startSystemMove();
}

void DesktopWidget::mouseReleaseEvent(QMouseEvent* event) {
  if (!dragging_ || event->button() != Qt::LeftButton) return;
  dragging_ = false;
  if (!drag_edges_) {
    const QPoint delta = (event->position() - press_pos_).toPoint();
    if (delta.manhattanLength() < 2) return;
    placed_.translate(delta);
    setCursor(Qt::OpenHandCursor);
  }
  placed_by_user();
}

void DesktopWidget::mouseMoveEvent(QMouseEvent* event) {
  if (docked()) {
    unsetCursor();
    return;
  }
  const QPointF pos = event->position();
  if (dragging_) {
    if (drag_edges_) {  // the top-left corner stays put, so pos is a steady measure
      QSize s = press_size_;
      if (drag_edges_ & Qt::RightEdge) s.setWidth(static_cast<int>(press_size_.width() + pos.x() - press_pos_.x()));
      if (drag_edges_ & Qt::BottomEdge) s.setHeight(static_cast<int>(press_size_.height() + pos.y() - press_pos_.y()));
      placed_.setSize(QSize(std::max(48, s.width()), std::clamp(s.height(), 16, kMaxHeight)));
      resize(placed_.size());
    }
    return;
  }
  const bool right = pos.x() >= width() - kResizeGrip, bottom = pos.y() >= height() - kResizeGrip;
  if (right && bottom) setCursor(Qt::SizeFDiagCursor);
  else if (right) setCursor(Qt::SizeHorCursor);
  else if (bottom) setCursor(Qt::SizeVerCursor);
  else setCursor(Qt::OpenHandCursor);
}

// A layer surface's QWindow geometry says nothing of where it is: only its own drags
// (mouseReleaseEvent) place it.
void DesktopWidget::moveEvent(QMoveEvent*) {
  if (!docked() && made_ && !layer_ && geometry() != placed_) settle_timer_.start();
}

void DesktopWidget::resizeEvent(QResizeEvent*) {
  if (!docked() && made_ && !layer_ && geometry() != placed_) settle_timer_.start();
  update();
}

void DesktopWidget::placed_by_user() {
  if (docked() || !settings_.enabled) return;
  const QRect g = layer_ || hosted() ? placed_ : geometry();
  // Not the user's doing: maximized, or tiled to half the screen by the window manager
  // (taller than a widget can be). Put it back rather than keep that.
  if (!layer_ && !hosted() && (windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen) || g.height() > kMaxHeight)) {
    setWindowStates(Qt::WindowNoState);
    apply_geometry();
    return;
  }
  WidgetSettings s = settings_;
  QScreen* screen = QGuiApplication::screenAt(g.center());
  if (!screen) screen = target_screen();
  // Saved as the primary screen's when it is the primary: then it follows the primary.
  s.screen = screen && screen != QGuiApplication::primaryScreen() ? screen->name().toStdString() : std::string();
  s.x = g.x();
  s.y = g.y();
  s.width = std::max(48, g.width());
  s.height = std::max(16, g.height());
  placed_ = g;
  settings_ = s;
  if (on_placed) on_placed(s);
}

}  // namespace captionfx
