#pragma once

/**
 * @file wav.hpp
 * @brief Minimal RIFF/WAVE reader for offline rendering and tests.
 */

#include <filesystem>
#include <string>
#include <vector>

namespace captionfx {

struct WavData {
  int sample_rate = 0;
  std::vector<float> mono;  ///< Channels averaged, [-1, 1].
};

/// Reads 8/16/24/32-bit PCM or 32-bit float WAVE files.
bool read_wav(const std::filesystem::path& path, WavData& out, std::string* error = nullptr);

}  // namespace captionfx
