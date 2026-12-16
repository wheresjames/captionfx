#pragma once

/**
 * @file test_signals.hpp
 * @brief Standard test signals: a fixed, synthesized reference for the audio analysis.
 *
 * Each signal is generated deterministically (no files, nothing licensed), so the mood
 * analysis is tuned and tested against the same reference everywhere: the unit tests,
 * `captionfx-render --signal NAME`, and `captionfx-render --trace --signal NAME`. They are
 * caricatures of musical situations (a soft ballad, loud rock, speech, a build and drop),
 * clear enough that the analysis must tell them apart.
 */

#include <span>
#include <string_view>
#include <vector>

namespace captionfx {

struct TestSignalInfo {
  std::string_view id;
  std::string_view description;
  float seconds;
};

/// Every standard test signal.
std::span<const TestSignalInfo> test_signals();

/// Mono samples of test signal `id` at `sample_rate`, in [-1, 1]; empty for an unknown id.
std::vector<float> make_test_signal(std::string_view id, int sample_rate);

}  // namespace captionfx
