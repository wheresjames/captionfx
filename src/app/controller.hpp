#pragma once

// Ties configuration, audio, analysis, now-playing, the effect engine, and the
// overlay together. Toolkit-free so the headless daemon and the Qt app share it.

#include <captionfx/analyzer.hpp>
#include <captionfx/audio.hpp>
#include <captionfx/config.hpp>
#include <captionfx/display.hpp>
#include <captionfx/engine.hpp>
#include <captionfx/media.hpp>
#include <captionfx/overlay.hpp>
#include <captionfx/shader.hpp>
#include <captionfx/status.hpp>
#include <captionfx/text.hpp>
#include <captionfx/title_picker.hpp>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace captionfx {

struct ControllerStats {
  float fps = 0.0f;        ///< Frames presented during the last second.
  float render_ms = 0.0f;  ///< Average render+present time.
  std::optional<TargetInfo> target;
  std::optional<TargetInfo> last_target;  ///< Most recent non-empty target.
  std::string last_focused_app;           ///< Most recent focused app other than CaptionFX.
  std::string audio_status;
  std::string overlay_status;
  std::string now_playing;
  std::string shader_status;  ///< Empty when no shader effect is configured.
  bool shader_fallback = false;  ///< The built-in stand-in is drawn instead of the shader.
};

class Controller {
 public:
  Controller();
  ~Controller();
  Controller(const Controller&) = delete;
  Controller& operator=(const Controller&) = delete;

  /// Opens the title bar overlay and starts audio/media. Without an overlay for this
  /// desktop it fails when require_overlay is set (the headless daemon, which has nothing
  /// else to show), otherwise it carries on with the other displays only and says why in
  /// the status.
  bool start(const Config& config, std::string* error, bool require_overlay = true);
  /// Applies a new configuration, restarting only what changed.
  void apply(const Config& config);
  [[nodiscard]] const Config& config() const { return config_; }

  void set_accent(Rgb accent) { accent_ = accent; }
  [[nodiscard]] Rgb accent() const { return accent_; }

  /// Adds a display (the desktop widget, the tray icon) to render each tick; the caller
  /// keeps it alive until remove_display().
  void add_display(Display* display);
  void remove_display(Display* display);
  /// The title bar overlay is running (there is one for this desktop).
  [[nodiscard]] bool has_overlay() const { return overlay_ != nullptr; }
  /// The title bar overlay (null without one); the desktop widget asks it whether the
  /// shell draws the widget (OverlayBackend::hosts_widget).
  [[nodiscard]] OverlayBackend* overlay() const { return overlay_.get(); }

  [[nodiscard]] int event_fd() const;
  /// The overlay shows CaptionFX's menu itself (GNOME Shell extension); see OverlayBackend.
  [[nodiscard]] bool overlay_provides_menu() const { return overlay_ && overlay_->provides_menu(); }
  /// Commands chosen in that menu since the last call.
  std::vector<std::string> take_commands() { return overlay_ ? overlay_->take_commands() : std::vector<std::string>{}; }
  void process_events();
  /// Renders and presents one frame (or hides the overlay).
  void tick();
  [[nodiscard]] std::chrono::microseconds frame_interval() const;

  [[nodiscard]] ControllerStats stats() const;
  /// Snapshot for `captionfx --status` (version, pid and config path are left to the caller).
  [[nodiscard]] Status status() const;
  [[nodiscard]] AudioFrame audio() { return analyzer_.latest(); }
  [[nodiscard]] TextRenderer* text() const { return text_.get(); }
  /// Title text for the given window title according to config().title_source.
  /// The song playing now, if any (for the settings preview).
  [[nodiscard]] std::optional<Track> current_track() const { return media_ ? media_->current() : std::nullopt; }
  /// The title to show for the focused window's title (song, window, or nothing).
  TitlePick title_for(const std::string& window_title, double now);

 private:
  /// A display with what it takes to draw it.
  struct DisplaySlot {
    Display* display = nullptr;
    std::unique_ptr<EffectEngine> engine;
    std::unique_ptr<ShaderRenderer> shader;  ///< Its own GL context (sizes differ per display).
    std::string shader_error;
    TitlePicker picker;
    TitlePick shown;
    bool visible = false;
    std::chrono::steady_clock::time_point last_frame{};
    std::chrono::steady_clock::time_point fps_window_start{};
    int fps_frames = 0;
    double fps_render_seconds = 0.0;
    float fps = 0.0f;
    float render_ms = 0.0f;
  };

  void restart_audio();
  void ensure_shader_renderer();
  void configure_slot(DisplaySlot& slot);
  void tick_titlebar(std::chrono::steady_clock::time_point now, float dt, const AudioFrame& audio, bool silent_hide);
  void tick_display(DisplaySlot& slot, std::chrono::steady_clock::time_point now, const AudioFrame& audio,
                    bool silent_hide);

  Config config_;
  Rgb accent_{0.21f, 0.52f, 0.89f};
  Analyzer analyzer_;
  std::unique_ptr<AudioSource> audio_;
  std::unique_ptr<NowPlaying> media_;
  std::unique_ptr<TextRenderer> text_;
  std::unique_ptr<OverlayBackend> overlay_;
  std::string overlay_error_;  ///< Why there is no overlay (start() without require_overlay).
  std::vector<std::unique_ptr<DisplaySlot>> displays_;
  std::unique_ptr<ShaderRenderer> shader_;
  std::string shader_error_;  ///< Why no GL renderer could be created (tried once).
  EffectEngine engine_;

  std::chrono::steady_clock::time_point start_time_;
  std::chrono::steady_clock::time_point last_frame_;
  TitlePicker title_picker_;
  TitlePick shown_title_;           ///< What the previous frame showed.
  unsigned long shown_target_ = 0;  ///< The window it was shown on.
  std::chrono::steady_clock::time_point fps_window_start_;
  int fps_frames_ = 0;
  double fps_render_seconds_ = 0.0;
  float fps_ = 0.0f;
  float render_ms_ = 0.0f;
  std::optional<TargetInfo> target_;
  std::optional<TargetInfo> last_target_;
  std::string last_focused_app_;
  bool visible_ = false;
  MoodFrame last_mood_;  ///< As of the last tick (for status()).
  float last_excite_ = 0.0f;
};

}  // namespace captionfx
