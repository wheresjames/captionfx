#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace captionfx {

/// Writes an 8-bit RGB PNG using stored (uncompressed) deflate blocks: no zlib needed.
bool write_png_rgb(const std::string& path, int width, int height, const std::vector<std::uint8_t>& rgb,
                   std::string* error);

}  // namespace captionfx
