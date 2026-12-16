#include <captionfx/title_transition.hpp>

#include <algorithm>
#include <cmath>

namespace captionfx {
namespace {

constexpr float kErode = 0.55f;  ///< Seconds over which the old letters dissolve (Smoke).

float hash01(std::uint32_t a, std::uint32_t b, std::uint32_t seed) {
  std::uint32_t h = a * 0x8da6b343u ^ b * 0xd8163841u ^ seed * 0xcb1ab31fu;
  h ^= h >> 15;
  h *= 0x2c1b3c6du;
  h ^= h >> 12;
  h *= 0x297a2d39u;
  h ^= h >> 15;
  return static_cast<float>(h & 0xffffffu) / static_cast<float>(0x1000000);
}

/// Smooth value noise with cells of `cell` px, so the letters break up in small chunks
/// rather than single-pixel salt.
float value_noise(float x, float y, float cell, std::uint32_t seed) {
  const float fx = x / cell, fy = y / cell;
  const auto ix = static_cast<std::uint32_t>(static_cast<int>(std::floor(fx)) + 4096);
  const auto iy = static_cast<std::uint32_t>(static_cast<int>(std::floor(fy)) + 4096);
  float tx = fx - std::floor(fx), ty = fy - std::floor(fy);
  tx = tx * tx * (3.0f - 2.0f * tx);
  ty = ty * ty * (3.0f - 2.0f * ty);
  const float a = hash01(ix, iy, seed), b = hash01(ix + 1, iy, seed);
  const float c = hash01(ix, iy + 1, seed), d = hash01(ix + 1, iy + 1, seed);
  return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

float smoothstep(float e0, float e1, float x) {
  const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

void max_blit(AlphaMask& dst, const AlphaMask& src, int ox, int oy, float alpha) {
  if (src.empty() || alpha <= 0.0f) return;
  for (int y = 0; y < src.height; ++y) {
    const int ty = oy + y;
    if (ty < 0 || ty >= dst.height) continue;
    for (int x = 0; x < src.width; ++x) {
      const int tx = ox + x;
      if (tx < 0 || tx >= dst.width) continue;
      const auto v = static_cast<std::uint8_t>(src.data[static_cast<size_t>(y) * src.width + x] * alpha + 0.5f);
      std::uint8_t& d = dst.data[static_cast<size_t>(ty) * dst.width + tx];
      d = std::max(d, v);
    }
  }
}

}  // namespace

std::string_view to_string(TitleTransitionStyle style) {
  switch (style) {
    case TitleTransitionStyle::Smoke: return "smoke";
    case TitleTransitionStyle::Fade: return "fade";
    case TitleTransitionStyle::None: return "none";
  }
  return "smoke";
}

TitleTransitionStyle title_transition_from_string(std::string_view text) {
  if (text == "fade") return TitleTransitionStyle::Fade;
  if (text == "none") return TitleTransitionStyle::None;
  return TitleTransitionStyle::Smoke;
}

void TitleTransition::start(PlacedTitle old, TitleTransitionStyle style, float scale, std::uint32_t seed) {
  // Smoke still rising from a transition that is cut short keeps rising (its age carries
  // over: born is relative to the new start).
  std::vector<Particle> carried;
  if (active_ && style == TitleTransitionStyle::Smoke)
    for (Particle p : particles_)
      if (t_ - p.born < p.life) {
        p.born -= t_;
        carried.push_back(p);
      }
  stop();
  if (style == TitleTransitionStyle::None) return;
  particles_ = std::move(carried);
  active_ = true;
  style_ = style;
  scale_ = std::max(1.0f, scale);
  old_ = std::move(old);
  const int w = old_.mask.width, h = old_.mask.height;
  if (style_ == TitleTransitionStyle::Smoke && !old_.mask.empty()) {
    // When each pixel dissolves: mostly chunky noise, with a slight left-to-right sweep.
    dissolve_at_.resize(static_cast<size_t>(w) * h);
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        const float n = value_noise(static_cast<float>(x), static_cast<float>(y), 3.0f * scale_, seed);
        const float sweep = static_cast<float>(x) / static_cast<float>(std::max(w, 1));
        const float jitter = hash01(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), seed + 7) * 0.1f;
        dissolve_at_[static_cast<size_t>(y) * w + x] = kErode * std::clamp(0.7f * n + 0.25f * sweep + jitter - 0.05f, 0.0f, 1.0f);
      }
    // One smoke particle per few pixels of ink, born as its pixel dissolves.
    const int step = std::max(2, static_cast<int>(std::lround(2.0f * scale_)));
    const float cx = static_cast<float>(w) * 0.5f;
    for (int y = 0; y < h; y += step)
      for (int x = 0; x < w; x += step) {
        if (old_.mask.data[static_cast<size_t>(y) * w + x] < 96) continue;
        const auto ux = static_cast<std::uint32_t>(x), uy = static_cast<std::uint32_t>(y);
        const float r1 = hash01(ux, uy, seed + 11), r2 = hash01(ux, uy, seed + 23), r3 = hash01(ux, uy, seed + 31);
        Particle p;
        p.x = static_cast<float>(old_.x + x);
        p.y = static_cast<float>(old_.y + y);
        // Up and a little outwards from the middle of the title, with some randomness.
        p.vx = ((r1 - 0.5f) * 16.0f + (static_cast<float>(x) - cx) / std::max(cx, 1.0f) * 8.0f) * scale_;
        p.vy = -(10.0f + 18.0f * r2) * scale_;
        p.born = dissolve_at_[static_cast<size_t>(y) * w + x];
        p.life = 0.65f + 0.45f * r3;
        p.size = (1.8f + 1.6f * r1) * scale_;
        particles_.push_back(p);
      }
  }
  rebuild_old();
}

void TitleTransition::stop() {
  active_ = false;
  t_ = 0.0f;
  old_ = {};
  old_now_ = {};
  dissolve_at_.clear();
  particles_.clear();
}

void TitleTransition::update(float dt) {
  if (!active_) return;
  t_ += std::max(dt, 0.0f);
  if (t_ >= kDuration) {
    stop();
    return;
  }
  rebuild_old();
}

float TitleTransition::new_alpha() const {
  if (!active_) return 1.0f;
  // Smoke: the new title appears as the puff clears; Fade: a straight cross-fade.
  return style_ == TitleTransitionStyle::Smoke ? smoothstep(0.35f, 1.15f, t_) : smoothstep(0.15f, 0.75f, t_);
}

void TitleTransition::rebuild_old() {
  old_now_ = {};
  if (old_.mask.empty()) return;
  if (style_ == TitleTransitionStyle::Fade) {
    const float a = 1.0f - smoothstep(0.0f, 0.6f, t_);
    if (a <= 0.0f) return;
    old_now_ = old_.mask;
    for (auto& v : old_now_.data) v = static_cast<std::uint8_t>(v * a + 0.5f);
    return;
  }
  if (t_ > kErode + 0.1f) return;
  old_now_ = old_.mask;
  // Each pixel fades out over the 60 ms after its time comes, as its smoke is born.
  for (size_t i = 0; i < old_now_.data.size(); ++i) {
    const float a = std::clamp(1.0f - (t_ - dissolve_at_[i]) / 0.06f, 0.0f, 1.0f);
    old_now_.data[i] = static_cast<std::uint8_t>(old_now_.data[i] * a + 0.5f);
  }
}

void TitleTransition::compose(const AlphaMask* new_mask, int new_x, int new_y, int width, int height,
                              AlphaMask& out) const {
  out.width = std::max(width, 0);
  out.height = std::max(height, 0);
  out.data.assign(static_cast<size_t>(out.width) * out.height, 0);
  max_blit(out, old_now_, old_.x, old_.y, 1.0f);
  if (new_mask) max_blit(out, *new_mask, new_x, new_y, new_alpha());
}

void TitleTransition::draw_smoke(Surface& out) const {
  if (!active_ || style_ != TitleTransitionStyle::Smoke) return;
  // Pale smoke, faintly tinted by the old text's colour.
  const Rgb smoke = mix(old_.color, Rgb{0.86f, 0.86f, 0.9f}, 0.65f);
  for (const Particle& p : particles_) {
    const float age = t_ - p.born;
    if (age < 0.0f || age > p.life) continue;
    const float k = age / p.life;
    // Drifts, slows a little, and curls sideways as it rises.
    const float drift = age * (1.0f - 0.35f * k);
    const float curl = std::sin(age * 7.0f + p.x * 0.37f) * 1.5f * scale_ * k;
    const float x = p.x + p.vx * drift + curl;
    const float y = p.y + p.vy * drift;
    const float radius = 0.6f * scale_ + (p.size - 0.6f * scale_) * std::sqrt(k);
    const float alpha = 0.5f * std::pow(1.0f - k, 1.6f) * smoothstep(0.0f, 0.06f, age);
    out.soft_dot(x, y, radius, smoke, alpha, false);
  }
}

}  // namespace captionfx
