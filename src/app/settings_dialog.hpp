#pragma once

#include <captionfx/status.hpp>
#include <captionfx/config.hpp>
#include <captionfx/engine.hpp>
#include <captionfx/shader.hpp>
#include <captionfx/title_picker.hpp>

#include <memory>

#include <QDialog>
#include <QTimer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QGroupBox;
class QStackedWidget;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;
class QFileSystemWatcher;
class QShowEvent;
class QDoubleSpinBox;
class QTableWidget;
class QTabWidget;

namespace captionfx {

class App;
class EffectOptionsPanel;

/// Renders the configured effect over a mock title bar, fed by live audio.
class PreviewWidget : public QWidget {
  Q_OBJECT

 public:
  explicit PreviewWidget(App& app, QWidget* parent = nullptr);
  void set_settings(const EffectSettings& settings, float opacity);

 protected:
  void paintEvent(QPaintEvent*) override;

 private:
  App& app_;
  EffectEngine engine_;
  std::unique_ptr<ShaderRenderer> shader_;  ///< Separate GL context for the preview.
  bool shader_tried_ = false;
  float opacity_ = 1.0f;
  QTimer timer_;
  double time_ = 0.0;
  std::vector<std::uint32_t> pixels_;
  TitlePicker picker_;  ///< The preview's own, so it shows song changes and transitions too.
  TitlePick shown_;
};

class SettingsDialog : public QDialog {
  Q_OBJECT

 public:
  explicit SettingsDialog(App& app, QWidget* parent = nullptr);
  /// Shows a page: "displays", "displays/widget"... (see describe()); false if there is none.
  bool show_page(const QString& page);
  /// Which page shows, where, and whether it fits (--status, for tests).
  void describe(StatusSettingsWindow& out) const;

 private:
  QWidget* build_effect_tab();
  QWidget* build_general_tab();
  QWidget* build_displays_tab();
  QWidget* build_audio_tab();
  QWidget* build_windows_tab();
  QWidget* build_title_tab();
  QWidget* build_about_tab();
  void load_from_config();
  void commit();
  void refresh_status();
  void fill_effect_lists();
  void reload_library();
  /// Re-reads the effect files and rebuilds the list only if something changed.
  void refresh_library();
  /// (Re)watches the effect folders and the user's effect files.
  void watch_effect_dirs();
  [[nodiscard]] const ShaderInfo* info_for(const std::string& id) const;
  static std::map<std::string, std::string> values_for(const Config& c, const std::string& id);
  void sync_options(const Config& c);
  void set_option(const std::string& name, const std::string& value);
  void reset_options();
  void open_editor(const std::string& id);

  App& app_;
  bool loading_ = false;
  QTimer status_timer_;
  QFileSystemWatcher* effects_watcher_ = nullptr;
  QTimer library_timer_;  ///< Debounces bursts of file-system events.

 protected:
  void showEvent(QShowEvent* event) override;

 private:

  // Effect
  QListWidget* colors_ = nullptr;
  QListWidget* fade_ = nullptr;
  QListWidget* draw_ = nullptr;
  QCheckBox* show_title_ = nullptr;
  QCheckBox* draw_background_ = nullptr;
  QComboBox* text_bar_ = nullptr;           ///< Match the title bar / Desktop accent / Custom.
  QPushButton* text_bar_button_ = nullptr;  ///< Picks the custom colour.
  Rgb text_bar_pick_;                       ///< Custom colour shown on the button.
  void paint_text_bar_button();
  QListWidget* effects_ = nullptr;
  QLabel* effect_title_ = nullptr;
  QStackedWidget* details_ = nullptr;
  QLabel* library_desc_ = nullptr;
  EffectOptionsPanel* options_ = nullptr;
  QPushButton* reset_options_ = nullptr;
  QPushButton* edit_code_ = nullptr;
  QLabel* shader_status_ = nullptr;
  std::vector<ShaderInfo> infos_;
  std::string options_id_;
  std::map<std::string, std::string> options_values_;
  PreviewWidget* preview_ = nullptr;
  // General
  QCheckBox* enabled_ = nullptr;
  QSlider* opacity_ = nullptr;
  QLabel* opacity_label_ = nullptr;
  QSpinBox* fps_ = nullptr;
  QLabel* actual_fps_ = nullptr;
  QComboBox* title_source_ = nullptr;
  QDoubleSpinBox* song_seconds_ = nullptr;
  QCheckBox* song_after_pause_ = nullptr;
  QComboBox* title_transition_ = nullptr;
  QCheckBox* start_at_login_ = nullptr;
  QCheckBox* hide_when_silent_ = nullptr;
  // Displays
  QTabWidget* tabs_ = nullptr;          ///< The dialog's tabs (the Displays tab links to Windows).
  QTabWidget* display_tabs_ = nullptr;  ///< The Displays tab's sub-tabs.
  QWidget* widget_options_ = nullptr;   ///< Greyed out while the widget is off.
  QWidget* tray_options_ = nullptr;
  QCheckBox* titlebar_enabled_ = nullptr;
  QLabel* titlebar_status_ = nullptr;
  QCheckBox* widget_enabled_ = nullptr;
  QComboBox* widget_dock_ = nullptr;
  QComboBox* widget_screen_ = nullptr;
  QSpinBox* widget_width_ = nullptr;
  QSpinBox* widget_height_ = nullptr;
  QCheckBox* widget_reserve_ = nullptr;
  QCheckBox* widget_on_top_ = nullptr;
  QCheckBox* widget_click_through_ = nullptr;
  QCheckBox* widget_song_ = nullptr;
  QComboBox* widget_background_ = nullptr;
  QSlider* widget_opacity_ = nullptr;
  QLabel* widget_opacity_label_ = nullptr;
  QCheckBox* widget_hide_fullscreen_ = nullptr;
  QPushButton* widget_reset_ = nullptr;
  QLabel* widget_status_ = nullptr;
  QCheckBox* tray_animate_ = nullptr;
  QSpinBox* tray_fps_ = nullptr;
  QLabel* tray_status_ = nullptr;
  bool widget_reset_pending_ = false;
  void fill_screens();
  // Audio
  QCheckBox* audio_enabled_ = nullptr;
  QLineEdit* audio_device_ = nullptr;
  QSlider* sensitivity_ = nullptr;
  QLabel* sensitivity_label_ = nullptr;
  QProgressBar* level_ = nullptr;
  QLabel* audio_status_ = nullptr;
  QLabel* now_playing_ = nullptr;
  // Windows
  QCheckBox* decorate_csd_ = nullptr;
  QCheckBox* recreate_ = nullptr;
  QCheckBox* title_halo_ = nullptr;
  QComboBox* button_edge_ = nullptr;
  QSpinBox* button_fade_ = nullptr;
  QSpinBox* csd_height_ = nullptr;
  QCheckBox* avoid_buttons_ = nullptr;
  QSpinBox* margin_left_ = nullptr;
  QSpinBox* margin_right_ = nullptr;
  QCheckBox* hide_fullscreen_ = nullptr;
  QPlainTextEdit* exclude_ = nullptr;
  QTableWidget* app_heights_ = nullptr;
  QLabel* target_status_ = nullptr;
  QLabel* overlay_status_ = nullptr;
};

}  // namespace captionfx
