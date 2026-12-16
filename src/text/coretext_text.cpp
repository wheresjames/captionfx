// Title text on macOS through Core Text: the system's fonts (and its font cascade for
// scripts a font lacks), grey-scale anti-aliased into a coverage mask. Same layout as the
// FreeType and GDI renderers: pixel_size is the em size, the mask is ascent + descent tall
// (so titles of one size share a baseline) with 2 px on each side.

#include <captionfx/text.hpp>

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <utility>

namespace captionfx {
namespace {

/// Releases a Core Foundation object at the end of its scope.
template <typename T>
class Cf {
 public:
  Cf() = default;
  explicit Cf(T ref) : ref_(ref) {}
  Cf(const Cf&) = delete;
  Cf& operator=(const Cf&) = delete;
  Cf(Cf&& o) noexcept : ref_(std::exchange(o.ref_, nullptr)) {}
  Cf& operator=(Cf&& o) noexcept {
    if (this != &o) {
      reset();
      ref_ = std::exchange(o.ref_, nullptr);
    }
    return *this;
  }
  ~Cf() { reset(); }
  void reset() {
    if (ref_) CFRelease(ref_);
    ref_ = nullptr;
  }
  [[nodiscard]] T get() const { return ref_; }
  explicit operator bool() const { return ref_ != nullptr; }

 private:
  T ref_ = nullptr;
};

Cf<CFStringRef> cf_string(std::string_view s) {
  return Cf<CFStringRef>(CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8*>(s.data()),
                                                 static_cast<CFIndex>(s.size()), kCFStringEncodingUTF8, false));
}

/// Fontconfig-style generic names (the defaults in configs written on Linux) to Mac fonts;
/// "" means the system UI font.
std::string mac_family(std::string_view family) {
  std::string f(family);
  std::transform(f.begin(), f.end(), f.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (f.empty() || f == "sans" || f == "sans-serif" || f == "system-ui" || f == "cantarell" || f == "noto sans" ||
      f == "dejavu sans" || f == "ubuntu" || f == "segoe ui")
    return {};
  if (f == "serif") return "Times New Roman";
  if (f == "monospace" || f == "mono") return "Menlo";
  return std::string(family);
}

class CoreTextText final : public TextRenderer {
 public:
  void set_family(std::string_view family) override {
    std::string f = mac_family(family);
    if (f == family_ && !fonts_.empty()) return;
    family_ = std::move(f);
    fonts_.clear();
  }

  AlphaMask render(std::string_view utf8, float pixel_size, bool bold) override {
    AlphaMask mask;
    if (utf8.empty()) return mask;
    const CGFloat px = std::max<CGFloat>(4.0, std::round(pixel_size));
    CTFontRef font = this->font(px, bold);
    if (!font) return mask;
    Cf<CFStringRef> text = cf_string(utf8);
    if (!text) return mask;

    const void* keys[] = {kCTFontAttributeName, kCTForegroundColorFromContextAttributeName};
    const void* values[] = {font, kCFBooleanTrue};
    Cf<CFDictionaryRef> attrs(CFDictionaryCreate(nullptr, keys, values, 2, &kCFTypeDictionaryKeyCallBacks,
                                                 &kCFTypeDictionaryValueCallBacks));
    Cf<CFAttributedStringRef> attributed(CFAttributedStringCreate(nullptr, text.get(), attrs.get()));
    Cf<CTLineRef> line(CTLineCreateWithAttributedString(attributed.get()));
    if (!line) return mask;

    const CGFloat ascent = std::ceil(CTFontGetAscent(font));
    const CGFloat descent = std::ceil(CTFontGetDescent(font));
    const double advance = CTLineGetTypographicBounds(line.get(), nullptr, nullptr, nullptr);
    // Italic and bold glyphs reach past their advance; anti-aliasing adds a pixel.
    const int overhang = static_cast<int>(px / 6) + 1;
    const int pad = 2;
    mask.width = static_cast<int>(std::ceil(advance)) + overhang + pad * 2;
    mask.height = static_cast<int>(ascent + descent);
    if (mask.width <= 0 || mask.height <= 0) return {};

    // An 8-bit grey canvas: white text on black, so each byte is the coverage.
    mask.data.assign(static_cast<size_t>(mask.width) * mask.height, 0);
    Cf<CGColorSpaceRef> grey(CGColorSpaceCreateDeviceGray());
    Cf<CGContextRef> ctx(CGBitmapContextCreate(mask.data.data(), static_cast<size_t>(mask.width),
                                               static_cast<size_t>(mask.height), 8,
                                               static_cast<size_t>(mask.width), grey.get(), kCGImageAlphaNone));
    if (!ctx) return {};
    CGContextSetGrayFillColor(ctx.get(), 1.0, 1.0);
    CGContextSetAllowsAntialiasing(ctx.get(), true);
    CGContextSetShouldAntialias(ctx.get(), true);
    CGContextSetAllowsFontSmoothing(ctx.get(), false);  // coverage, not LCD-style smoothing
    CGContextSetShouldSmoothFonts(ctx.get(), false);
    // Core Graphics' origin is bottom-left: the baseline sits `descent` above the bottom.
    CGContextSetTextPosition(ctx.get(), pad, descent);
    CTLineDraw(line.get(), ctx.get());
    CGContextFlush(ctx.get());
    // The bitmap's first row is the top of the image, as AlphaMask wants.
    return mask;
  }

 private:
  CTFontRef font(CGFloat px, bool bold) {
    const auto key = std::make_pair(static_cast<int>(px), bold);
    if (auto it = fonts_.find(key); it != fonts_.end()) return it->second.get();
    Cf<CTFontRef> base;
    if (family_.empty()) {
      base = Cf<CTFontRef>(CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, px, nullptr));
    } else {
      Cf<CFStringRef> name = cf_string(family_);
      base = Cf<CTFontRef>(CTFontCreateWithName(name.get(), px, nullptr));
    }
    if (!base) return nullptr;
    Cf<CTFontRef> f;
    if (bold) f = Cf<CTFontRef>(CTFontCreateCopyWithSymbolicTraits(base.get(), px, nullptr, kCTFontTraitBold,
                                                                   kCTFontTraitBold));
    if (!f) f = std::move(base);
    CTFontRef out = f.get();
    fonts_.emplace(key, std::move(f));
    return out;
  }

  std::string family_;  ///< "" = the system font.
  std::map<std::pair<int, bool>, Cf<CTFontRef>> fonts_;
};

}  // namespace

std::unique_ptr<TextRenderer> make_text_renderer(std::string_view family) {
  auto text = std::make_unique<CoreTextText>();
  text->set_family(family);
  return text;
}

}  // namespace captionfx
