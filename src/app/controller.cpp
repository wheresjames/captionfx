#include "controller.hpp"

#include <algorithm>

namespace captionfx {

Controller::Controller() = default;

Controller::~Controller() {
  if (audio_) audio_->stop();  // stop the capture thread before the analyser goes away
  if (overlay_) overlay_->hide();
}

bool Controller::start(const Config& config, std::string* error, bool require_overlay) {
  std::string overlay_error;
  overlay_ = make_overlay_backend(&overlay_error);
  if (!overlay_) {
    if (require_overlay) {
      if (error) *error = overlay_error;
      return false;
    }
    overlay_error_ = overlay_error.empty() ? "no title bar overlay for this desktop" : overlay_error;
  }
  text_ = make_text_renderer("Sans");
  engine_.set_text_renderer(text_.get());
  media_ = make_now_playing();
  start_time_ = last_frame_ = fps_window_start_ = std::chrono::steady_clock::now();
  config_ = config;
  if (overlay_) {
    overlay_->set_policy(config_.overlay);
    overlay_->show_enabled(config_.enabled);
  }
  ensure_shader_renderer();
  for (auto& slot : displays_) configure_slot(*slot);
  engine_.configure(config_.effect);
  analyzer_.set_sensitivity(config_.sensitivity);
  analyzer_.set_classic(config_.effect.classic);
  restart_audio();
  return true;
}

void Controller::apply(const Config& config) {
  const bool audio_changed =
      config.audio_enabled != config_.audio_enabled || config.audio_device != config_.audio_device;
  config_ = config;
  if (overlay_) {
    overlay_->set_policy(config_.overlay);
    overlay_->show_enabled(config_.enabled);
  }
  ensure_shader_renderer();
  engine_.configure(config_.effect);
  for (auto& slot : displays_) configure_slot(*slot);
  analyzer_.set_sensitivity(config_.sensitivity);
  analyzer_.set_classic(config_.effect.classic);
  if (audio_changed) restart_audio();
}

void Controller::add_display(Display* display) {
  if (!display) return;
  auto slot = std::make_unique<DisplaySlot>();
  slot->display = display;
  slot->engine = std::make_unique<EffectEngine>();
  slot->engine->set_text_renderer(text_.get());
  slot->fps_window_start = std::chrono::steady_clock::now();
  configure_slot(*slot);
  displays_.push_back(std::move(slot));
}

void Controller::remove_display(Display* display) {
  std::erase_if(displays_, [display](const auto& slot) { return slot->display == display; });
}

void Controller::configure_slot(DisplaySlot& slot) {
  // Each display gets a GL context of its own, made the first time a shader effect is
  // chosen, like the title bar's.
  if (!config_.effect.shader.empty() && !slot.shader && slot.shader_error.empty()) {
    slot.shader = make_shader_renderer(&slot.shader_error);
    if (slot.shader) slot.shader_error.clear();
    else if (slot.shader_error.empty()) slot.shader_error = "unknown error";
    slot.engine->set_shader_renderer(slot.shader.get());
  }
  // The song is the display's choice (DisplayRequest::song), not the title bar's "show
  // title text" switch: with nothing asked for, the title is simply empty.
  EffectSettings effect = config_.effect;
  effect.show_title = true;
  slot.engine->configure(effect);
}

void Controller::ensure_shader_renderer() {
  // Created on first use only, so CaptionFX never initializes GL unless asked to.
  if (config_.effect.shader.empty() || shader_ || !shader_error_.empty()) return;
  shader_ = make_shader_renderer(&shader_error_);
  if (shader_) shader_error_.clear();
  else if (shader_error_.empty()) shader_error_ = "unknown error";
  engine_.set_shader_renderer(shader_.get());
}

void Controller::restart_audio() {
  if (audio_) {
    audio_->stop();
    audio_.reset();
  }
  if (!config_.audio_enabled) return;
  audio_ = make_audio_source(config_.audio_device);
  if (!audio_) return;
  std::string error;
  const bool ok = audio_->start(
      [this](std::span<const float> samples, int channels, int rate) {
        if (rate != analyzer_.sample_rate()) analyzer_.set_sample_rate(rate);
        analyzer_.push_interleaved(samples, channels);
      },
      &error);
  if (!ok) audio_.reset();
}

int Controller::event_fd() const { return overlay_ ? overlay_->event_fd() : -1; }

void Controller::process_events() {
  if (overlay_) overlay_->process_events();
}

std::chrono::microseconds Controller::frame_interval() const {
  return std::chrono::microseconds(1000000 / std::max(1, config_.fps));
}

TitlePick Controller::title_for(const std::string& window_title, double now) {
  const std::optional<Track> track = media_ ? media_->current() : std::nullopt;
  return title_picker_.pick(config_.title_source, track, window_title, now, config_.song_title_seconds,
                            config_.song_title_after_pause);
}

void Controller::tick() {
  const auto now = std::chrono::steady_clock::now();
  const float dt = std::chrono::duration<float>(now - last_frame_).count();
  last_frame_ = now;

  // Analyse only what the running effects asked for (their `@needs`).
  unsigned needs = engine_.analysis_needs();
  for (const auto& slot : displays_) needs |= slot->engine->analysis_needs();
  analyzer_.set_needs(needs);
  const AudioFrame audio = analyzer_.latest();
  last_mood_ = audio.mood;
  last_excite_ = audio.excite;
  const bool silent_hide = config_.hide_when_silent && audio.silent;
  if (overlay_) tick_titlebar(now, dt, audio, silent_hide);
  for (auto& slot : displays_) tick_display(*slot, now, audio, silent_hide);
}

void Controller::tick_titlebar(std::chrono::steady_clock::time_point now, float dt, const AudioFrame& audio,
                               bool silent_hide) {
  target_ = config_.enabled && config_.titlebar_enabled ? overlay_->update_target() : std::nullopt;
  if (target_) last_target_ = target_;
  if (std::string app = overlay_->focused_app_id(); !app.empty() && app != "captionfx" && app != "Captionfx")
    last_focused_app_ = std::move(app);
  if (!target_ || silent_hide) {
    if (visible_) overlay_->hide();
    visible_ = false;
  } else {
    const double seconds = std::chrono::duration<double>(now - start_time_).count();
    const TitlePick pick = title_for(target_->title, seconds);
    // Animate song changes on the same window; a different window just shows its title.
    const bool animate = target_->id == shown_target_ && animate_title_change(shown_title_, pick);
    shown_title_ = pick;
    shown_target_ = target_->id;
    const std::string& title = pick.text;
    FrameContext ctx;
    ctx.time = seconds;
    ctx.animate_title = animate;
    ctx.dt = dt;
    ctx.width = target_->strip.w;
    ctx.height = target_->strip.h;
    ctx.scale = target_->scale;
    ctx.audio = &audio;
    ctx.title = title;
    ctx.accent = accent_;
    float present_opacity = config_.opacity;
    ctx.button_edge = config_.overlay.button_edge;
    ctx.button_fade_px = static_cast<int>(config_.overlay.button_fade * target_->scale + 0.5f);
    if (target_->title_style) {
      // Recreated title bar: opaque, with Opacity controlling the effect's strength.
      ctx.title_style = &*target_->title_style;
      ctx.title_area = target_->title_area;
      ctx.holes = target_->holes;
      ctx.effect_opacity = config_.opacity;
      ctx.title_halo = config_.overlay.title_halo;
      ctx.bar_rows = target_->bar_rows;
      ctx.corner_radius_left = target_->corner_radius_left;
      ctx.corner_radius_right = target_->corner_radius_right;
      present_opacity = 1.0f;
    }
    const Surface& frame = engine_.render(ctx);
    overlay_->present(frame, *target_, present_opacity);
    visible_ = true;
    ++fps_frames_;
  }

  const auto end = std::chrono::steady_clock::now();
  fps_render_seconds_ += std::chrono::duration<double>(end - now).count();
  const double window = std::chrono::duration<double>(end - fps_window_start_).count();
  if (window >= 1.0) {
    fps_ = static_cast<float>(fps_frames_ / window);
    render_ms_ = fps_frames_ ? static_cast<float>(fps_render_seconds_ * 1000.0 / fps_frames_) : 0.0f;
    fps_frames_ = 0;
    fps_render_seconds_ = 0.0;
    fps_window_start_ = end;
  }
}

void Controller::tick_display(DisplaySlot& slot, std::chrono::steady_clock::time_point now, const AudioFrame& audio,
                              bool silent_hide) {
  Display& d = *slot.display;
  const std::optional<DisplayRequest> want = config_.enabled && !silent_hide ? d.request() : std::nullopt;
  if (!want || want->width <= 0 || want->height <= 0) {
    if (slot.visible) d.hide();
    slot.visible = false;
  } else if (const int max = d.max_fps();
             !slot.visible || max <= 0 || now - slot.last_frame >= std::chrono::microseconds(1000000 / max)) {
    const float dt = slot.visible ? std::chrono::duration<float>(now - slot.last_frame).count() : 0.0f;
    slot.last_frame = now;
    const double seconds = std::chrono::duration<double>(now - start_time_).count();
    // The song only: there is no window title to show here.
    const std::optional<Track> track = want->song && media_ ? media_->current() : std::nullopt;
    const TitlePick pick = slot.picker.pick(TitleSource::NowPlaying, track, std::string(), seconds,
                                            config_.song_title_seconds, config_.song_title_after_pause);
    FrameContext ctx;
    ctx.time = seconds;
    ctx.animate_title = animate_title_change(slot.shown, pick);
    slot.shown = pick;
    ctx.dt = dt;
    ctx.width = want->width;
    ctx.height = want->height;
    ctx.scale = want->scale;
    ctx.audio = &audio;
    ctx.title = pick.text;
    ctx.accent = accent_;
    ctx.button_edge = ButtonEdge::Holes;  // no buttons: no faded ends either
    const Surface& frame = slot.engine->render(ctx);
    d.present(frame, config_.opacity);
    slot.visible = true;
    ++slot.fps_frames;
    slot.fps_render_seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - now).count();
  }
  const double window = std::chrono::duration<double>(now - slot.fps_window_start).count();
  if (window >= 1.0) {
    slot.fps = static_cast<float>(slot.fps_frames / window);
    slot.render_ms = slot.fps_frames ? static_cast<float>(slot.fps_render_seconds * 1000.0 / slot.fps_frames) : 0.0f;
    slot.fps_frames = 0;
    slot.fps_render_seconds = 0.0;
    slot.fps_window_start = now;
  }
}

Status Controller::status() const {
  const ControllerStats st = stats();
  Status s;
  s.enabled = config_.enabled;
  s.visible = visible_;
  s.focused_app = overlay_ ? overlay_->focused_app_id() : std::string();
  if (target_) {
    StatusTarget t;
    t.id = target_->id;
    t.app = target_->app_id;
    t.title = target_->title;
    t.strip = target_->strip;
    t.scale = target_->scale;
    t.csd = target_->csd;
    t.recreated = target_->title_style.has_value();
    if (t.recreated) {
      t.title_area = target_->title_area;
      t.holes = target_->holes;
      t.corner_radius = std::max(target_->corner_radius_left, target_->corner_radius_right);
    }
    s.target = std::move(t);
  }
  s.effect = config_.effect.classic ? "classic" : config_.effect.shader;
  s.fallback = st.shader_fallback;
  s.effect_status = st.shader_status;
  s.fps = st.fps;
  s.render_ms = st.render_ms;
  if (visible_) {
    s.text = shown_title_.text;
    s.text_is_song = shown_title_.song;
  }
  s.now_playing = st.now_playing;
  s.audio = st.audio_status;
  s.overlay = st.overlay_status;
  const MoodFrame& m = last_mood_;
  s.analysis = analysis_needs_names(m.computed);
  s.mood = {m.energy_slow, m.brightness_slow, m.roughness_slow, m.punch_slow, m.pulse_slow, m.tempo,
            m.tempo_confidence, m.speech, m.build, static_cast<int>(m.section_count), static_cast<int>(m.drop_count),
            last_excite_};
  StatusDisplay title;
  title.name = "titlebar";
  title.enabled = config_.enabled && config_.titlebar_enabled && overlay_;
  title.visible = visible_;
  if (target_) title.rect = target_->strip;
  title.fps = st.fps;
  title.render_ms = st.render_ms;
  if (visible_) title.text = shown_title_.text;
  title.reason = !overlay_ ? overlay_error_ : !config_.enabled ? "CaptionFX is switched off"
                 : !config_.titlebar_enabled ? "switched off" : "";
  s.displays.push_back(std::move(title));
  for (const auto& slot : displays_) {
    StatusDisplay d;
    d.name = slot->display->name();
    slot->display->describe(d);
    d.enabled = d.enabled && config_.enabled;
    if (!config_.enabled && d.reason.empty()) d.reason = "CaptionFX is switched off";
    d.visible = slot->visible;
    d.fps = slot->fps;
    d.render_ms = slot->render_ms;
    if (slot->visible) d.text = slot->shown.text;
    s.displays.push_back(std::move(d));
  }
  return s;
}

ControllerStats Controller::stats() const {
  ControllerStats s;
  s.fps = fps_;
  s.render_ms = render_ms_;
  s.target = target_;
  s.last_target = last_target_;
  s.last_focused_app = last_focused_app_;
  s.audio_status = !config_.audio_enabled ? "disabled" : audio_ ? audio_->status() : "unavailable";
  s.overlay_status = overlay_ ? overlay_->status() : overlay_error_.empty() ? "not started" : overlay_error_;
  if (!config_.effect.shader.empty()) {
    s.shader_status = !shader_error_.empty() ? "unavailable: " + shader_error_ : engine_.shader_status();
    if (s.shader_status.empty()) s.shader_status = "loads when a window is decorated";
    s.shader_fallback = !config_.effect.classic && (!shader_error_.empty() || engine_.using_fallback());
    if (shader_) s.shader_status += "\n" + shader_->description();
  }
  if (media_)
    if (auto t = media_->current()) s.now_playing = t->display() + " (" + t->player + ")";
  return s;
}

}  // namespace captionfx
