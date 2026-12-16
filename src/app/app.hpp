#pragma once

// Qt frontend: owns the controller, drives it from the Qt event loop, and
// provides the tray menu and settings window.

#include "controller.hpp"

#include <QObject>
#include <QPointer>
#include <QTimer>

#include <filesystem>
#include <memory>

class QFileSystemWatcher;
class QIcon;
class QLocalServer;
class QMenu;
class QSocketNotifier;
class QSystemTrayIcon;
class QActionGroup;
class QAction;

namespace captionfx {

class DesktopWidget;
class SettingsDialog;
class TrayDisplay;

class App : public QObject {
  Q_OBJECT

 public:
  explicit App(std::filesystem::path config_path);
  ~App() override;

  /// Starts the overlay; false (with error) if it cannot run on this desktop.
  bool start(std::string* error);
  /// Second-instance handling: true if an instance using the same config file was
  /// asked to show its settings.
  static bool signal_running_instance(const std::filesystem::path& config_path, const std::string& page = {});
  /// Asks the instance using this config file to quit (saving pending settings) and
  /// waits up to timeout_ms for it to go. False if none was running or it did not quit.
  /// Needs only a QCoreApplication (works without a display, e.g. over SSH).
  static bool quit_running_instance(const std::filesystem::path& config_path, int timeout_ms);
  /// Asks the instance using this config file for its state (`captionfx --status`) as
  /// JSON. False if none answered within timeout_ms. Needs only a QCoreApplication.
  static bool query_running_instance(const std::filesystem::path& config_path, int timeout_ms, std::string* json);
  /// This instance's state as JSON (what query_running_instance returns).
  [[nodiscard]] std::string status_json() const;

  [[nodiscard]] const Config& config() const { return config_; }
  /// The desktop widget can be placed and docked here (false where the compositor places it).
  [[nodiscard]] bool widget_can_place() const;
  [[nodiscard]] Controller& controller() { return controller_; }
  [[nodiscard]] const std::filesystem::path& config_path() const { return config_path_; }

  /// Applies settings everywhere and schedules a save.
  void update_config(const Config& requested);
  /// Quits, after asking about unsaved effect edits when there is someone to ask
  /// (interactive: a menu's Quit), else keeping them as drafts (--quit, SIGTERM).
  void request_quit(bool interactive);

 public slots:
  /// Opens the settings window, on a page if one is named ("displays/widget").
  void show_settings(const QString& page = QString());
  void show_about();
  /// Opens the shader effect editor (empty id: a new effect).
  void show_editor(const std::string& id);

 signals:
  void config_changed();

 private:
  void build_tray();
  void rebuild_effect_menus();
  void rebuild_effect_list();
  void sync_tray();
  void save_now();
  void reload_from_disk();
  void restart_frame_timer();
  /// Creates the desktop widget and the tray display and hands them to the controller.
  void start_displays();
  /// Passes the config to the widget and the tray display.
  void apply_displays();

  std::filesystem::path config_path_;
  Config config_;
  Controller controller_;
  QTimer frame_timer_;
  QTimer save_timer_;
  QSocketNotifier* x_notifier_ = nullptr;
  QSystemTrayIcon* tray_ = nullptr;
  std::unique_ptr<QMenu> menu_;
  QAction* enable_action_ = nullptr;
  QAction* widget_action_ = nullptr;
  QAction* title_action_ = nullptr;
  QAction* background_action_ = nullptr;
  QMenu* effect_menu_ = nullptr;
  QMenu* colors_menu_ = nullptr;
  QMenu* fade_menu_ = nullptr;
  QMenu* draw_menu_ = nullptr;
  QActionGroup* colors_group_ = nullptr;
  QActionGroup* fade_group_ = nullptr;
  QActionGroup* draw_group_ = nullptr;
  QPointer<SettingsDialog> settings_;
  QLocalServer* server_ = nullptr;
  QFileSystemWatcher* watcher_ = nullptr;
  std::string last_saved_;
  std::unique_ptr<DesktopWidget> widget_;
  std::unique_ptr<TrayDisplay> tray_display_;
};

/// Programmatically drawn application icon (no image assets required).
QIcon app_icon();

}  // namespace captionfx
