#include <captionfx/surface.hpp>

#include <algorithm>
#include <cmath>

namespace captionfx {

void Surface::resize(int width, int height) {
  width_ = std::max(0, width);
  height_ = std::max(0, height);
  pixels_.assign(static_cast<size_t>(width_) * height_, Rgba{});
}

void Surface::clear(Rgba value) { std::fill(pixels_.begin(), pixels_.end(), value); }

void Surface::scale(float factor) {
  if (factor >= 1.0f) return;
  factor = std::max(0.0f, factor);
  for (auto& p : pixels_) {  // straight-line so the compiler vectorizes it
    p.r *= factor;
    p.g *= factor;
    p.b *= factor;
    p.a *= factor;
  }
  // Flush nearly transparent pixels now and then so slow fades never reach denormals.
  if (++scale_calls_ % 16 == 0)
    for (auto& p : pixels_)
      if (p.a < 1.0f / 1024.0f) p = {};
}

void Surface::blend(int x, int y, Rgb c, float alpha) {
  if (x < 0 || y < 0 || x >= width_ || y >= height_ || alpha <= 0.0f) return;
  alpha = std::min(alpha, 1.0f);
  Rgba& p = at(x, y);
  const float inv = 1.0f - alpha;
  p.r = c.r * alpha + p.r * inv;
  p.g = c.g * alpha + p.g * inv;
  p.b = c.b * alpha + p.b * inv;
  p.a = alpha + p.a * inv;
}

void Surface::add(int x, int y, Rgb c, float alpha) {
  if (x < 0 || y < 0 || x >= width_ || y >= height_ || alpha <= 0.0f) return;
  Rgba& p = at(x, y);
  p.r = std::min(1.0f, p.r + c.r * alpha);
  p.g = std::min(1.0f, p.g + c.g * alpha);
  p.b = std::min(1.0f, p.b + c.b * alpha);
  p.a = std::min(1.0f, p.a + alpha);
  // Keep the premultiplied invariant (colour <= alpha).
  p.r = std::min(p.r, p.a);
  p.g = std::min(p.g, p.a);
  p.b = std::min(p.b, p.a);
}

void Surface::fill_rect(float x0, float y0, float x1, float y1, Rgb c, float alpha) {
  if (x1 < x0) std::swap(x0, x1);
  if (y1 < y0) std::swap(y0, y1);
  const int ix0 = std::max(0, static_cast<int>(std::floor(x0)));
  const int iy0 = std::max(0, static_cast<int>(std::floor(y0)));
  const int ix1 = std::min(width_, static_cast<int>(std::ceil(x1)));
  const int iy1 = std::min(height_, static_cast<int>(std::ceil(y1)));
  for (int y = iy0; y < iy1; ++y) {
    const float cy = std::min(y1, y + 1.0f) - std::max(y0, static_cast<float>(y));
    for (int x = ix0; x < ix1; ++x) {
      const float cx = std::min(x1, x + 1.0f) - std::max(x0, static_cast<float>(x));
      blend(x, y, c, alpha * cx * cy);
    }
  }
}

void Surface::draw_line(float x0, float y0, float x1, float y1, float thickness, Rgb c,
                        float alpha) {
  // Distance-field rasterization over the bounding box: simple and exactly AA.
  const float half = std::max(0.5f, thickness * 0.5f);
  const int bx0 = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - half - 1)));
  const int by0 = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - half - 1)));
  const int bx1 = std::min(width_ - 1, static_cast<int>(std::ceil(std::max(x0, x1) + half + 1)));
  const int by1 = std::min(height_ - 1, static_cast<int>(std::ceil(std::max(y0, y1) + half + 1)));
  const float dx = x1 - x0;
  const float dy = y1 - y0;
  const float len2 = dx * dx + dy * dy;
  for (int y = by0; y <= by1; ++y) {
    for (int x = bx0; x <= bx1; ++x) {
      const float px = x + 0.5f - x0;
      const float py = y + 0.5f - y0;
      float t = len2 > 0.0f ? (px * dx + py * dy) / len2 : 0.0f;
      t = std::clamp(t, 0.0f, 1.0f);
      const float ex = px - t * dx;
      const float ey = py - t * dy;
      const float d = std::sqrt(ex * ex + ey * ey);
      const float cov = std::clamp(half + 0.5f - d, 0.0f, 1.0f);
      if (cov > 0.0f) blend(x, y, c, alpha * cov);
    }
  }
}

void Surface::soft_dot(float cx, float cy, float radius, Rgb c, float alpha, bool additive) {
  radius = std::max(0.5f, radius);
  const float reach = radius * 2.5f;
  const int x0 = std::max(0, static_cast<int>(cx - reach));
  const int y0 = std::max(0, static_cast<int>(cy - reach));
  const int x1 = std::min(width_ - 1, static_cast<int>(cx + reach));
  const int y1 = std::min(height_ - 1, static_cast<int>(cy + reach));
  const float inv = 1.0f / (radius * radius);
  for (int y = y0; y <= y1; ++y) {
    for (int x = x0; x <= x1; ++x) {
      const float ddx = x + 0.5f - cx;
      const float ddy = y + 0.5f - cy;
      const float a = alpha * std::exp(-0.693f * (ddx * ddx + ddy * ddy) * inv);
      if (a < 1.0f / 512.0f) continue;
      if (additive) add(x, y, c, a);
      else blend(x, y, c, a);
    }
  }
}

void Surface::draw_mask(const AlphaMask& mask, int ox, int oy, Rgb c, float alpha,
                        bool additive) {
  for (int y = 0; y < mask.height; ++y) {
    const int ty = oy + y;
    if (ty < 0 || ty >= height_) continue;
    for (int x = 0; x < mask.width; ++x) {
      const std::uint8_t m = mask.data[static_cast<size_t>(y) * mask.width + x];
      if (!m) continue;
      const float a = alpha * (m / 255.0f);
      if (additive) add(ox + x, ty, c, a);
      else blend(ox + x, ty, c, a);
    }
  }
}

Rgba Surface::sample_bilinear(float x, float y) const {
  x -= 0.5f;
  y -= 0.5f;
  const int ix = static_cast<int>(std::floor(x));
  const int iy = static_cast<int>(std::floor(y));
  const float fx = x - ix;
  const float fy = y - iy;
  Rgba out{};
  auto tap = [&](int sx, int sy, float w) {
    if (sx < 0 || sy < 0 || sx >= width_ || sy >= height_ || w <= 0.0f) return;
    const Rgba& p = pixels_[static_cast<size_t>(sy) * width_ + sx];
    out.r += p.r * w;
    out.g += p.g * w;
    out.b += p.b * w;
    out.a += p.a * w;
  };
  tap(ix, iy, (1 - fx) * (1 - fy));
  tap(ix + 1, iy, fx * (1 - fy));
  tap(ix, iy + 1, (1 - fx) * fy);
  tap(ix + 1, iy + 1, fx * fy);
  return out;
}

void Surface::shift(float dx, float dy) {
  if (dx == 0.0f && dy == 0.0f) return;
  scratch_.resize(pixels_.size());
  const bool integral = dx == std::floor(dx) && dy == std::floor(dy);
  for (int y = 0; y < height_; ++y) {
    for (int x = 0; x < width_; ++x) {
      Rgba v{};
      if (integral) {
        const int sx = x - static_cast<int>(dx);
        const int sy = y - static_cast<int>(dy);
        if (sx >= 0 && sy >= 0 && sx < width_ && sy < height_) v = at(sx, sy);
      } else {
        v = sample_bilinear(x + 0.5f - dx, y + 0.5f - dy);
      }
      scratch_[static_cast<size_t>(y) * width_ + x] = v;
    }
  }
  pixels_.swap(scratch_);
}

void Surface::zoom(float cx, float cy, float zoom) {
  if (zoom <= 0.0f || zoom == 1.0f) return;
  scratch_.resize(pixels_.size());
  const float inv = 1.0f / zoom;
  for (int y = 0; y < height_; ++y) {
    for (int x = 0; x < width_; ++x) {
      const float sx = cx + (x + 0.5f - cx) * inv;
      const float sy = cy + (y + 0.5f - cy) * inv;
      scratch_[static_cast<size_t>(y) * width_ + x] = sample_bilinear(sx, sy);
    }
  }
  pixels_.swap(scratch_);
}

void Surface::composite(const Surface& src, float opacity) {
  if (src.width_ != width_ || src.height_ != height_) return;
  for (size_t i = 0; i < pixels_.size(); ++i) {
    const Rgba& s = src.pixels_[i];
    Rgba& d = pixels_[i];
    const float sa = s.a * opacity;
    const float inv = 1.0f - sa;
    d.r = s.r * opacity + d.r * inv;
    d.g = s.g * opacity + d.g * inv;
    d.b = s.b * opacity + d.b * inv;
    d.a = sa + d.a * inv;
  }
}

void Surface::assign_over(const Surface& src, Rgba bg) {
  width_ = src.width_;
  height_ = src.height_;
  pixels_.resize(src.pixels_.size());
  for (size_t i = 0; i < pixels_.size(); ++i) {
    const Rgba& p = src.pixels_[i];
    const float inv = 1.0f - p.a;
    pixels_[i] = {p.r + bg.r * inv, p.g + bg.g * inv, p.b + bg.b * inv, p.a + bg.a * inv};
  }
}

void Surface::to_argb32(std::span<std::uint32_t> out, float opacity) const {
  const size_t n = std::min(out.size(), pixels_.size());
  const float k = clamp01(opacity) * 255.0f;
  const Rgba* in = pixels_.data();
  std::uint32_t* dst = out.data();
  // Written with plain min/max and int32 conversion so the loop vectorizes; colour
  // is clamped to alpha so the compositor never sees invalid premultiplied data.
  for (size_t i = 0; i < n; ++i) {
    const float a = std::min(std::max(in[i].a * k, 0.0f), 255.0f);
    const float r = std::min(std::max(in[i].r * k, 0.0f), a);
    const float g = std::min(std::max(in[i].g * k, 0.0f), a);
    const float b = std::min(std::max(in[i].b * k, 0.0f), a);
    const auto ai = static_cast<std::int32_t>(a + 0.5f);
    const auto ri = static_cast<std::int32_t>(r + 0.5f);
    const auto gi = static_cast<std::int32_t>(g + 0.5f);
    const auto bi = static_cast<std::int32_t>(b + 0.5f);
    dst[i] = static_cast<std::uint32_t>((ai << 24) | (ri << 16) | (gi << 8) | bi);
  }
}

std::uint64_t Surface::hash() const {
  std::uint64_t h = 1469598103934665603ull;
  auto mixin = [&h](std::uint8_t byte) {
    h ^= byte;
    h *= 1099511628211ull;
  };
  for (const Rgba& p : pixels_) {
    for (float v : {p.r, p.g, p.b, p.a}) mixin(static_cast<std::uint8_t>(std::lround(clamp01(v) * 255.0f)));
  }
  return h;
}

AlphaMask blur_mask(const AlphaMask& mask, int radius, int padding) {
  AlphaMask out;
  out.width = mask.width + padding * 2;
  out.height = mask.height + padding * 2;
  if (out.width <= 0 || out.height <= 0) return out;
  std::vector<float> a(static_cast<size_t>(out.width) * out.height, 0.0f);
  for (int y = 0; y < mask.height; ++y)
    for (int x = 0; x < mask.width; ++x)
      a[static_cast<size_t>(y + padding) * out.width + x + padding] =
          mask.data[static_cast<size_t>(y) * mask.width + x] / 255.0f;
  if (radius > 0) {
    std::vector<float> tmp(a.size());
    const float norm = 1.0f / (2 * radius + 1);
    for (int pass = 0; pass < 3; ++pass) {
      for (int y = 0; y < out.height; ++y) {  // horizontal
        float sum = 0;
        for (int x = -radius; x <= radius; ++x)
          if (x >= 0 && x < out.width) sum += a[static_cast<size_t>(y) * out.width + x];
        for (int x = 0; x < out.width; ++x) {
          tmp[static_cast<size_t>(y) * out.width + x] = sum * norm;
          const int add = x + radius + 1;
          const int sub = x - radius;
          if (add < out.width) sum += a[static_cast<size_t>(y) * out.width + add];
          if (sub >= 0) sum -= a[static_cast<size_t>(y) * out.width + sub];
        }
      }
      for (int x = 0; x < out.width; ++x) {  // vertical
        float sum = 0;
        for (int y = -radius; y <= radius; ++y)
          if (y >= 0 && y < out.height) sum += tmp[static_cast<size_t>(y) * out.width + x];
        for (int y = 0; y < out.height; ++y) {
          a[static_cast<size_t>(y) * out.width + x] = sum * norm;
          const int add = y + radius + 1;
          const int sub = y - radius;
          if (add < out.height) sum += tmp[static_cast<size_t>(add) * out.width + x];
          if (sub >= 0) sum -= tmp[static_cast<size_t>(sub) * out.width + x];
        }
      }
    }
  }
  out.data.resize(a.size());
  for (size_t i = 0; i < a.size(); ++i)
    out.data[i] = static_cast<std::uint8_t>(std::lround(clamp01(a[i]) * 255.0f));
  return out;
}

}  // namespace captionfx
