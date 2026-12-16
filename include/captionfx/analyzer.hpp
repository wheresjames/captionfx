#pragma once

/**
 * @file analyzer.hpp
 * @brief Turns a mono PCM stream into waveform, spectrum, level and beat data.
 */

#include <captionfx/mood.hpp>
#include <captionfx/triple_buffer.hpp>

#include <atomic>
#include <complex>
#include <cstdint>
#include <span>
#include <vector>

namespace captionfx {

/// In-place iterative radix-2 FFT; data.size() must be a power of two.
void fft(std::span<std::complex<float>> data);
/// Spectrum of a real signal (in.size() a power of two >= 4): out[0..n/2], through one
/// complex FFT of half the size (about twice as fast as fft() on the same samples). work
/// is scratch space of at least n/2 values.
void real_fft(std::span<const float> in, std::span<std::complex<float>> out, std::span<std::complex<float>> work);

/// Snapshot of the analysed audio, published once per analysis hop.
struct AudioFrame {
  static constexpr int kWaveformSize = 512;
  static constexpr int kBands = 64;

  float waveform[kWaveformSize] = {};  ///< Most recent samples, auto-gained to roughly [-1, 1].
  float spectrum[kBands] = {};         ///< Log-spaced bands, 0..1 with attack/release smoothing.
  float level = 0.0f;                  ///< Smoothed loudness, 0..1.
  float peak = 0.0f;                   ///< Peak-hold of level with slow release, 0..1.
  bool beat = false;                   ///< True for the hop in which an onset was detected.
  std::uint64_t beat_count = 0;        ///< Total onsets; lets slower consumers notice missed beats.
  bool silent = true;                  ///< No meaningful signal for the last ~second.
  /// Title Toy's excitement, 0..1: the waveform's peak-to-peak range under an automatic gain
  /// that drops within a quarter second when the music gets louder and recovers over ~30 s, so
  /// it is loudness against the song's recent level: calm passages low, big ones high.
  float excite = 0.0f;
  /// Both channels at the top of that range right now: a hit that overshoots (Title Toy
  /// turned white then). shock_count counts the times it started.
  bool shock = false;
  std::uint64_t shock_count = 0;
  /// The song's mood (mood.hpp), for the parts asked for with Analyzer::set_needs.
  MoodFrame mood;
  std::uint64_t sequence = 0;          ///< Increments with every publish.

  /// Winamp-style buffers for the classic Title Toy effects (filled when enabled):
  /// 576 signed 8-bit samples and 576 unsigned 8-bit linear spectrum bins per channel.
  static constexpr int kClassicSamples = 576;
  std::int8_t classic_wave[2][kClassicSamples] = {};
  std::uint8_t classic_spectrum[2][kClassicSamples] = {};
};

/**
 * Streaming analyser. push() may be called from an audio thread; latest() from
 * any one other thread. Analysis runs every hop (~10 ms) on the pushing thread.
 */
class Analyzer {
 public:
  static constexpr int kFftSize = 2048;
  static constexpr int kHop = 512;

  explicit Analyzer(int sample_rate = 48000);

  void set_sample_rate(int sample_rate);
  [[nodiscard]] int sample_rate() const { return sample_rate_; }
  /// Input gain multiplier applied before analysis (user "sensitivity").
  void set_sensitivity(float sensitivity) { sensitivity_.store(sensitivity, std::memory_order_relaxed); }

  /// Mono samples (classic buffers see the same signal on both channels).
  void push(std::span<const float> mono);
  /// Interleaved samples with `channels` channels; the first two feed the classic buffers.
  void push_interleaved(std::span<const float> samples, int channels);
  /// Enables the Winamp-style classic buffers (two extra FFTs per hop).
  void set_classic(bool enabled) { classic_.store(enabled, std::memory_order_relaxed); }
  /// The mood analysis to run (AnalysisNeeds bits; the active effect's `@needs`). Only these
  /// parts are computed; the rest of AudioFrame::mood keeps its last values.
  void set_needs(unsigned needs) { needs_.store(needs, std::memory_order_relaxed); }
  [[nodiscard]] unsigned needs() const { return needs_.load(std::memory_order_relaxed); }
  /// Latest published frame (copy).
  [[nodiscard]] AudioFrame latest() { return output_.read(); }

 private:
  void add_sample(float left, float right);
  void analyse();
  void analyse_classic();
  void analyse_excitement();

  int sample_rate_;
  std::atomic<bool> classic_{false};
  std::atomic<unsigned> needs_{0};
  MoodAnalyzer mood_;
  static constexpr int kClassicFft = 1024;
  std::vector<float> classic_ring_[2];
  std::vector<std::complex<float>> classic_bins_;
  std::vector<float> classic_windowed_;
  std::vector<float> classic_window_;
  std::atomic<float> sensitivity_{1.0f};
  std::vector<float> ring_;
  size_t ring_pos_ = 0;
  int pending_ = 0;
  std::vector<float> window_;
  std::vector<std::complex<float>> bins_;  ///< 0..N/2
  std::vector<float> windowed_;
  std::vector<std::complex<float>> fft_work_;
  std::vector<int> band_edges_;
  std::vector<float> band_tilt_db_;  ///< +3 dB/octave around 1 kHz, offsets music's pink slope.
  std::vector<float> prev_mag_;
  std::vector<float> flux_history_;
  size_t flux_pos_ = 0;
  float wave_gain_ = 1.0f;
  float excite_gain_[2] = {1.0f, 1.0f};  ///< Title Toy's automatic gain per channel.
  float spectrum_ref_ = 1e-3f;
  int silent_hops_ = 1000;
  int hops_since_beat_ = 1000;
  AudioFrame state_;
  TripleBuffer<AudioFrame> output_;
};

/// Synthesizes a deterministic music-like test signal (bass pulse plus chords).
std::vector<float> synth_test_signal(int sample_rate, float seconds, std::uint32_t seed = 1);

}  // namespace captionfx
