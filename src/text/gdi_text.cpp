// Title text on Windows through GDI: the system's fonts (and its font linking for scripts
// a font lacks), grey-scale anti-aliased into a coverage mask. Same layout as the FreeType
// renderer: pixel_size is the em size, the mask is ascent + descent tall (so titles of one
// size share a baseline) with 2 px on each side.

#include <captionfx/text.hpp>

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <tuple>

namespace captionfx {
namespace {

std::wstring widen(std::string_view s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring out(static_cast<size_t>(std::max(0, n)), L'\0');
  if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
  return out;
}

/// Fontconfig-style generic names (the defaults in configs written on Linux) to Windows fonts.
std::wstring windows_family(std::string_view family) {
  std::string f(family);
  std::transform(f.begin(), f.end(), f.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (f.empty() || f == "sans" || f == "sans-serif" || f == "system-ui" || f == "cantarell" || f == "noto sans" ||
      f == "dejavu sans" || f == "ubuntu")
    return L"Segoe UI";
  if (f == "serif") return L"Times New Roman";
  if (f == "monospace" || f == "mono") return L"Consolas";
  return widen(family);
}

class GdiText final : public TextRenderer {
 public:
  GdiText() : dc_(CreateCompatibleDC(nullptr)) {}
  ~GdiText() override {
    for (auto& [key, font] : fonts_) DeleteObject(font);
    if (bitmap_) DeleteObject(bitmap_);
    if (dc_) DeleteDC(dc_);
  }
  GdiText(const GdiText&) = delete;
  GdiText& operator=(const GdiText&) = delete;

  [[nodiscard]] bool ok() const { return dc_ != nullptr; }

  void set_family(std::string_view family) override {
    std::wstring f = windows_family(family);
    if (f == family_) return;
    family_ = std::move(f);
    for (auto& [key, font] : fonts_) DeleteObject(font);
    fonts_.clear();
  }

  AlphaMask render(std::string_view utf8, float pixel_size, bool bold) override {
    AlphaMask mask;
    const std::wstring text = widen(utf8);
    if (text.empty()) return mask;
    const int px = static_cast<int>(std::max(4.0f, std::round(pixel_size)));
    HFONT font = this->font(px, bold);
    if (!font) return mask;
    SelectObject(dc_, font);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc_, &tm);
    SIZE extent{};
    GetTextExtentPoint32W(dc_, text.c_str(), static_cast<int>(text.size()), &extent);
    // Italic and bold glyphs reach past their advance; anti-aliasing adds a pixel.
    const int overhang = std::max<int>(tm.tmOverhang, px / 6) + 1;
    const int pad = 2;
    mask.width = static_cast<int>(extent.cx) + overhang + pad * 2;
    mask.height = static_cast<int>(tm.tmAscent + tm.tmDescent);
    if (mask.width <= 0 || mask.height <= 0) return {};

    std::uint32_t* bits = canvas(mask.width, mask.height);
    if (!bits) return {};
    std::fill_n(bits, static_cast<size_t>(canvas_w_) * canvas_h_, 0u);
    SelectObject(dc_, bitmap_);
    SetBkMode(dc_, TRANSPARENT);
    SetTextColor(dc_, RGB(255, 255, 255));
    SetTextAlign(dc_, TA_TOP | TA_LEFT | TA_NOUPDATECP);
    ExtTextOutW(dc_, pad, 0, 0, nullptr, text.c_str(), static_cast<UINT>(text.size()), nullptr);
    GdiFlush();

    // White on black, grey-scale anti-aliased: any channel is the coverage.
    mask.data.resize(static_cast<size_t>(mask.width) * mask.height);
    for (int y = 0; y < mask.height; ++y) {
      const std::uint32_t* row = bits + static_cast<size_t>(y) * canvas_w_;
      for (int x = 0; x < mask.width; ++x)
        mask.data[static_cast<size_t>(y) * mask.width + x] = static_cast<std::uint8_t>((row[x] >> 8) & 0xff);
    }
    return mask;
  }

 private:
  HFONT font(int px, bool bold) {
    const auto key = std::make_tuple(px, bold);
    if (auto it = fonts_.find(key); it != fonts_.end()) return it->second;
    // Grey-scale anti-aliasing (not ClearType): the mask is coverage, not per-channel colour.
    HFONT f = CreateFontW(-px, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                          family_.c_str());
    if (f) fonts_[key] = f;
    return f;
  }

  /// A top-down 32-bit DIB at least w x h, selected into dc_; its pixels.
  std::uint32_t* canvas(int w, int h) {
    if (bitmap_ && w <= canvas_w_ && h <= canvas_h_) return bits_;
    if (bitmap_) DeleteObject(bitmap_);
    canvas_w_ = std::max(w, canvas_w_);
    canvas_h_ = std::max(h, canvas_h_);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = canvas_w_;
    bi.bmiHeader.biHeight = -canvas_h_;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    bitmap_ = CreateDIBSection(dc_, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    bits_ = static_cast<std::uint32_t*>(bits);
    if (!bitmap_) canvas_w_ = canvas_h_ = 0;
    return bits_;
  }

  HDC dc_ = nullptr;
  HBITMAP bitmap_ = nullptr;
  std::uint32_t* bits_ = nullptr;
  int canvas_w_ = 0;
  int canvas_h_ = 0;
  std::wstring family_ = L"Segoe UI";
  std::map<std::tuple<int, bool>, HFONT> fonts_;
};

}  // namespace

std::unique_ptr<TextRenderer> make_text_renderer(std::string_view family) {
  auto text = std::make_unique<GdiText>();
  if (!text->ok()) return nullptr;
  text->set_family(family);
  return text;
}

}  // namespace captionfx
