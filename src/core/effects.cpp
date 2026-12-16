#include <captionfx/effects.hpp>
#include <captionfx/text.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace captionfx {
namespace {

// ---------------------------------------------------------------------------
// Helpers

class Random {
 public:
  explicit Random(std::uint32_t seed) : state_(seed ? seed : 0x9e3779b9u) {}
  std::uint32_t next() {
    state_ ^= state_ << 13;
    state_ ^= state_ >> 17;
    state_ ^= state_ << 5;
    return state_;
  }
  float uniform() { return static_cast<float>(next() >> 8) / 16777216.0f; }
  float range(float lo, float hi) { return lo + (hi - lo) * uniform(); }

 private:
  std::uint32_t state_;
};

float half_life_factor(float dt, float half_life) {
  return std::pow(0.5f, dt / std::max(half_life, 1e-3f));
}

/// Spectrum resampled to `count` columns (max of covered bands).
float band_value(const AudioFrame& audio, int column, int count) {
  const int b0 = column * AudioFrame::kBands / count;
  const int b1 = std::max(b0 + 1, (column + 1) * AudioFrame::kBands / count);
  float v = 0.0f;
  for (int b = b0; b < b1 && b < AudioFrame::kBands; ++b) v = std::max(v, audio.spectrum[b]);
  return v;
}

const AudioFrame& audio_of(const FrameContext& ctx) {
  static const AudioFrame silent{};
  return ctx.audio ? *ctx.audio : silent;
}

// ---------------------------------------------------------------------------
// Colors

class SystemColors final : public ColorScheme {
 public:
  void update(const FrameContext& ctx) override { accent_ = ctx.accent; }
  [[nodiscard]] Rgb color(float t) const override {
    const Rgb dark = accent_ * 0.3f;
    const Rgb light = mix(accent_, Rgb{1, 1, 1}, 0.6f);
    t = clamp01(t);
    return t < 0.6f ? mix(dark, accent_, t / 0.6f) : mix(accent_, light, (t - 0.6f) / 0.4f);
  }

 private:
  Rgb accent_{0.21f, 0.52f, 0.89f};
};

class FavoriteColors final : public ColorScheme {
 public:
  explicit FavoriteColors(std::span<const Rgb> stops) : stops_(stops.begin(), stops.end()) {
    if (stops_.empty()) stops_ = {{0, 0, 0.5f}, {1, 1, 1}};
    if (stops_.size() == 1) stops_.push_back(stops_.front());
  }
  [[nodiscard]] Rgb color(float t) const override {
    const float x = clamp01(t) * static_cast<float>(stops_.size() - 1);
    const size_t i = std::min(static_cast<size_t>(x), stops_.size() - 2);
    return mix(stops_[i], stops_[i + 1], x - static_cast<float>(i));
  }

 private:
  std::vector<Rgb> stops_;
};

class PsychedelicColors final : public ColorScheme {
 public:
  void update(const FrameContext& ctx) override {
    const auto& a = audio_of(ctx);
    hue_ += ctx.dt * (0.05f + 0.4f * a.level) + (ctx.beat ? 0.08f : 0.0f);
  }
  [[nodiscard]] Rgb color(float t) const override {
    return hsv(hue_ + t * 0.75f, 0.9f, 0.55f + 0.45f * clamp01(t + 0.3f));
  }

 private:
  float hue_ = 0.0f;
};

class TechnoColors final : public ColorScheme {
 public:
  void update(const FrameContext& ctx) override {
    if (ctx.beat) index_ = (index_ + 1) % kPalette.size();
    flash_ = ctx.beat ? 1.0f : flash_ * half_life_factor(ctx.dt, 0.12f);
  }
  [[nodiscard]] Rgb color(float t) const override {
    const Rgb a = kPalette[index_];
    const Rgb b = kPalette[(index_ + 1) % kPalette.size()];
    const Rgb c = t < 0.75f ? a : mix(a, b, (t - 0.75f) / 0.25f);
    return mix(c, Rgb{1, 1, 1}, flash_ * 0.35f);
  }

 private:
  static constexpr std::array<Rgb, 5> kPalette{{{1.0f, 0.0f, 0.8f},
                                                {0.0f, 1.0f, 1.0f},
                                                {0.4f, 1.0f, 0.0f},
                                                {1.0f, 0.9f, 0.0f},
                                                {0.3f, 0.2f, 1.0f}}};
  size_t index_ = 0;
  float flash_ = 0.0f;
};

// ---------------------------------------------------------------------------
// Fade

class DecayFade final : public FadeMode {
 public:
  explicit DecayFade(float half_life) : half_life_(half_life) {}
  void apply(Surface& canvas, const FrameContext& ctx) override {
    if (half_life_ <= 0.0f) canvas.clear();
    else canvas.scale(half_life_factor(ctx.dt, half_life_));
  }

 private:
  float half_life_;
};

/// Scrolls along one axis; the direction flips on beats (Up / Down, Right / Left).
class ScrollFade final : public FadeMode {
 public:
  explicit ScrollFade(bool horizontal) : horizontal_(horizontal) {}
  void apply(Surface& canvas, const FrameContext& ctx) override {
    if (ctx.beat) direction_ = -direction_;
    const float extent = horizontal_ ? std::min(canvas.width(), canvas.height() * 12)
                                     : canvas.height();
    const float speed = horizontal_ ? 0.35f : 1.6f;  // extents per second
    carry_ += direction_ * extent * speed * ctx.dt;
    const float step = std::trunc(carry_);  // integer shifts stay crisp
    carry_ -= step;
    if (step != 0.0f) {
      if (horizontal_) canvas.shift(step, 0.0f);
      else canvas.shift(0.0f, step);
    }
    canvas.scale(half_life_factor(ctx.dt, horizontal_ ? 0.45f : 0.22f));
  }

 private:
  bool horizontal_;
  float direction_ = 1.0f;
  float carry_ = 0.0f;
};

class BurstFade final : public FadeMode {
 public:
  void apply(Surface& canvas, const FrameContext& ctx) override {
    kick_ = ctx.beat ? 1.0f : kick_ * half_life_factor(ctx.dt, 0.15f);
    const float zoom = 1.0f + ctx.dt * (0.8f + 3.0f * kick_);
    canvas.zoom(canvas.width() * 0.5f, canvas.height() * 0.5f, zoom);
    canvas.scale(half_life_factor(ctx.dt, 0.3f));
  }

 private:
  float kick_ = 0.0f;
};

// ---------------------------------------------------------------------------
// Draw

class ScopeDraw final : public DrawMode {
 public:
  void draw(Surface& canvas, const FrameContext& ctx, const ColorScheme& colors) override {
    const auto& a = audio_of(ctx);
    const float w = static_cast<float>(canvas.width());
    const float h = static_cast<float>(canvas.height());
    const float amp = h * 0.42f;
    const int points = std::clamp(canvas.width() / 3, 16, AudioFrame::kWaveformSize);
    float px = 0, py = h * 0.5f;
    for (int i = 0; i < points; ++i) {
      const float t = static_cast<float>(i) / (points - 1);
      const float s = a.waveform[static_cast<int>(t * (AudioFrame::kWaveformSize - 1))];
      const float x = t * w;
      const float y = h * 0.5f - s * amp;
      if (i > 0) canvas.draw_line(px, py, x, y, 1.6f * ctx.scale, colors.color(t));
      px = x;
      py = y;
    }
  }
};

class SpectrumDraw final : public DrawMode {
 public:
  void draw(Surface& canvas, const FrameContext& ctx, const ColorScheme& colors) override {
    const auto& a = audio_of(ctx);
    const float w = static_cast<float>(canvas.width());
    const float h = static_cast<float>(canvas.height());
    const int columns = std::max(1, canvas.width());
    // Filled area under a smoothly interpolated spectrum, plus a bright edge.
    for (int x = 0; x < columns; ++x) {
      const float f = static_cast<float>(x) / columns * (AudioFrame::kBands - 1);
      const int b = static_cast<int>(f);
      const float v = a.spectrum[b] + (a.spectrum[std::min(b + 1, AudioFrame::kBands - 1)] -
                                       a.spectrum[b]) * (f - b);
      const float top = h * (1.0f - v);
      canvas.fill_rect(static_cast<float>(x), top, x + 1.0f, h, colors.color(v * 0.8f), 0.55f);
      canvas.fill_rect(static_cast<float>(x), top, x + 1.0f, top + 1.2f * ctx.scale,
                       colors.color(std::min(1.0f, v + 0.3f)));
    }
    (void)w;
  }
};

class BarsDraw final : public DrawMode {
 public:
  explicit BarsDraw(bool peaks) : peaks_(peaks) {}
  void draw(Surface& canvas, const FrameContext& ctx, const ColorScheme& colors) override {
    const auto& a = audio_of(ctx);
    const float w = static_cast<float>(canvas.width());
    const float h = static_cast<float>(canvas.height());
    const float target = std::max(6.0f, h * 0.45f);
    const int count = std::clamp(static_cast<int>(w / target), 4, AudioFrame::kBands);
    const float slot = w / count;
    const float gap = std::max(1.0f, slot * 0.2f);
    caps_.resize(count, 0.0f);
    for (int i = 0; i < count; ++i) {
      const float v = band_value(a, i, count);
      const float x0 = i * slot + gap * 0.5f;
      const float x1 = (i + 1) * slot - gap * 0.5f;
      const float top = h * (1.0f - v);
      // Vertical gradient: colour by height within the bar.
      const int y_top = static_cast<int>(top);
      for (int y = y_top; y < static_cast<int>(h); ++y) {
        const float yy = std::max(top, static_cast<float>(y));
        canvas.fill_rect(x0, yy, x1, y + 1.0f, colors.color(1.0f - (y + 0.5f) / h));
      }
      if (peaks_) {
        caps_[i] = std::max(v, caps_[i] - ctx.dt * 0.6f);
        const float cy = h * (1.0f - caps_[i]);
        canvas.fill_rect(x0, cy - 1.5f * ctx.scale, x1, cy, Rgb{1, 1, 1}, 0.9f);
      }
    }
  }

 private:
  bool peaks_;
  std::vector<float> caps_;
};

class SquaresDraw final : public DrawMode {
 public:
  void draw(Surface& canvas, const FrameContext& ctx, const ColorScheme& colors) override {
    const auto& a = audio_of(ctx);
    const float w = static_cast<float>(canvas.width());
    const float h = static_cast<float>(canvas.height());
    const int rows = std::clamp(static_cast<int>(h / (5.0f * ctx.scale)), 2, 6);
    const float cell = h / rows;
    const int cols = std::max(1, static_cast<int>(w / cell));
    const float cw = w / cols;
    const float pad = std::max(1.0f, cell * 0.15f);
    for (int c = 0; c < cols; ++c) {
      const float v = band_value(a, c, cols);
      const int lit = static_cast<int>(std::lround(v * rows));
      for (int r = 0; r < lit; ++r) {
        const float y1 = h - r * cell;
        const float t = (r + 1.0f) / rows;
        canvas.fill_rect(c * cw + pad, y1 - cell + pad, (c + 1) * cw - pad, y1 - pad,
                         colors.color(t));
      }
    }
  }
};

class FlashingSquaresDraw final : public DrawMode {
 public:
  explicit FlashingSquaresDraw(std::uint32_t seed) : rng_(seed) {}
  void draw(Surface& canvas, const FrameContext& ctx, const ColorScheme& colors) override {
    const auto& a = audio_of(ctx);
    const float h = static_cast<float>(canvas.height());
    const float size = h * 0.5f;
    const int cols = std::max(1, static_cast<int>(canvas.width() / size));
    // Spawn rate follows loudness; idle sparkle keeps silent screens alive.
    spawn_ += ctx.dt * (2.0f + 60.0f * a.level * a.level) + (ctx.beat ? 6.0f : 0.0f);
    while (spawn_ >= 1.0f) {
      spawn_ -= 1.0f;
      squares_.push_back({static_cast<int>(rng_.next() % cols), static_cast<int>(rng_.next() % 2),
                          1.0f, rng_.uniform()});
    }
    for (auto& s : squares_) {
      s.life -= ctx.dt * 2.5f;
      if (s.life <= 0.0f) continue;
      const float x0 = s.col * size;
      const float y0 = s.row * size;
      canvas.fill_rect(x0 + 1, y0 + 1, x0 + size - 1, y0 + size - 1, colors.color(s.hue),
                       s.life);
    }
    std::erase_if(squares_, [](const Square& s) { return s.life <= 0.0f; });
  }

 private:
  struct Square {
    int col;
    int row;
    float life;
    float hue;
  };
  Random rng_;
  std::vector<Square> squares_;
  float spawn_ = 0.0f;
};

class FlashingGradientDraw final : public DrawMode {
 public:
  void draw(Surface& canvas, const FrameContext& ctx, const ColorScheme& colors) override {
    const auto& a = audio_of(ctx);
    flash_ = ctx.beat ? 1.0f : flash_ * half_life_factor(ctx.dt, 0.18f);
    const float intensity = std::clamp(0.15f + 0.6f * a.level + 0.5f * flash_, 0.0f, 1.0f);
    const int w = canvas.width();
    for (int x = 0; x < w; ++x) {
      const float t = static_cast<float>(x) / std::max(1, w - 1);
      const Rgb c = colors.color(t);
      canvas.fill_rect(static_cast<float>(x), 0.0f, x + 1.0f, static_cast<float>(canvas.height()),
                       c, intensity);
    }
  }

 private:
  float flash_ = 0.0f;
};

class SparklesDraw final : public DrawMode {
 public:
  explicit SparklesDraw(std::uint32_t seed) : rng_(seed) {}
  void draw(Surface& canvas, const FrameContext& ctx, const ColorScheme& colors) override {
    const auto& a = audio_of(ctx);
    const float w = static_cast<float>(canvas.width());
    const float h = static_cast<float>(canvas.height());
    spawn_ += ctx.dt * (8.0f + 120.0f * a.level * a.level);
    int burst = ctx.beat ? 25 : 0;
    const float burst_x = rng_.range(0.1f, 0.9f) * w;
    while (spawn_ >= 1.0f || burst > 0) {
      Particle p;
      if (burst > 0) {
        --burst;
        const float angle = rng_.range(0.0f, 2.0f * std::numbers::pi_v<float>);
        const float speed = rng_.range(0.5f, 2.5f) * h;
        p = {burst_x, h * 0.5f, std::cos(angle) * speed * 2.0f, std::sin(angle) * speed, 1.0f,
             rng_.uniform()};
      } else {
        spawn_ -= 1.0f;
        p = {rng_.uniform() * w, rng_.uniform() * h, rng_.range(-0.3f, 0.3f) * h,
             rng_.range(-0.3f, 0.3f) * h, 1.0f, rng_.uniform()};
      }
      particles_.push_back(p);
    }
    const float radius = std::max(0.8f, 1.2f * ctx.scale);
    for (auto& p : particles_) {
      p.x += p.vx * ctx.dt;
      p.y += p.vy * ctx.dt;
      p.life -= ctx.dt * 1.4f;
      if (p.life <= 0.0f) continue;
      const float twinkle = 0.6f + 0.4f * std::sin(static_cast<float>(ctx.time) * 25.0f + p.hue * 40.0f);
      canvas.soft_dot(p.x, p.y, radius, colors.color(p.hue), p.life * twinkle);
    }
    std::erase_if(particles_, [w, h](const Particle& p) {
      return p.life <= 0.0f || p.x < -10 || p.x > w + 10 || p.y < -10 || p.y > h + 10;
    });
    if (particles_.size() > 4000) particles_.erase(particles_.begin(), particles_.end() - 4000);
  }

 private:
  struct Particle {
    float x, y, vx, vy, life, hue;
  };
  Random rng_;
  std::vector<Particle> particles_;
  float spawn_ = 0.0f;
};

/// Title text with an audio-driven glow; falls back to a pulse bar without text support.
/// The glow is redrawn each frame (the fade mode does not apply) so it never saturates.
class TitleGlowDraw final : public DrawMode {
 public:
  void draw(Surface& canvas, const FrameContext& ctx, const ColorScheme& colors) override {
    const auto& a = audio_of(ctx);
    pulse_ = ctx.beat ? 1.0f : pulse_ * half_life_factor(ctx.dt, 0.2f);
    const float intensity = std::clamp(0.2f + 0.7f * a.level + 0.4f * pulse_, 0.0f, 1.0f);
    canvas.clear();
    if (ctx.title_mask) {
      // Recreated title bar: the engine draws the crisp title; glow under its exact layout.
      const int size = std::max(6, ctx.title_mask->height);
      const std::string key = std::string(ctx.title) + '\x1f' + std::to_string(ctx.title_mask->width) + 'x' +
                              std::to_string(ctx.title_mask->height);
      if (ctx.title_mask != layout_mask_ || key != layout_key_) {
        layout_mask_ = ctx.title_mask;
        layout_key_ = key;
        pad_ = std::max(2, size / 2);
        glow_ = blur_mask(*ctx.title_mask, std::max(1, size / 5), pad_);
      }
      canvas.draw_mask(glow_, ctx.title_x - pad_, ctx.title_y - pad_, colors.color(0.4f + 0.6f * a.level),
                       std::min(1.0f, 1.6f * intensity));
      return;
    }
    layout_mask_ = nullptr;
    const int size = std::max(6, static_cast<int>(canvas.height() * 0.5f));
    if (ctx.text && !ctx.title.empty()) {
      if (ctx.title != text_ || size != size_) {
        text_ = std::string(ctx.title);
        size_ = size;
        mask_ = ctx.text->render(text_, static_cast<float>(size), true);
        pad_ = std::max(2, size / 2);
        glow_ = blur_mask(mask_, std::max(1, size / 5), pad_);
        outline_ = blur_mask(mask_, 1, 2);
      }
      const int x = (canvas.width() - mask_.width) / 2;
      const int y = (canvas.height() - mask_.height) / 2;
      canvas.draw_mask(glow_, x - pad_, y - pad_, colors.color(0.4f + 0.6f * a.level),
                       std::min(1.0f, 1.6f * intensity));
      canvas.draw_mask(outline_, x - 2, y - 2, Rgb{0, 0, 0}, 0.8f);
      canvas.draw_mask(mask_, x, y, mix(Rgb{1, 1, 1}, colors.color(1.0f), 0.25f));
      return;
    }
    const float w = static_cast<float>(canvas.width());
    const float h = static_cast<float>(canvas.height());
    const float half = w * 0.5f * intensity;
    canvas.fill_rect(w * 0.5f - half, h * 0.4f, w * 0.5f + half, h * 0.6f, colors.color(intensity));
  }

 private:
  std::string text_;
  int size_ = 0;
  int pad_ = 0;
  AlphaMask mask_;
  AlphaMask glow_;
  AlphaMask outline_;
  float pulse_ = 0.0f;
  const AlphaMask* layout_mask_ = nullptr;
  std::string layout_key_;
};

constexpr EffectInfo kColorSchemes[] = {
    {"system", "System Color"},
    {"favorite", "My Favorite"},
    {"psychedelic", "Psychedelic"},
    {"techno", "Techno"},
};

constexpr EffectInfo kFadeModes[] = {
    {"updown", "Up / Down"}, {"rightleft", "Right / Left"}, {"burst", "Burst"},
    {"slow", "Slow"},        {"fast", "Fast"},              {"off", "Off"},
};

constexpr EffectInfo kDrawModes[] = {
    {"bars", "Bars"},
    {"peak", "Peak"},
    {"fft", "FFT"},
    {"scope", "Scope"},
    {"squares", "Squares"},
    {"sparkles", "Sparkles"},
    {"flash_squares", "Simple Flashing Squares"},
    {"flash_gradient", "Simple Flashing Gradient"},
    {"title_glow", "Title Glow"},
};

}  // namespace

std::span<const EffectInfo> color_scheme_catalog() { return kColorSchemes; }
std::span<const EffectInfo> fade_mode_catalog() { return kFadeModes; }
std::span<const EffectInfo> draw_mode_catalog() { return kDrawModes; }

std::unique_ptr<ColorScheme> make_color_scheme(std::string_view id, std::span<const Rgb> favorite) {
  if (id == "favorite") return std::make_unique<FavoriteColors>(favorite);
  if (id == "psychedelic") return std::make_unique<PsychedelicColors>();
  if (id == "techno") return std::make_unique<TechnoColors>();
  return std::make_unique<SystemColors>();
}

std::unique_ptr<FadeMode> make_fade_mode(std::string_view id) {
  if (id == "updown") return std::make_unique<ScrollFade>(false);
  if (id == "burst") return std::make_unique<BurstFade>();
  if (id == "slow") return std::make_unique<DecayFade>(0.35f);
  if (id == "fast") return std::make_unique<DecayFade>(0.07f);
  if (id == "off") return std::make_unique<DecayFade>(0.0f);
  return std::make_unique<ScrollFade>(true);
}

std::unique_ptr<DrawMode> make_draw_mode(std::string_view id, std::uint32_t seed) {
  if (id == "peak") return std::make_unique<BarsDraw>(true);
  if (id == "fft") return std::make_unique<SpectrumDraw>();
  if (id == "scope") return std::make_unique<ScopeDraw>();
  if (id == "squares") return std::make_unique<SquaresDraw>();
  if (id == "sparkles") return std::make_unique<SparklesDraw>(seed);
  if (id == "flash_squares") return std::make_unique<FlashingSquaresDraw>(seed);
  if (id == "flash_gradient") return std::make_unique<FlashingGradientDraw>();
  if (id == "title_glow") return std::make_unique<TitleGlowDraw>();
  return std::make_unique<BarsDraw>(false);
}

}  // namespace captionfx
