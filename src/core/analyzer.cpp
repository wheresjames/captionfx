#include <captionfx/analyzer.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace captionfx {

namespace {

/// w_N^j = exp(-2 pi i j / N) for the largest N asked for so far; every smaller power of two
/// reads it with a stride, so alternating sizes (main and classic spectra) never rebuild it.
/// One table per thread: analysis runs on the audio thread.
std::span<const std::complex<float>> twiddle_table(size_t n) {
  thread_local std::vector<std::complex<float>> table;
  thread_local size_t size = 0;
  if (n > size) {
    size = n;
    table.resize(n / 2);
    for (size_t k = 0; k < n / 2; ++k) {
      const double a = -2.0 * std::numbers::pi * static_cast<double>(k) / static_cast<double>(n);
      table[k] = {static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a))};
    }
  }
  return {table.data(), size / 2};
}

}  // namespace

void fft(std::span<std::complex<float>> data) {
  const size_t n = data.size();
  if (n < 2) return;
  for (size_t i = 1, j = 0; i < n; ++i) {  // bit reversal
    size_t bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(data[i], data[j]);
  }
  const auto table = twiddle_table(n);
  const size_t big = table.size() * 2;  // the table's own transform size
  for (size_t len = 2; len <= n; len <<= 1) {
    const size_t half = len / 2, step = big / len;
    // Each twiddle once per stage, applied across the whole transform.
    for (size_t k = 0; k < half; ++k) {
      const std::complex<float> w = table[k * step];
      for (size_t i = k; i < n; i += len) {
        // Plain float multiply: std::complex operator* adds Annex G inf/NaN handling.
        const std::complex<float> u = data[i];
        const std::complex<float> x = data[i + half];
        const std::complex<float> v(x.real() * w.real() - x.imag() * w.imag(),
                                    x.real() * w.imag() + x.imag() * w.real());
        data[i] = u + v;
        data[i + half] = u - v;
      }
    }
  }
}

void real_fft(std::span<const float> in, std::span<std::complex<float>> out, std::span<std::complex<float>> work) {
  // Pack pairs of samples into one complex FFT of half the size, then separate the even
  // and odd halves' spectra: X[k] = E[k] + w_N^k O[k].
  const size_t n = in.size(), m = n / 2;
  for (size_t i = 0; i < m; ++i) work[i] = {in[2 * i], in[2 * i + 1]};
  fft(work.first(m));
  const auto table = twiddle_table(n);
  const size_t step = table.size() * 2 / n;
  for (size_t k = 0; k <= m; ++k) {
    const std::complex<float> z = work[k % m], zc = std::conj(work[(m - k) % m]);
    const std::complex<float> even = 0.5f * (z + zc);
    const std::complex<float> diff = z - zc;
    const std::complex<float> odd(0.5f * diff.imag(), -0.5f * diff.real());  // (z - zc) / 2i
    const std::complex<float> w = k < m ? table[k * step] : std::complex<float>(-1.0f, 0.0f);
    out[k] = {even.real() + odd.real() * w.real() - odd.imag() * w.imag(),
              even.imag() + odd.real() * w.imag() + odd.imag() * w.real()};
  }
}

namespace {
constexpr int kFluxHistory = 43;  // ~0.5 s of hops at 48 kHz
float to_db(float v) { return 20.0f * std::log10(std::max(v, 1e-9f)); }
}  // namespace

Analyzer::Analyzer(int sample_rate)
    : sample_rate_(sample_rate),
      ring_(kFftSize, 0.0f),
      window_(kFftSize),
      bins_(kFftSize / 2 + 1),
      windowed_(kFftSize),
      fft_work_(kFftSize / 2),
      prev_mag_(kFftSize / 2 + 1, 0.0f),
      flux_history_(kFluxHistory, 0.0f) {
  classic_bins_.resize(kClassicFft / 2 + 1);
  classic_windowed_.resize(kClassicFft);
  classic_window_.resize(kClassicFft);
  for (auto& ring : classic_ring_) ring.assign(kClassicFft, 0.0f);
  for (int i = 0; i < kClassicFft; ++i)
    classic_window_[i] = 0.5f - 0.5f * std::cos(2.0f * std::numbers::pi_v<float> * i / (kClassicFft - 1));
  for (int i = 0; i < kFftSize; ++i)
    window_[i] = 0.5f - 0.5f * std::cos(2.0f * std::numbers::pi_v<float> * i / (kFftSize - 1));
  set_sample_rate(sample_rate);
}

void Analyzer::set_sample_rate(int sample_rate) {
  sample_rate_ = std::max(8000, sample_rate);
  const float nyquist = sample_rate_ * 0.5f;
  const float lo = 40.0f;
  const float hi = std::min(16000.0f, nyquist * 0.95f);
  const float bin_hz = static_cast<float>(sample_rate_) / kFftSize;
  band_edges_.assign(AudioFrame::kBands + 1, 0);
  band_tilt_db_.assign(AudioFrame::kBands, 0.0f);
  for (int i = 0; i < AudioFrame::kBands; ++i) {
    const float center = lo * std::pow(hi / lo, (i + 0.5f) / AudioFrame::kBands);
    band_tilt_db_[i] = 3.0f * std::log2(center / 1000.0f);
  }
  int prev = 0;
  for (int i = 0; i <= AudioFrame::kBands; ++i) {
    const float f = lo * std::pow(hi / lo, static_cast<float>(i) / AudioFrame::kBands);
    int bin = static_cast<int>(std::lround(f / bin_hz));
    if (i > 0) bin = std::max(bin, prev + 1);  // every band owns at least one bin
    bin = std::min(bin, kFftSize / 2);
    band_edges_[i] = bin;
    prev = bin;
  }
}

void Analyzer::push(std::span<const float> mono) {
  for (float v : mono) add_sample(v, v);
}

void Analyzer::push_interleaved(std::span<const float> samples, int channels) {
  if (channels <= 0) return;
  const size_t frames = samples.size() / static_cast<size_t>(channels);
  for (size_t f = 0; f < frames; ++f) {
    const float l = samples[f * channels];
    const float r = channels > 1 ? samples[f * channels + 1] : l;
    add_sample(l, r);
  }
}

namespace {
/// A sample as the analysis may take it: finite and within a range no real audio exceeds.
/// One NaN would otherwise stay in every smoothed value for good, and an infinity in the
/// spectrum's reference level.
float sane(float v) { return std::isfinite(v) ? std::clamp(v, -16.0f, 16.0f) : 0.0f; }
}  // namespace

void Analyzer::add_sample(float left, float right) {
  const float gain = sensitivity_.load(std::memory_order_relaxed);
  left = sane(left * gain);
  right = sane(right * gain);
  // ring_pos_ indexes all rings; the classic rings are the newest kClassicFft samples.
  ring_[ring_pos_] = 0.5f * (left + right);
  const size_t cpos = ring_pos_ % kClassicFft;
  classic_ring_[0][cpos] = left;
  classic_ring_[1][cpos] = right;
  ring_pos_ = (ring_pos_ + 1) % ring_.size();
  if (++pending_ >= kHop) {
    pending_ = 0;
    analyse();
  }
}

void Analyzer::analyse() {
  const size_t n = ring_.size();
  // Hop loudness and silence tracking.
  float sum2 = 0.0f;
  float maxabs = 0.0f;
  for (int i = 0; i < kHop; ++i) {
    const float s = ring_[(ring_pos_ + n - kHop + i) % n];
    sum2 += s * s;
    maxabs = std::max(maxabs, std::fabs(s));
  }
  const float rms = std::sqrt(sum2 / kHop);
  silent_hops_ = rms < 1e-4f ? silent_hops_ + 1 : 0;
  state_.silent = silent_hops_ > 90;

  // Waveform with slow automatic gain so quiet sources still fill the strip.
  const float target_gain = std::clamp(0.9f / std::max(maxabs, 1e-4f), 1.0f, 16.0f);
  wave_gain_ += (target_gain - wave_gain_) * (target_gain < wave_gain_ ? 0.5f : 0.02f);
  for (int i = 0; i < AudioFrame::kWaveformSize; ++i) {
    const float s = ring_[(ring_pos_ + n - AudioFrame::kWaveformSize + i) % n];
    state_.waveform[i] = std::clamp(s * wave_gain_, -1.0f, 1.0f);
  }

  // Spectrum.
  for (size_t i = 0; i < n; ++i) windowed_[i] = ring_[(ring_pos_ + i) % n] * window_[i];
  real_fft(windowed_, bins_, fft_work_);
  const float norm = 4.0f / kFftSize;  // full-scale sine -> magnitude ~1
  float flux = 0.0f;
  const int flux_limit = std::min(kFftSize / 2, static_cast<int>(4000.0f * kFftSize / sample_rate_));
  for (int k = 0; k <= kFftSize / 2; ++k) {
    const float re = bins_[k].real(), im = bins_[k].imag();
    const float mag = std::sqrt(re * re + im * im) * norm;  // std::abs uses slow hypotf
    if (k > 0 && k < flux_limit) flux += std::max(0.0f, mag - prev_mag_[k]);
    prev_mag_[k] = mag;
  }

  float loudest = 1e-9f;
  float raw[AudioFrame::kBands];
  for (int b = 0; b < AudioFrame::kBands; ++b) {
    float m = 0.0f;
    for (int k = band_edges_[b]; k < std::max(band_edges_[b + 1], band_edges_[b] + 1); ++k)
      m = std::max(m, prev_mag_[std::min(k, kFftSize / 2)]);
    raw[b] = m * std::pow(10.0f, band_tilt_db_[b] / 20.0f);
    loudest = std::max(loudest, raw[b]);
  }
  // Adaptive reference: rises instantly, falls ~3 dB/s, never below -45 dBFS.
  spectrum_ref_ = std::max({loudest, spectrum_ref_ * 0.996f, 0.0056f});
  const float ref_db = to_db(spectrum_ref_);
  constexpr float kRange = 48.0f;
  for (int b = 0; b < AudioFrame::kBands; ++b) {
    const float v = std::clamp((to_db(raw[b]) - (ref_db - kRange)) / kRange, 0.0f, 1.0f);
    float& s = state_.spectrum[b];
    s = v > s ? s + (v - s) * 0.7f : std::max(v, s * 0.88f);
  }

  // Level in [0, 1] over a 50 dB window.
  const float level = std::clamp((to_db(rms) + 50.0f) / 50.0f, 0.0f, 1.0f);
  state_.level = level > state_.level ? state_.level + (level - state_.level) * 0.6f
                                      : state_.level * 0.92f + level * 0.08f;
  state_.peak = std::max(state_.level, state_.peak - 0.006f);

  // Spectral-flux onset detection against a running mean.
  const float mean = std::accumulate(flux_history_.begin(), flux_history_.end(), 0.0f) /
                     static_cast<float>(flux_history_.size());
  flux_history_[flux_pos_] = flux;
  flux_pos_ = (flux_pos_ + 1) % flux_history_.size();
  ++hops_since_beat_;
  state_.beat = false;
  if (!state_.silent && flux > mean * 1.6f + 0.02f && hops_since_beat_ > 12) {
    state_.beat = true;
    ++state_.beat_count;
    hops_since_beat_ = 0;
  }
  analyse_excitement();
  if (const unsigned needs = needs_.load(std::memory_order_relaxed)) {
    MoodInput in;
    in.magnitudes = prev_mag_;
    in.bin_hz = static_cast<float>(sample_rate_) / kFftSize;
    in.rms = rms;
    in.peak = maxabs;
    in.flux = flux;
    in.onset = state_.beat;
    in.silent = state_.silent;
    in.hop_seconds = static_cast<float>(kHop) / static_cast<float>(sample_rate_);
    mood_.update(in, needs);
    state_.mood = mood_.frame();
  }
  if (classic_.load(std::memory_order_relaxed)) analyse_classic();
  ++state_.sequence;
  output_.write(state_);
}

// Title Toy's "My Favorite" colour logic (ClassicEffect::ingest / compute_colors), kept for
// every effect: per channel, the newest 576 samples (8-bit scale) give a peak-to-peak range
// through the same half-step tracking, an automatic gain aims range x gain at 200, falling
// fast when it is exceeded and recovering slowly, and range x gain / 255 is the excitement.
// Its per-frame rates (1/16 down, 1/2048 up, at the 60 frames/s CaptionFX's classic effect
// runs at) are turned into times here (0.27 s down, 34 s up), so they do not depend on the
// analysis rate.
void Analyzer::analyse_excitement() {
  const float hop_seconds = static_cast<float>(kHop) / static_cast<float>(sample_rate_);
  const float down = std::min(1.0f, hop_seconds / (16.0f / 60.0f));
  const float up = hop_seconds / (2048.0f / 60.0f);
  const size_t start = ring_pos_ % kClassicFft;
  float excite[2];
  for (int ch = 0; ch < 2; ++ch) {
    const auto& ring = classic_ring_[ch];
    int hi = 0, lo = 0;
    for (int i = 0; i < AudioFrame::kClassicSamples; ++i) {
      const int s = static_cast<int>(std::clamp(
          std::lround(ring[(start + kClassicFft - AudioFrame::kClassicSamples + i) % kClassicFft] * 128.0f), -128L,
          127L));
      if (s > hi) hi += (s - hi) / 2;
      else if (s < lo) lo -= (lo - s) / 2;
    }
    if (hi - lo <= 2) {  // the noise floor: calm, and the gain stays where the music left it
      excite[ch] = 0.0f;
      continue;
    }
    const float range = static_cast<float>(hi - lo);
    float& gain = excite_gain_[ch];
    const float target = 200.0f / range;
    gain += (target - gain) * (target > gain ? up : down);
    gain = std::clamp(gain, 1.0f, 64.0f);  // 64: a silent channel's noise stays dark
    excite[ch] = range * gain / 255.0f;
  }
  state_.excite = std::clamp(0.5f * (excite[0] + excite[1]), 0.0f, 1.0f);
  const bool shock = !state_.silent && excite[0] > 250.0f / 255.0f && excite[1] > 250.0f / 255.0f;
  if (shock && !state_.shock) ++state_.shock_count;
  state_.shock = shock;
}

// Approximates what Winamp 2 handed visualization plugins: the newest 576
// samples as signed 8-bit, and a 576-bin linear spectrum as unsigned 8-bit.
// Winamp's exact spectrum scaling is undocumented; a square-root magnitude
// curve reproduces its lively bass-heavy look.
void Analyzer::analyse_classic() {
  // The classic rings share ring_pos_ (kClassicFft divides the main ring size),
  // so their oldest sample sits at ring_pos_ % kClassicFft.
  const size_t start = ring_pos_ % kClassicFft;
  for (int ch = 0; ch < 2; ++ch) {
    const auto& ring = classic_ring_[ch];
    for (int i = 0; i < AudioFrame::kClassicSamples; ++i) {
      const float s = ring[(start + kClassicFft - AudioFrame::kClassicSamples + i) % kClassicFft];
      state_.classic_wave[ch][i] = static_cast<std::int8_t>(std::clamp(std::lround(s * 128.0f), -128L, 127L));
    }
    for (int i = 0; i < kClassicFft; ++i)
      classic_windowed_[i] = ring[(start + i) % kClassicFft] * classic_window_[i];
    real_fft(classic_windowed_, classic_bins_, fft_work_);
    const float norm = 4.0f / kClassicFft;
    for (int i = 0; i < AudioFrame::kClassicSamples; ++i) {
      const auto& z = classic_bins_[i * (kClassicFft / 2) / AudioFrame::kClassicSamples];
      const float mag = std::sqrt(z.real() * z.real() + z.imag() * z.imag()) * norm;
      state_.classic_spectrum[ch][i] = static_cast<std::uint8_t>(std::min(255.0f, 255.0f * std::sqrt(mag)));
    }
  }
}

std::vector<float> synth_test_signal(int sample_rate, float seconds, std::uint32_t seed) {
  const size_t count = static_cast<size_t>(seconds * sample_rate);
  std::vector<float> out(count, 0.0f);
  std::uint32_t rng = seed ? seed : 1;
  auto noise = [&rng] {
    rng = rng * 1664525u + 1013904223u;
    return static_cast<float>(rng >> 8) / 8388608.0f - 1.0f;
  };
  const float two_pi = 2.0f * std::numbers::pi_v<float>;
  const float beat_len = 0.5f;  // 120 BPM
  const float chords[4][3] = {{220.0f, 277.2f, 329.6f},
                              {196.0f, 246.9f, 293.7f},
                              {174.6f, 220.0f, 261.6f},
                              {196.0f, 246.9f, 311.1f}};
  float kick_phase = 0.0f;
  for (size_t i = 0; i < count; ++i) {
    const float t = static_cast<float>(i) / sample_rate;
    const float in_beat = std::fmod(t, beat_len);
    const int bar = static_cast<int>(t / (beat_len * 4)) % 4;
    // Kick: pitch-dropping sine at every beat.
    const float kick_freq = 50.0f + 120.0f * std::exp(-in_beat * 30.0f);
    kick_phase += two_pi * kick_freq / sample_rate;
    float s = 0.6f * std::sin(kick_phase) * std::exp(-in_beat * 8.0f);
    // Off-beat hi-hat.
    const float off = std::fmod(t + beat_len * 0.5f, beat_len);
    s += 0.15f * noise() * std::exp(-off * 25.0f);
    // Chord pad with a few harmonics.
    for (float f : chords[bar])
      for (int h = 1; h <= 4; ++h) s += 0.08f / static_cast<float>(h * h) * std::sin(two_pi * f * h * t);
    // Sixteenth-note lead, two octaves up.
    const int step = static_cast<int>(t / (beat_len / 4));
    const float lead = chords[bar][step % 3] * 4.0f;
    const float in_step = std::fmod(t, beat_len / 4);
    s += 0.05f * std::sin(two_pi * lead * t) * std::exp(-in_step * 12.0f);
    out[i] = std::clamp(s, -1.0f, 1.0f);
  }
  return out;
}

}  // namespace captionfx
