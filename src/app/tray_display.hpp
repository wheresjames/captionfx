#pragma once

// The effect in CaptionFX's tray icon. Tray icons are small (16-24 px) and slow to update
// (with StatusNotifierItem each frame is a D-Bus signal and a pixmap the panel fetches), so
// it draws at [tray] fps, a few frames a second, and goes back to the app icon when idle.

#include <captionfx/config.hpp>
#include <captionfx/display.hpp>

#include <QIcon>

#include <vector>

class QSystemTrayIcon;

namespace captionfx {

class TrayDisplay : public Display {
 public:
  /// tray: may be null (no tray: GNOME has its Shell extension's menu instead).
  TrayDisplay(QSystemTrayIcon* tray, QIcon idle_icon);
  /// [tray], and why there is no tray to draw in ("" when there is one).
  void apply(const TraySettings& settings, bool enabled, std::string unavailable);

  [[nodiscard]] std::string name() const override { return "tray"; }
  std::optional<DisplayRequest> request() override;
  void present(const Surface& frame, float opacity) override;
  void hide() override;
  [[nodiscard]] int max_fps() const override { return settings_.fps; }
  void describe(StatusDisplay& out) const override;

 private:
  QSystemTrayIcon* tray_ = nullptr;
  QIcon idle_icon_;
  TraySettings settings_;
  bool enabled_ = false;
  std::string unavailable_;
  bool animated_ = false;  ///< Showing a frame rather than the app icon.
  int size_ = 0;
  std::vector<std::uint32_t> pixels_;
};

}  // namespace captionfx
