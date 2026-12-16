// Text rasterization: Fontconfig picks the font, HarfBuzz shapes, FreeType renders.

#include <captionfx/text.hpp>

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb-ft.h>
#include <hb.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace captionfx {
namespace {

std::string match_font(const std::string& pattern, int* index) {
  std::string path;
  FcPattern* pat = FcNameParse(reinterpret_cast<const FcChar8*>(pattern.c_str()));
  if (!pat) return path;
  FcConfigSubstitute(nullptr, pat, FcMatchPattern);
  FcDefaultSubstitute(pat);
  FcResult result = FcResultNoMatch;
  if (FcPattern* match = FcFontMatch(nullptr, pat, &result)) {
    FcChar8* file = nullptr;
    if (FcPatternGetString(match, FC_FILE, 0, &file) == FcResultMatch && file)
      path = reinterpret_cast<const char*>(file);
    if (FcPatternGetInteger(match, FC_INDEX, 0, index) != FcResultMatch) *index = 0;
    FcPatternDestroy(match);
  }
  FcPatternDestroy(pat);
  return path;
}

class FreetypeText final : public TextRenderer {
 public:
  ~FreetypeText() override {
    for (auto& [id, face] : fallback_faces_) FT_Done_Face(face);
    if (bold_ && bold_ != regular_) FT_Done_Face(bold_);
    if (regular_) FT_Done_Face(regular_);
    if (lib_) FT_Done_FreeType(lib_);
  }

  bool open(std::string_view family) {
    if (FT_Init_FreeType(&lib_)) return false;
    return load_family(family);
  }

  void set_family(std::string_view family) override {
    if (family.empty() || family == family_) return;
    FT_Face old_regular = regular_, old_bold = bold_;
    if (!load_family(family)) {  // keep the previous faces if the new family fails
      // Only the regular face failed: free a bold one that did load.
      if (bold_ && bold_ != old_bold && bold_ != old_regular) FT_Done_Face(bold_);
      regular_ = old_regular;
      bold_ = old_bold;
      return;
    }
    if (old_bold && old_bold != old_regular) FT_Done_Face(old_bold);
    if (old_regular) FT_Done_Face(old_regular);
  }

  bool load_family(std::string_view family) {
    regular_ = load(std::string(family));
    bold_ = load(std::string(family) + ":weight=bold");
    if (!bold_) bold_ = regular_ ? load(std::string(family)) : nullptr;
    if (regular_) family_ = std::string(family);
    fallback_by_char_.clear();
    return regular_ != nullptr;
  }

  AlphaMask render(std::string_view utf8, float pixel_size, bool bold) override {
    AlphaMask mask;
    FT_Face primary = bold && bold_ ? bold_ : regular_;
    if (!primary || utf8.empty()) return mask;
    const auto px = static_cast<FT_UInt>(std::max(4.0f, std::round(pixel_size)));
    if (FT_Set_Pixel_Sizes(primary, 0, px)) return mask;

    // Split into runs by the face that covers each code point (Pango-style fallback).
    struct Run {
      FT_Face face;
      unsigned offset;
      unsigned length;
    };
    std::vector<Run> runs;
    for (size_t i = 0; i < utf8.size();) {
      const size_t start = i;
      const char32_t cp = decode(utf8, i);
      FT_Face face = primary;
      if (cp >= 0x20 && !FT_Get_Char_Index(primary, cp)) face = fallback(cp, bold, primary);
      if (!runs.empty() && runs.back().face == face) runs.back().length += static_cast<unsigned>(i - start);
      else runs.push_back({face, static_cast<unsigned>(start), static_cast<unsigned>(i - start)});
    }

    struct Placed {
      FT_Face face;
      unsigned glyph;
      long x;  // 26.6
      long y_offset;
    };
    std::vector<Placed> glyphs;
    long pen = 0;
    for (const Run& run : runs) {
      if (run.face != primary && FT_Set_Pixel_Sizes(run.face, 0, px)) continue;
      hb_font_t* font = hb_ft_font_create_referenced(run.face);
      hb_buffer_t* buffer = hb_buffer_create();
      hb_buffer_add_utf8(buffer, utf8.data(), static_cast<int>(utf8.size()), run.offset, static_cast<int>(run.length));
      hb_buffer_guess_segment_properties(buffer);
      hb_shape(font, buffer, nullptr, 0);
      unsigned count = 0;
      const hb_glyph_info_t* info = hb_buffer_get_glyph_infos(buffer, &count);
      const hb_glyph_position_t* pos = hb_buffer_get_glyph_positions(buffer, &count);
      for (unsigned g = 0; g < count; ++g) {
        glyphs.push_back({run.face, info[g].codepoint, pen + pos[g].x_offset, pos[g].y_offset});
        pen += pos[g].x_advance;
      }
      hb_buffer_destroy(buffer);
      hb_font_destroy(font);
    }

    // Line metrics come from the primary face so titles share a baseline.
    const int ascender = static_cast<int>(primary->size->metrics.ascender >> 6);
    const int descender = static_cast<int>(-(primary->size->metrics.descender >> 6));
    const int pad = 2;
    mask.width = static_cast<int>(pen >> 6) + pad * 2;
    mask.height = ascender + descender;
    mask.data.assign(static_cast<size_t>(std::max(0, mask.width)) * std::max(0, mask.height), 0);

    for (const Placed& g : glyphs) {
      if (FT_Load_Glyph(g.face, g.glyph, FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT) != 0 ||
          FT_Render_Glyph(g.face->glyph, FT_RENDER_MODE_NORMAL) != 0)
        continue;
      const FT_Bitmap& bm = g.face->glyph->bitmap;
      if (bm.pixel_mode != FT_PIXEL_MODE_GRAY) continue;
      const int ox = static_cast<int>((pad * 64 + g.x) >> 6) + g.face->glyph->bitmap_left;
      const int oy = ascender - g.face->glyph->bitmap_top - static_cast<int>(g.y_offset >> 6);
      for (unsigned y = 0; y < bm.rows; ++y) {
        const int ty = oy + static_cast<int>(y);
        if (ty < 0 || ty >= mask.height) continue;
        for (unsigned x = 0; x < bm.width; ++x) {
          const int tx = ox + static_cast<int>(x);
          if (tx < 0 || tx >= mask.width) continue;
          auto& dst = mask.data[static_cast<size_t>(ty) * mask.width + tx];
          dst = std::max(dst, bm.buffer[y * bm.pitch + x]);
        }
      }
    }
    return mask;
  }

 private:
  /// Decodes one UTF-8 code point at i (advancing i); invalid bytes become U+FFFD.
  static char32_t decode(std::string_view s, size_t& i) {
    const auto b = static_cast<unsigned char>(s[i]);
    int len = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : (b >> 3) == 30 ? 4 : 0;
    if (len == 0 || i + len > s.size()) {
      ++i;
      return 0xFFFD;
    }
    char32_t cp = len == 1 ? b : b & (0x7F >> len);
    for (int k = 1; k < len; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    i += static_cast<size_t>(len);
    return cp;
  }

  /// A scalable face that has cp, found through Fontconfig; falls back to primary.
  FT_Face fallback(char32_t cp, bool bold, FT_Face primary) {
    const auto key = (static_cast<std::uint64_t>(cp) << 1) | (bold ? 1u : 0u);
    if (auto it = fallback_by_char_.find(key); it != fallback_by_char_.end()) return it->second;
    FT_Face result = primary;
    FcPattern* pat = FcPatternCreate();
    FcCharSet* cs = FcCharSetCreate();
    FcCharSetAddChar(cs, static_cast<FcChar32>(cp));
    FcPatternAddCharSet(pat, FC_CHARSET, cs);
    FcPatternAddString(pat, FC_FAMILY, reinterpret_cast<const FcChar8*>(family_.c_str()));
    FcPatternAddBool(pat, FC_SCALABLE, FcTrue);
    if (bold) FcPatternAddInteger(pat, FC_WEIGHT, FC_WEIGHT_BOLD);
    FcConfigSubstitute(nullptr, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res = FcResultNoMatch;
    if (FcFontSet* set = FcFontSort(nullptr, pat, FcFalse, nullptr, &res)) {
      for (int f = 0; f < set->nfont; ++f) {
        FcCharSet* have = nullptr;
        FcChar8* file = nullptr;
        int index = 0;
        if (FcPatternGetCharSet(set->fonts[f], FC_CHARSET, 0, &have) != FcResultMatch ||
            !FcCharSetHasChar(have, static_cast<FcChar32>(cp)) ||
            FcPatternGetString(set->fonts[f], FC_FILE, 0, &file) != FcResultMatch)
          continue;
        FcPatternGetInteger(set->fonts[f], FC_INDEX, 0, &index);
        const std::string id = std::string(reinterpret_cast<const char*>(file)) + "#" + std::to_string(index);
        FT_Face face = nullptr;
        if (auto it = fallback_faces_.find(id); it != fallback_faces_.end()) face = it->second;
        else if (FT_New_Face(lib_, reinterpret_cast<const char*>(file), index, &face) == 0) {
          if (!FT_IS_SCALABLE(face)) {  // e.g. colour emoji bitmaps: can't render as a mask
            FT_Done_Face(face);
            face = nullptr;
          } else {
            fallback_faces_[id] = face;
          }
        }
        if (face && FT_Get_Char_Index(face, cp)) {
          result = face;
          break;
        }
      }
      FcFontSetDestroy(set);
    }
    FcCharSetDestroy(cs);
    FcPatternDestroy(pat);
    fallback_by_char_[key] = result;
    return result;
  }

  FT_Face load(const std::string& pattern) {
    int index = 0;
    const std::string path = match_font(pattern, &index);
    FT_Face face = nullptr;
    if (path.empty() || FT_New_Face(lib_, path.c_str(), index, &face)) return nullptr;
    return face;
  }

  FT_Library lib_ = nullptr;
  FT_Face regular_ = nullptr;
  FT_Face bold_ = nullptr;
  std::string family_;
  std::unordered_map<std::string, FT_Face> fallback_faces_;
  std::unordered_map<std::uint64_t, FT_Face> fallback_by_char_;
};

}  // namespace

std::unique_ptr<TextRenderer> make_text_renderer(std::string_view family) {
  auto text = std::make_unique<FreetypeText>();
  if (!text->open(family)) return nullptr;
  return text;
}

}  // namespace captionfx
