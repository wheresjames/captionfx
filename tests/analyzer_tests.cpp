#include <captionfx/analyzer.hpp>
#include <captionfx/triple_buffer.hpp>
#include <captionfx/wav.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numbers>

using namespace captionfx;

namespace {
std::vector<float> sine(float freq, float amp, int rate, float seconds) {
  std::vector<float> v(static_cast<size_t>(rate * seconds));
  for (size_t i = 0; i < v.size(); ++i)
    v[i] = amp * std::sin(2.0f * std::numbers::pi_v<float> * freq * static_cast<float>(i) / rate);
  return v;
}
}  // namespace

TEST(Fft, PureToneLandsInItsBin) {
  constexpr int n = 256;
  std::vector<std::complex<float>> data(n);
  for (int i = 0; i < n; ++i) data[i] = {std::cos(2.0f * std::numbers::pi_v<float> * 10 * i / n), 0.0f};
  fft(data);
  int best = 0;
  for (int k = 1; k < n / 2; ++k)
    if (std::abs(data[k]) > std::abs(data[best])) best = k;
  EXPECT_EQ(best, 10);
  EXPECT_NEAR(std::abs(data[10]), n / 2.0f, 1e-2f);
}

TEST(Analyzer, ToneRaisesItsBandMost) {
  Analyzer a(48000);
  a.push(sine(1000.0f, 0.5f, 48000, 0.5f));
  const AudioFrame f = a.latest();
  const int loudest = static_cast<int>(std::max_element(std::begin(f.spectrum), std::end(f.spectrum)) - std::begin(f.spectrum));
  // 1 kHz on a 40 Hz..16 kHz log scale with 64 bands sits near band 34.
  EXPECT_NEAR(loudest, 34, 2);
  EXPECT_GT(f.level, 0.5f);
  EXPECT_FALSE(f.silent);
  EXPECT_GT(f.sequence, 0u);
}

TEST(Analyzer, SilenceIsDetected) {
  Analyzer a(48000);
  a.push(std::vector<float>(48000 * 2, 0.0f));
  const AudioFrame f = a.latest();
  EXPECT_TRUE(f.silent);
  EXPECT_LT(f.level, 0.01f);
}

TEST(Analyzer, TestSignalProducesBeats) {
  Analyzer a(48000);
  const auto signal = synth_test_signal(48000, 4.0f);
  for (size_t i = 0; i < signal.size(); i += 800)
    a.push(std::span<const float>(signal).subspan(i, std::min<size_t>(800, signal.size() - i)));
  // 120 BPM for four seconds: about eight kicks; allow for warm-up and off-beat hats.
  const auto beats = a.latest().beat_count;
  EXPECT_GE(beats, 5u);
  EXPECT_LE(beats, 20u);
}

TEST(Analyzer, SensitivityScalesLevel) {
  Analyzer quiet(48000), loud(48000);
  loud.set_sensitivity(4.0f);
  const auto s = sine(440.0f, 0.05f, 48000, 0.5f);
  quiet.push(s);
  loud.push(s);
  EXPECT_GT(loud.latest().level, quiet.latest().level);
}

TEST(TripleBuffer, ReaderSeesLatestValue) {
  TripleBuffer<int> tb;
  EXPECT_EQ(tb.read(), 0);
  tb.write(1);
  tb.write(2);
  EXPECT_EQ(tb.read(), 2);
  EXPECT_EQ(tb.read(), 2);
  tb.write(3);
  EXPECT_EQ(tb.read(), 3);
}

// Title Toy's excitement and shocks (AudioFrame::excite, shock, shock_count).
TEST(Analyzer, LoudAfterQuietSettlesNearTitleToysTarget) {
  Analyzer a(48000);
  a.push(sine(440.0f, 0.1f, 48000, 8.0f));  // quiet: the gain creeps up (it only ever lifts)
  a.push(sine(440.0f, 0.5f, 48000, 3.0f));  // loud: it drops back until range x gain is 200
  EXPECT_NEAR(a.latest().excite, 200.0f / 255.0f, 0.08f);
}

TEST(Analyzer, QuietAfterLoudIsCalm) {
  Analyzer a(48000);
  a.push(sine(440.0f, 0.9f, 48000, 2.0f));
  a.push(sine(440.0f, 0.05f, 48000, 1.0f));  // the gain recovers slowly: still calm
  EXPECT_LT(a.latest().excite, 0.15f);
}

TEST(Analyzer, BurstAfterQuietIsAShock) {
  Analyzer a(48000);
  a.push(sine(440.0f, 0.05f, 48000, 6.0f));  // quiet: the gain creeps up
  const auto before = a.latest().shock_count;
  a.push(sine(440.0f, 0.9f, 48000, 0.1f));   // then a loud hit overshoots
  EXPECT_GT(a.latest().shock_count, before);
  EXPECT_GT(a.latest().excite, 0.95f);
}

TEST(Analyzer, SilenceNeverShocks) {
  Analyzer a(48000);
  a.push(std::vector<float>(48000 * 3, 0.0f));
  EXPECT_EQ(a.latest().shock_count, 0u);
  EXPECT_LT(a.latest().excite, 0.05f);
}

TEST(Fft, RealFftMatchesTheComplexOne) {
  for (size_t n : {8u, 64u, 1024u, 2048u}) {
    std::vector<float> x(n);
    std::vector<std::complex<float>> full(n), half(n / 2 + 1), work(n / 2);
    for (size_t i = 0; i < n; ++i) {
      x[i] = std::sin(0.37f * i) + 0.5f * std::cos(1.9f * i + 0.3f) + (i % 7 == 0 ? 0.8f : 0.0f);
      full[i] = {x[i], 0.0f};
    }
    fft(full);
    real_fft(x, half, work);
    for (size_t k = 0; k <= n / 2; ++k) {
      EXPECT_NEAR(half[k].real(), full[k].real(), 1e-3f * n) << n << " bin " << k;
      EXPECT_NEAR(half[k].imag(), full[k].imag(), 1e-3f * n) << n << " bin " << k;
    }
  }
}

TEST(Fft, SizesCanAlternate) {
  // The twiddle table serves every size: a small transform after a big one stays right.
  std::vector<std::complex<float>> big(2048, {1.0f, 0.0f}), small(8);
  fft(big);
  for (size_t i = 0; i < 8; ++i) small[i] = {static_cast<float>(i == 1), 0.0f};  // a unit impulse at 1
  fft(small);
  for (size_t k = 0; k < 8; ++k) {
    const float a = -2.0f * std::numbers::pi_v<float> * k / 8.0f;
    EXPECT_NEAR(small[k].real(), std::cos(a), 1e-5f);
    EXPECT_NEAR(small[k].imag(), std::sin(a), 1e-5f);
  }
}

namespace {
bool frame_is_sane(const AudioFrame& f) {
  auto unit = [](float v) { return std::isfinite(v) && v >= 0.0f && v <= 1.0f; };
  if (!unit(f.level) || !unit(f.peak) || !unit(f.excite)) return false;
  for (float v : f.spectrum)
    if (!unit(v)) return false;
  for (float v : f.waveform)
    if (!std::isfinite(v) || v < -1.0f || v > 1.0f) return false;
  return true;
}
}  // namespace

TEST(Analyzer, RecoversFromBrokenSamples) {
  // A driver that hands over NaN, infinity or garbage for a moment must not leave the
  // analysis broken for good (the smoothing would carry a NaN forever).
  for (const float bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                          -std::numeric_limits<float>::infinity(), 1e30f}) {
    Analyzer a(48000);
    a.set_classic(true);
    a.set_needs(~0u);
    const auto music = synth_test_signal(48000, 3.0f);
    a.push(std::span<const float>(music).first(48000));
    std::vector<float> broken(4800, bad);
    a.push(broken);
    a.push(std::span<const float>(music).subspan(48000));
    const AudioFrame f = a.latest();
    EXPECT_TRUE(frame_is_sane(f)) << "after " << bad << ": level " << f.level << ", spectrum[10] " << f.spectrum[10];
    EXPECT_GT(f.level, 0.1f) << "after " << bad;
    EXPECT_TRUE(std::isfinite(f.mood.energy) && std::isfinite(f.mood.brightness)) << "after " << bad;
  }
}

namespace {
/// A WAV file: PCM with the given bits per sample, mono, 8 frames of data.
std::filesystem::path write_wav(const char* name, int bits) {
  auto le = [](std::string& s, std::uint32_t v, int n) {
    for (int i = 0; i < n; ++i) s += static_cast<char>((v >> (8 * i)) & 0xff);
  };
  const std::uint32_t data_bytes = 8 * std::max(1, bits / 8);
  std::string f = "RIFF";
  le(f, 36 + data_bytes, 4);
  f += "WAVEfmt ";
  le(f, 16, 4);
  le(f, 1, 2);      // PCM
  le(f, 1, 2);      // mono
  le(f, 8000, 4);   // rate
  le(f, 8000 * std::max(1, bits / 8), 4);
  le(f, std::max(1, bits / 8), 2);
  le(f, static_cast<std::uint32_t>(bits), 2);
  f += "data";
  le(f, data_bytes, 4);
  f.append(data_bytes, '\x10');
  const auto path = std::filesystem::temp_directory_path() / name;
  std::ofstream(path, std::ios::binary) << f;
  return path;
}
}  // namespace

TEST(Wav, ReadsPcmAndRejectsOddSampleSizes) {
  WavData ok;
  std::string error;
  EXPECT_TRUE(read_wav(write_wav("captionfx_16.wav", 16), ok, &error)) << error;
  EXPECT_EQ(ok.mono.size(), 8u);
  EXPECT_EQ(ok.sample_rate, 8000);
  for (const int bits : {4, 12, 0, 64}) {  // 4 bits: no whole bytes per sample
    WavData bad;
    EXPECT_FALSE(read_wav(write_wav("captionfx_bad.wav", bits), bad, &error)) << bits << " bits";
  }
}
