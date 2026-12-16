#pragma once

// The desktop widget: a small borderless window showing the effect (and the song), floating
// wherever it was dragged or docked across the top or bottom of a screen. Docked, it can
// reserve its strip so maximized windows stay clear of it: a dock window with a strut on
// X11, an AppBar on Windows, an exclusive zone on Wayland compositors with layer-shell.
//
// On Wayland the compositor decides who gets keyboard focus, and it may give it to a new
// window whatever its flags say: the widget would take focus from the window being decorated
// each time it shows. Where the compositor offers wlr-layer-shell (KDE Plasma) the widget is a
// layer surface with no keyboard interactivity, which never takes focus and can be placed and
// docked. On GNOME, CaptionFX's Shell extension draws it (OverlayBackend::hosts_widget): it is
// not a CaptionFX window at all. Elsewhere on Wayland it stays mapped while it has nothing to show
// (transparent, letting clicks through) rather than being hidden and shown again.
//
// A QRasterWindow rather than a QWidget: the X11 window type (dock or not) has to be set
// before the native window exists, which a QWindow allows.

#include <captionfx/config.hpp>
#include <captionfx/display.hpp>

#include <QImage>
#include <QRasterWindow>
#include <QTimer>

#include <chrono>
#include <functional>
#include <vector>

class QMenu;
class QPainter;

namespace captionfx {

class OverlayBackend;

class DesktopWidget : public QRasterWindow {
  Q_OBJECT

 public:
  /// menu: shown on a right click (the tray's).
  explicit DesktopWidget(QMenu* menu);
  ~DesktopWidget() override;

  /// Applies [widget]: shows, hides, docks or moves it as needed.
  void apply(const WidgetSettings& settings);
  /// What the controller draws into.
  [[nodiscard]] Display& display() { return display_; }
  /// Called with the new settings after the user moves or resizes it.
  std::function<void(const WidgetSettings&)> on_placed;
  /// The title bar overlay, whose shell may draw the widget instead of a window (null: none).
  void set_shell(OverlayBackend* shell) { shell_ = shell; }
  /// The shell's widget was dragged or resized to rect (logical px): keep it there.
  void placed_by_shell(const QRect& rect);
  /// It can be placed where the settings say and docked: everywhere but on Wayland, where
  /// only a layer-shell surface or the shell-drawn widget (GNOME) can.
  [[nodiscard]] bool can_place() const;

 protected:
  void paintEvent(QPaintEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void moveEvent(QMoveEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  /// Windows: the shell's AppBar notifications.
  bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;

 private:
  class Adapter : public Display {
   public:
    explicit Adapter(DesktopWidget& w) : w_(w) {}
    [[nodiscard]] std::string name() const override { return "widget"; }
    std::optional<DisplayRequest> request() override { return w_.request(); }
    void present(const Surface& frame, float opacity) override { w_.present(frame, opacity); }
    void hide() override { w_.hide_frame(); }
    void describe(StatusDisplay& out) const override { w_.describe(out); }

   private:
    DesktopWidget& w_;
  };

  std::optional<DisplayRequest> request();
  void present(const Surface& frame, float opacity);
  void hide_frame();
  void describe(StatusDisplay& out) const;

  [[nodiscard]] bool docked() const { return settings_.dock != WidgetDock::None; }
  /// The shell draws it (GNOME on Wayland with the extension): no CaptionFX window.
  [[nodiscard]] bool hosted() const;
  /// Draws the panel and the last frame (or nothing for a blank one) into p, size logical px.
  void paint_widget(QPainter& p, const QSizeF& size);
  /// Sends the widget, as paint_widget() draws it, to the shell.
  void present_hosted();
  /// Qt runs on Wayland.
  [[nodiscard]] static bool on_wayland();
  /// On Wayland, and the compositor offers wlr-layer-shell (and CaptionFX was built with
  /// LayerShellQt): the widget is a layer surface. Asked once.
  [[nodiscard]] static bool layer_shell();
  /// Sets the layer surface's screen, anchors, margins and exclusive zone from placed_.
  void place_layer();
  /// Puts the window at placed_: its geometry, or its layer surface's place and size.
  void apply_geometry();
  /// Wayland without layer-shell: nothing to show, but stays mapped (transparent, clicks
  /// going through) so showing it again cannot take focus; unpark() when a frame comes.
  void park();
  void unpark();
  [[nodiscard]] QScreen* target_screen() const;
  /// Places it for the settings and its screen (docked: across the work area's edge).
  void relayout();
  /// Shows it, (re)creating the native window when its kind changed.
  void show_window();
  /// Reserves (or frees) its strip: a strut on X11, an AppBar on Windows (which also
  /// decides where the strip goes, next to the taskbar).
  void update_strut();
  /// Gives its strip back.
  void release_strip();
  /// Is a fullscreen window active on its screen? (Checked a few times a second.)
  bool fullscreen_in_the_way();
  /// Emits on_placed once a drag or resize has settled.
  void placed_by_user();

  Adapter display_{*this};
  QMenu* menu_ = nullptr;
  WidgetSettings settings_;
  bool created_docked_ = false;      ///< The kind the native window was made as.
  bool created_click_through_ = false;
  bool created_on_top_ = false;
  bool made_ = false;
  QRect placed_;                     ///< The geometry relayout() gave it (logical px).
  bool reserved_ = false;            ///< Its strut is set (X11), it is an AppBar (Windows).
  bool appbar_fullscreen_ = false;   ///< Windows: the shell says a fullscreen app is open there.
  bool blank_ = true;                ///< Showing no frame (docked and kept while hidden).
  bool layer_ = false;               ///< The native window is a layer-shell surface.
  bool parked_ = false;              ///< Kept mapped but invisible (see park()).
  OverlayBackend* shell_ = nullptr;  ///< See set_shell().
  bool hosted_shown_ = false;        ///< The shell shows it.
  QImage hosted_image_;              ///< What was last sent to the shell.
  // Dragging a layer surface (the compositor cannot move or resize those itself).
  bool dragging_ = false;
  Qt::Edges drag_edges_;             ///< Resizing from these edges; none: moving.
  QPointF press_pos_;                ///< Where the button went down (window coordinates).
  QSize press_size_;                 ///< Its size then.
  std::vector<std::uint32_t> pixels_;
  int frame_w_ = 0, frame_h_ = 0;
  float frame_dpr_ = 1.0f;
  QTimer settle_timer_;              ///< After a move or resize by the user.
  bool fullscreen_ = false;
  std::chrono::steady_clock::time_point fullscreen_checked_{};
  std::string reason_;
};

}  // namespace captionfx
