#include <captionfx/test_signals.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace captionfx {
namespace {

constexpr float kTau = 2.0f * std::numbers::pi_v<float>;

constexpr TestSignalInfo kSignals[] = {
    {"silence", "Nothing at all", 4.0f},
    {"ballad", "72 BPM, soft low piano-like chords and bass, no drums, quiet", 12.0f},
    {"rock", "140 BPM: kick, snare, hi-hats, distorted power chords; loud and compressed", 12.0f},
    {"speech", "A voice: pitched, formant-shaped syllables of irregular length, phrase pauses", 12.0f},
    {"edm", "128 BPM groove (0-6 s), an 8-bar riser build with snare roll (6-13.5 s), the drop (13.5-18 s)",
     18.0f},
    {"sections", "A soft verse at 100 BPM (0-12 s), then a loud, bright rock chorus at 140 BPM (12-24 s)", 24.0f},
    {"tempo_90", "Kick and hat at 90 BPM", 10.0f},
    {"tempo_120", "Kick and hat at 120 BPM", 10.0f},
    {"tempo_150", "Kick and hat at 150 BPM", 10.0f},
};

/// A small deterministic random generator (LCG), the same on every platform.
class Rng {
 public:
  explicit Rng(std::uint32_t seed) : s_(seed ? seed : 1) {}
  float uniform() {  // [0, 1)
    s_ = s_ * 1664525u + 1013904223u;
    return static_cast<float>(s_ >> 8) / 16777216.0f;
  }
  float noise() { return uniform() * 2.0f - 1.0f; }

 private:
  std::uint32_t s_;
};

/// A state-variable filter (zero-delay feedback, after Andrew Simper): stable at any
/// frequency and Q. Low-pass and band-pass outputs.
struct Svf {
  float ic1 = 0.0f, ic2 = 0.0f;
  float low = 0.0f, band = 0.0f;
  void process(float in, float freq, float q, int rate) {
    const float g = std::tan(std::numbers::pi_v<float> * std::min(freq, rate * 0.45f) / rate);
    const float k = 1.0f / q;
    const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    const float v3 = in - ic2;
    band = a1 * ic1 + a2 * v3;
    low = ic2 + a2 * ic1 + a3 * v3;
    ic1 = 2.0f * band - ic1;
    ic2 = 2.0f * low - ic2;
  }
  float process_band(float in, float freq, float q, int rate) {
    process(in, freq, q, rate);
    return band;
  }
  float process_low(float in, float freq, float q, int rate) {
    process(in, freq, q, rate);
    return low;
  }
};

/// Mixes sound into a buffer.
class Mix {
 public:
  Mix(int rate, float seconds) : rate_(rate), out_(static_cast<size_t>(seconds * rate), 0.0f) {}
  [[nodiscard]] int rate() const { return rate_; }
  [[nodiscard]] size_t size() const { return out_.size(); }
  float& at(size_t i) { return out_[i]; }
  [[nodiscard]] size_t index(float t) const { return std::min(out_.size(), static_cast<size_t>(std::max(0.0f, t) * rate_)); }

  /// A pitched-down sine thump.
  void kick(float t, float gain) {
    float phase = 0.0f;
    for (size_t i = index(t), end = index(t + 0.25f); i < end; ++i) {
      const float u = static_cast<float>(i - index(t)) / rate_;
      phase += kTau * (45.0f + 110.0f * std::exp(-u * 30.0f)) / rate_;
      out_[i] += gain * std::sin(phase) * std::exp(-u * 12.0f);
    }
  }
  /// A noise burst through a band-pass (snare, clap).
  void snare(float t, float gain, Rng& rng) {
    Svf f;
    for (size_t i = index(t), end = index(t + 0.18f); i < end; ++i) {
      const float u = static_cast<float>(i - index(t)) / rate_;
      out_[i] += gain * f.process_band(rng.noise(), 1800.0f, 0.8f, rate_) * std::exp(-u * 22.0f) * 2.0f;
    }
  }
  /// A short bright noise tick (hi-hat).
  void hat(float t, float gain, Rng& rng) {
    float prev = 0.0f;
    for (size_t i = index(t), end = index(t + 0.05f); i < end; ++i) {
      const float u = static_cast<float>(i - index(t)) / rate_;
      const float n = rng.noise();
      out_[i] += gain * (n - prev) * std::exp(-u * 90.0f);  // differentiated noise: highs
      prev = n;
    }
  }
  /// A soft piano-like note: a few sine partials with a slow decay.
  void note(float t, float dur, float freq, float gain) {
    for (size_t i = index(t), end = index(t + dur); i < end; ++i) {
      const float u = static_cast<float>(i - index(t)) / rate_;
      const float env = std::min(1.0f, u * 80.0f) * std::exp(-u * 1.6f);
      const float x = kTau * freq * u;
      out_[i] += gain * env * (std::sin(x) + 0.3f * std::sin(2.0f * x) + 0.1f * std::sin(3.0f * x));
    }
  }
  /// A distorted power chord (root and fifth, saw waves, clipped).
  void power_chord(float t, float dur, float root, float gain) {
    for (size_t i = index(t), end = index(t + dur); i < end; ++i) {
      const float u = static_cast<float>(i - index(t)) / rate_;
      auto saw = [&](float f) { return 2.0f * (u * f - std::floor(u * f + 0.5f)); };
      const float x = saw(root) + saw(root * 1.4983f) + 0.5f * saw(root * 2.0f);
      const float env = std::min(1.0f, u * 200.0f) * std::min(1.0f, (dur - u) * 50.0f);
      out_[i] += gain * env * std::tanh(4.0f * x);
    }
  }
  /// Rising filtered noise (a riser), from t for dur seconds.
  void riser(float t, float dur, float gain, Rng& rng) {
    Svf f;
    for (size_t i = index(t), end = index(t + dur); i < end; ++i) {
      const float u = static_cast<float>(i - index(t)) / static_cast<float>(rate_) / dur;  // 0..1
      const float freq = 300.0f * std::pow(30.0f, u);
      out_[i] += gain * u * u * f.process_band(rng.noise(), freq, 2.0f, rate_) * 2.5f;
    }
  }
  /// A held low saw bass, low-passed.
  void bass(float t, float dur, float freq, float gain) {
    Svf f;
    for (size_t i = index(t), end = index(t + dur); i < end; ++i) {
      const float u = static_cast<float>(i - index(t)) / rate_;
      const float saw = 2.0f * (u * freq - std::floor(u * freq + 0.5f));
      const float env = std::min(1.0f, u * 100.0f) * std::min(1.0f, (dur - u) * 60.0f);
      out_[i] += gain * env * f.process_low(saw, 400.0f, 0.9f, rate_);
    }
  }
  /// Gentle bus compression and clipping to a peak level (a "mastered" loudness).
  void master(size_t from, size_t to, float drive, float peak) {
    for (size_t i = from; i < to && i < out_.size(); ++i) out_[i] = peak * std::tanh(drive * out_[i]) / std::tanh(drive);
  }
  void scale(float gain) {
    for (float& s : out_) s *= gain;
  }
  std::vector<float> take() {
    for (float& s : out_) s = std::clamp(s, -1.0f, 1.0f);
    return std::move(out_);
  }

 private:
  int rate_;
  std::vector<float> out_;
};

std::vector<float> ballad(int rate) {
  Mix m(rate, 12.0f);
  const float beat = 60.0f / 72.0f;
  const float chords[4][3] = {{220.0f, 277.2f, 329.6f}, {196.0f, 246.9f, 293.7f},
                              {174.6f, 220.0f, 261.6f}, {196.0f, 246.9f, 293.7f}};
  for (int bar = 0; bar * 4 * beat < 12.0f; ++bar) {
    const float t = bar * 4 * beat;
    for (float f : chords[bar % 4]) m.note(t, 4 * beat, f, 0.12f);
    m.note(t, 2 * beat, chords[bar % 4][0] / 2.0f, 0.18f);
    m.note(t + 2 * beat, 2 * beat, chords[bar % 4][0] / 2.0f, 0.14f);
  }
  m.scale(0.35f);  // quiet
  return m.take();
}

std::vector<float> rock(int rate, float seconds = 12.0f, float start = 0.0f, Mix* into = nullptr, std::uint32_t seed = 7) {
  Mix own(rate, seconds);
  Mix& m = into ? *into : own;
  Rng rng(seed);
  const float beat = 60.0f / 140.0f;
  const float roots[4] = {82.4f, 98.0f, 110.0f, 73.4f};
  for (int b = 0; start + b * beat < start + seconds - 0.01f; ++b) {
    const float t = start + b * beat;
    if (b % 2 == 0) m.kick(t, 0.9f);
    else m.snare(t, 0.6f, rng);
    m.hat(t, 0.25f, rng);
    m.hat(t + beat / 2, 0.2f, rng);
    if (b % 4 == 0) m.power_chord(t, 4 * beat, roots[(b / 4) % 4], 0.18f);
    if (b % 4 == 0) m.bass(t, 4 * beat, roots[(b / 4) % 4] / 2.0f, 0.5f);
  }
  m.master(m.index(start), m.index(start + seconds), 2.5f, 0.9f);
  if (into) return {};
  return own.take();
}

std::vector<float> speech(int rate) {
  Mix m(rate, 12.0f);
  Rng rng(11);
  Svf f1, f2, f3, glottis;
  const float vowels[5][2] = {{730, 1090}, {530, 1840}, {270, 2290}, {570, 840}, {440, 1020}};
  float t = 0.2f, phase = 0.0f;
  int syllables_left = 3 + static_cast<int>(rng.uniform() * 5);
  while (t < 11.6f) {
    const float dur = 0.11f + rng.uniform() * 0.19f;   // syllable 110-300 ms
    const float pitch = 105.0f + rng.uniform() * 60.0f;  // a male-ish voice, varying
    const auto& v = vowels[static_cast<int>(rng.uniform() * 5) % 5];
    const float gain = 0.1f * (0.6f + rng.uniform() * 0.4f);  // syllables within ~4 dB
    std::vector<float> syl;
    for (size_t i = m.index(t), end = m.index(t + dur); i < end; ++i) {
      const float u = static_cast<float>(i - m.index(t)) / static_cast<float>(m.rate()) / dur;  // 0..1
      const float env = std::sin(std::numbers::pi_v<float> * u);
      // Voiced: a pulse train with jitter, low-passed like the glottis (the voice's harmonics
      // fall off steeply above a few hundred Hz), plus a trace of breath.
      phase += (pitch * (1.0f - 0.15f * u) * (1.0f + 0.01f * rng.noise())) / m.rate();
      const float pulse = 2.0f * (phase - std::floor(phase)) - 1.0f;
      const float src = glottis.process_low(pulse, 500.0f, 0.7f, m.rate()) + 0.02f * rng.noise();
      const float y = f1.process_band(src, v[0], 6.0f, m.rate()) + 0.6f * f2.process_band(src, v[1], 8.0f, m.rate()) +
                      0.2f * f3.process_band(src, 2800.0f, 6.0f, m.rate());
      syl.push_back(env * y);
    }
    // Each syllable at its own loudness: formant resonances alone would vary it by 20 dB.
    float sum2 = 1e-12f;
    for (float v2 : syl) sum2 += v2 * v2;
    const float norm = gain / std::sqrt(sum2 / static_cast<float>(std::max<size_t>(1, syl.size())));
    for (size_t k = 0; k < syl.size(); ++k) m.at(m.index(t) + k) += syl[k] * norm;
    t += dur + 0.03f + rng.uniform() * 0.06f;  // a short gap between syllables
    if (--syllables_left == 0) {               // end of a phrase: a pause
      t += 0.3f + rng.uniform() * 0.45f;
      syllables_left = 3 + static_cast<int>(rng.uniform() * 6);
    }
  }
  return m.take();
}

std::vector<float> edm(int rate) {
  Mix m(rate, 18.0f);
  Rng rng(5);
  const float beat = 60.0f / 128.0f;
  // Groove: kick on every beat, open hats on the off-beats, a soft bass.
  for (int b = 0; b * beat < 6.0f; ++b) {
    m.kick(b * beat, 0.7f);
    m.hat(b * beat + beat / 2, 0.3f, rng);
    if (b % 4 == 0) m.bass(b * beat, 4 * beat, 55.0f, 0.25f);
  }
  // Build (6 to 13.5 s): no kick; a riser, and a snare roll that speeds up.
  const float build_start = 6.0f, drop = 13.5f;
  m.riser(build_start, drop - build_start, 0.35f, rng);
  for (float t = build_start; t < drop;) {
    const float u = (t - build_start) / (drop - build_start);
    m.snare(t, 0.15f + 0.45f * u, rng);
    t += u < 0.5f ? beat : u < 0.75f ? beat / 2 : u < 0.9f ? beat / 4 : beat / 8;
  }
  // The drop: heavy kick, bass and a wide chord, loud.
  for (int b = 0; drop + b * beat < 18.0f; ++b) {
    const float t = drop + b * beat;
    m.kick(t, 1.0f);
    m.hat(t + beat / 2, 0.35f, rng);
    if (b % 4 == 0) {
      m.bass(t, 4 * beat, 55.0f, 0.7f);
      m.power_chord(t, 4 * beat, 110.0f, 0.2f);
    }
  }
  m.master(0, m.size(), 2.0f, 0.95f);
  return m.take();
}

std::vector<float> sections(int rate) {
  Mix m(rate, 24.0f);
  Rng rng(3);
  const float beat = 60.0f / 100.0f;
  // Verse: soft chords, a light kick and rim click, quiet.
  const float chords[2][3] = {{196.0f, 246.9f, 293.7f}, {220.0f, 261.6f, 329.6f}};
  for (int b = 0; b * beat < 12.0f; ++b) {
    const float t = b * beat;
    if (b % 4 == 0) for (float f : chords[(b / 4) % 2]) m.note(t, 4 * beat, f, 0.08f);
    if (b % 2 == 0) m.kick(t, 0.25f);
    m.hat(t, 0.06f, rng);
  }
  m.scale(0.6f);
  // Chorus: rock at 100 BPM-ish energy (its own groove), loud and bright.
  rock(rate, 12.0f, 12.0f, &m, 9);
  return m.take();
}

std::vector<float> tempo(int rate, float bpm) {
  Mix m(rate, 10.0f);
  Rng rng(2);
  const float beat = 60.0f / bpm;
  for (int b = 0; b * beat < 10.0f; ++b) {
    m.kick(b * beat, 0.8f);
    m.hat(b * beat + beat / 2, 0.25f, rng);
  }
  return m.take();
}

}  // namespace

std::span<const TestSignalInfo> test_signals() { return kSignals; }

std::vector<float> make_test_signal(std::string_view id, int rate) {
  if (id == "silence") return std::vector<float>(static_cast<size_t>(4.0f * rate), 0.0f);
  if (id == "ballad") return ballad(rate);
  if (id == "rock") return rock(rate);
  if (id == "speech") return speech(rate);
  if (id == "edm") return edm(rate);
  if (id == "sections") return sections(rate);
  if (id == "tempo_90") return tempo(rate, 90.0f);
  if (id == "tempo_120") return tempo(rate, 120.0f);
  if (id == "tempo_150") return tempo(rate, 150.0f);
  return {};
}

}  // namespace captionfx
