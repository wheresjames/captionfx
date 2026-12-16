#include <captionfx/mood.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <sstream>

namespace captionfx {
namespace {

/// Moves cur towards target with time constant tau (seconds) over dt.
float follow(float cur, float target, float tau, float dt) {
  return cur + (target - cur) * (1.0f - std::exp(-dt / tau));
}

float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }

float smoothstep(float a, float b, float x) {
  const float t = clamp01((x - a) / (b - a));
  return t * t * (3.0f - 2.0f * t);
}

std::string trim(std::string s) {
  const auto b = s.find_first_not_of(" \t\r");
  const auto e = s.find_last_not_of(" \t\r");
  return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

}  // namespace

unsigned parse_analysis_needs(const std::string& source) {
  unsigned needs = 0;
  std::istringstream lines(source);
  for (std::string line; std::getline(lines, line);) {
    const auto at = line.find("@needs");
    if (at == std::string::npos || line.find("//") == std::string::npos || line.find("//") > at) continue;
    std::istringstream words(trim(line.substr(at + 6)));
    for (std::string w; words >> w;) {
      if (w == "mood") needs |= kNeedsMood;
      else if (w == "tempo") needs |= kNeedsTempo;
      else if (w == "speech") needs |= kNeedsSpeech;
      else if (w == "sections") needs |= kNeedsSections | kNeedsMood;
      else if (w == "all") needs |= kNeedsAll;
    }
  }
  return needs;
}

std::string analysis_needs_names(unsigned needs) {
  std::string out;
  for (const auto& [bit, name] : {std::pair{kNeedsMood, "mood"}, {kNeedsTempo, "tempo"}, {kNeedsSpeech, "speech"},
                                  {kNeedsSections, "sections"}})
    if (needs & bit) out += (out.empty() ? "" : " ") + std::string(name);
  return out.empty() ? "none" : out;
}

void MoodAnalyzer::update(const MoodInput& in, unsigned needs) {
  clock_ += in.hop_seconds;
  if (needs & kNeedsSections) needs |= kNeedsMood;
  if (needs & kNeedsMood) update_mood(in);
  if (needs & kNeedsTempo) update_tempo(in);
  if (needs & kNeedsSpeech) update_speech(in);
  if (needs & kNeedsSections) update_sections(in);
  frame_.computed = needs;
}

// ---- mood ------------------------------------------------------------------------------

void MoodAnalyzer::update_mood(const MoodInput& in) {
  const float dt = in.hop_seconds;
  MoodFrame& f = frame_;
  const float power = in.rms * in.rms;

  // Energy: short-term loudness against the song's own level, which follows the music up
  // faster than down so a loud chorus reads as intense, not as the new normal at once.
  short_power_ = follow(short_power_, power, 0.3f, dt);
  const float short_db = 10.0f * std::log10(short_power_ + 1e-12f);
  const bool audible = !in.silent && short_db > -60.0f;
  if (audible) {
    if (!started_) song_db_ = short_db;
    song_db_ = follow(song_db_, short_db, short_db > song_db_ ? 8.0f : 20.0f, dt);
    started_ = true;
  }
  const float energy = audible ? smoothstep(-9.0f, 9.0f, short_db - song_db_) : 0.0f;

  // Brightness and roughness from the spectrum (held through silence: there is nothing new).
  float sum_m = 0.0f, sum_mf = 0.0f, sum_log = 0.0f, sum_p = 0.0f, low_p = 0.0f, all_p = 0.0f;
  int flat_bins = 0;
  const size_t lo = static_cast<size_t>(60.0f / in.bin_hz) + 1;
  const size_t hi = std::min(in.magnitudes.size(), static_cast<size_t>(10000.0f / in.bin_hz));
  const float flat_lo = 100.0f, flat_hi = 8000.0f;
  for (size_t k = lo; k < hi; ++k) {
    const float m = in.magnitudes[k];
    const float hz = static_cast<float>(k) * in.bin_hz;
    sum_m += m;
    sum_mf += m * hz;
    all_p += m * m;
    if (hz < 150.0f) low_p += m * m;
    if (hz >= flat_lo && hz <= flat_hi) {
      const float p = m * m + 1e-12f;
      sum_log += std::log(p);
      sum_p += p;
      ++flat_bins;
    }
  }
  // Only hops that carry the music: the gaps between notes and syllables are near-silent,
  // flat noise that would read as bright and rough.
  const bool carrying = audible && power > std::max(1e-9f, 0.1f * short_power_);
  float brightness = f.brightness, roughness = f.roughness;
  if (carrying && sum_m > 1e-6f && flat_bins > 0) {
    const float centroid = sum_mf / sum_m;
    brightness = clamp01(std::log2(std::max(centroid, 1.0f) / 150.0f) / std::log2(6000.0f / 150.0f));
    const float flatness = std::exp(sum_log / flat_bins) / (sum_p / flat_bins);
    roughness = clamp01((std::log10(std::max(flatness, 1e-6f)) + 2.5f) / 2.0f);
  }

  // Punch: crest factor (peak against RMS) over about a second.
  peak_env_ = std::max(in.peak, peak_env_ * std::exp(-dt / 0.6f));
  crest_power_ = follow(crest_power_, power, 1.0f, dt);
  float punch = 0.0f;
  if (audible && crest_power_ > 1e-12f) {
    const float crest_db = 20.0f * std::log10(std::max(peak_env_, 1e-9f) / std::sqrt(crest_power_));
    punch = clamp01((crest_db - 9.0f) / 12.0f);
  }

  // Pulse: onsets per second over the last four seconds.
  if (in.onset && audible) onset_times_.push_back(static_cast<float>(clock_));
  while (!onset_times_.empty() && clock_ - onset_times_.front() > 4.0) onset_times_.erase(onset_times_.begin());
  const float window = static_cast<float>(std::min(4.0, std::max(clock_, 0.5)));
  const float pulse = clamp01(static_cast<float>(onset_times_.size()) / window / 5.0f);

  // The first measurement sets everything, so nothing appears to rise from zero at start.
  const bool first = carrying && !measured_;
  if (first) {
    measured_ = true;
    settled_at_ = clock_ + 5.0;  // the slow values need a few seconds before they mean much
  }
  auto both = [dt, first](float& fast, float& slow, float v) {
    if (first) fast = slow = v;
    fast = follow(fast, v, 0.15f, dt);
    slow = follow(slow, v, 4.0f, dt);
  };
  both(f.energy, f.energy_slow, energy);
  energy_mid_ = first ? energy : follow(energy_mid_, energy, 1.0f, dt);
  bright_mid_ = first ? brightness : follow(bright_mid_, brightness, 1.0f, dt);
  if (carrying && all_p > 1e-12f) {
    low_share_ = follow(low_share_, low_p / all_p, 0.1f, dt);
    low_avg_ = follow(low_avg_, low_p / all_p, 1.5f, dt);
  }
  both(f.brightness, f.brightness_slow, brightness);
  both(f.roughness, f.roughness_slow, roughness);
  both(f.punch, f.punch_slow, punch);
  both(f.pulse, f.pulse_slow, pulse);
}

// ---- tempo -----------------------------------------------------------------------------
// The onset strength (spectral flux) of the last ~6 s is autocorrelated a few times a
// second; the strongest period between 55 and 200 BPM (weighted towards 120) is the tempo.
// The beat phase is the offset that lines the onsets up best with that period, followed
// smoothly between estimates.

void MoodAnalyzer::update_tempo(const MoodInput& in) {
  const float dt = in.hop_seconds;
  const size_t n = static_cast<size_t>(6.0f / dt);
  if (envelope_.size() != n) {
    envelope_.assign(n, 0.0f);
    envelope_pos_ = 0;
    period_hops_ = 0.0f;
  }
  envelope_[envelope_pos_] = in.silent ? 0.0f : in.flux;
  envelope_pos_ = (envelope_pos_ + 1) % n;

  MoodFrame& f = frame_;
  if (period_hops_ > 0.0f) {
    phase_hops_ += 1.0f;
    if (phase_hops_ >= period_hops_) phase_hops_ -= period_hops_;
    f.beat_phase = phase_hops_ / period_hops_;
  }
  if (--hops_until_tempo_ > 0) return;
  hops_until_tempo_ = 12;  // about 8 estimates a second

  std::vector<float> x(n);
  float mean = 0.0f;
  for (size_t i = 0; i < n; ++i) mean += (x[i] = envelope_[(envelope_pos_ + i) % n]);
  mean /= static_cast<float>(n);
  float r0 = 0.0f;
  for (float& v : x) {
    v -= mean;
    r0 += v * v;
  }
  if (r0 < 1e-9f) {
    f.tempo_confidence = follow(f.tempo_confidence, 0.0f, 1.0f, dt * 12);
    if (f.tempo_confidence < 0.05f) f.tempo = 0.0f;
    return;
  }
  const float hz = 1.0f / dt;
  const int min_lag = static_cast<int>(hz * 60.0f / 200.0f);
  const int max_lag = std::min(static_cast<int>(n / 2), static_cast<int>(std::ceil(hz * 60.0f / 55.0f)));
  std::vector<float> r(static_cast<size_t>(max_lag + 2), 0.0f);
  int best = 0;
  float best_score = -1.0f;
  for (int lag = std::max(1, min_lag - 1); lag <= max_lag + 1 && lag < static_cast<int>(n); ++lag) {
    float s = 0.0f;
    for (size_t i = static_cast<size_t>(lag); i < n; ++i) s += x[i] * x[i - lag];
    s *= static_cast<float>(n) / static_cast<float>(n - lag);  // unbiased for the overlap
    r[static_cast<size_t>(std::min(lag, max_lag + 1))] = s / r0;
    if (lag < min_lag || lag > max_lag) continue;
    const float bpm = 60.0f * hz / static_cast<float>(lag);
    const float octaves = std::log2(bpm / 120.0f);
    const float score = r[static_cast<size_t>(lag)] * std::exp(-0.5f * octaves * octaves);
    if (score > best_score) {
      best_score = score;
      best = lag;
    }
  }
  if (best <= 0) return;
  // Parabolic refinement between neighbouring lags.
  float period = static_cast<float>(best);
  if (best > min_lag && best < max_lag) {
    const float a = r[static_cast<size_t>(best - 1)], b = r[static_cast<size_t>(best)], c = r[static_cast<size_t>(best + 1)];
    const float d = a - 2.0f * b + c;
    if (std::fabs(d) > 1e-6f) period += std::clamp(0.5f * (a - c) / d, -0.5f, 0.5f);
  }
  const float confidence = clamp01((r[static_cast<size_t>(best)] - 0.1f) / 0.45f);
  f.tempo_confidence = follow(f.tempo_confidence, confidence, 1.0f, dt * 12);

  // Keep a tempo unless a different one is found three times running.
  if (period_hops_ <= 0.0f) {
    period_hops_ = period;
  } else if (std::fabs(period - period_hops_) / period_hops_ < 0.06f) {
    period_hops_ += 0.3f * (period - period_hops_);
    pending_tempo_votes_ = 0;
  } else if (pending_tempo_votes_ > 0 && std::fabs(period - pending_period_) / pending_period_ < 0.06f) {
    if (++pending_tempo_votes_ >= 3) {
      period_hops_ = period;
      pending_tempo_votes_ = 0;
    }
  } else {
    pending_period_ = period;
    pending_tempo_votes_ = 1;
  }
  f.tempo = f.tempo_confidence > 0.1f ? 60.0f * hz / period_hops_ : 0.0f;

  // Phase: the offset (hops before now) at which the onsets line up best with the period.
  const float p = period_hops_;
  float best_phase = 0.0f, best_sum = -1e30f;
  for (int phi = 0; phi < static_cast<int>(p); ++phi) {
    float s = 0.0f;
    for (float pos = static_cast<float>(n - 1 - phi); pos >= 0.0f; pos -= p) {
      const size_t i = static_cast<size_t>(pos);
      const float t = pos - static_cast<float>(i);
      s += x[i] * (1.0f - t) + (i + 1 < n ? x[i + 1] : 0.0f) * t;
    }
    if (s > best_sum) {
      best_sum = s;
      best_phase = static_cast<float>(phi);
    }
  }
  // The onset envelope lags the sound by part of a hop; nudge, don't jump.
  float diff = best_phase - phase_hops_;
  if (diff > p / 2) diff -= p;
  if (diff < -p / 2) diff += p;
  phase_hops_ += 0.5f * diff;
  if (phase_hops_ < 0.0f) phase_hops_ += p;
  if (phase_hops_ >= p) phase_hops_ -= p;
  f.beat_phase = phase_hops_ / p;
}

// ---- speech ----------------------------------------------------------------------------
// A voice on its own comes in syllables: its voice-band envelope rises 3-7 times a second,
// with gaps between words and phrases, and there is almost nothing below 120 Hz (music
// has kicks and bass there). Sustained music has few rises; drum tracks have their energy
// down low.

void MoodAnalyzer::update_speech(const MoodInput& in) {
  const float dt = in.hop_seconds;
  const size_t n = static_cast<size_t>(2.0f / dt);
  if (mid_env_.size() != n) {
    mid_env_.assign(n, 0.0f);
    mid_pos_ = 0;
  }
  float mid = 0.0f, total = 0.0f, low = 0.0f;
  const size_t lo = static_cast<size_t>(40.0f / in.bin_hz) + 1;
  const size_t hi = std::min(in.magnitudes.size(), static_cast<size_t>(8000.0f / in.bin_hz));
  for (size_t k = lo; k < hi; ++k) {
    const float p = in.magnitudes[k] * in.magnitudes[k];
    const float hz = static_cast<float>(k) * in.bin_hz;
    total += p;
    if (hz >= 250.0f && hz <= 3500.0f) mid += p;
    if (hz < 120.0f) low += p;
  }
  mid_env_[mid_pos_] = std::sqrt(mid);
  mid_pos_ = (mid_pos_ + 1) % n;
  if (total > 1e-10f) {
    voice_ratio_ = follow(voice_ratio_, mid / total, 0.5f, dt);
    bass_ratio_ = follow(bass_ratio_, low / total, 0.5f, dt);
  }

  MoodFrame& f = frame_;
  if (--hops_until_speech_ > 0) return;
  hops_until_speech_ = 8;
  const float step = dt * 8.0f;
  float top = 0.0f;
  for (float v : mid_env_) top = std::max(top, v);
  if (in.silent || top < 1e-5f) {
    f.speech = follow(f.speech, 0.0f, 1.0f, step);
    return;
  }
  // Syllables, in dB (robust to loudness): a rise of 6 dB from the dip before it (and within
  // 25 dB of the loudest), ending 6 dB below its own peak; gaps are 15 dB below the loudest.
  const float top_db = 20.0f * std::log10(top);
  int gaps = 0, rises = 0;
  bool in_syllable = false;
  float dip = top_db, peak = -200.0f;
  for (size_t i = 0; i < n; ++i) {
    const float v = 20.0f * std::log10(mid_env_[(mid_pos_ + i) % n] + 1e-9f);
    gaps += v < top_db - 15.0f ? 1 : 0;
    if (!in_syllable) {
      dip = std::min(dip, v);
      if (v > dip + 6.0f && v > top_db - 25.0f) {
        ++rises;
        in_syllable = true;
        peak = v;
      }
    } else {
      peak = std::max(peak, v);
      if (v < peak - 6.0f) {
        in_syllable = false;
        dip = v;
      }
    }
  }
  const float gap_share = static_cast<float>(gaps) / static_cast<float>(n);
  const float rate = static_cast<float>(rises) / (static_cast<float>(n) * dt);
  const float syllables = smoothstep(1.2f, 2.2f, rate) * (1.0f - smoothstep(7.0f, 9.0f, rate));
  const float speech = syllables * smoothstep(0.1f, 0.25f, gap_share) * (1.0f - smoothstep(0.12f, 0.3f, bass_ratio_)) *
                       smoothstep(0.08f, 0.2f, voice_ratio_);
  f.speech = follow(f.speech, speech, 0.8f, step);
}

// ---- sections, build, drop -------------------------------------------------------------
// Every half second the slow mood is noted. A section change is when the last 1.5 s differ
// clearly from 7-10 s before (and none in the last 8 s). A build is energy and brightness
// rising over the last 6 s; a drop is a sudden jump in energy right after one.

void MoodAnalyzer::update_sections(const MoodInput& in) {
  const float dt = in.hop_seconds;
  MoodFrame& f = frame_;
  constexpr size_t kValues = 5, kSnapshots = 24;
  if (snapshots_.empty()) snapshots_.assign(kValues * kSnapshots, 0.0f);

  // A drop: right after a build, the energy jumps and the low end (kick, bass) comes back.
  energy_avg_ = follow(energy_avg_, f.energy, 1.0f, dt);
  build_peak_ = std::max(f.build, build_peak_ * std::exp(-dt / 2.0f));
  build_seconds_ = f.build > 0.3f ? build_seconds_ + dt : std::max(0.0f, build_seconds_ - 0.5f * dt);
  if (!in.silent && build_peak_ > 0.3f && build_seconds_ > 2.0f && f.energy - energy_avg_ > 0.12f &&
      low_share_ - low_avg_ > 0.12f && clock_ - last_drop_ > 4.0) {
    ++f.drop_count;
    last_drop_ = clock_;
    f.build = build_peak_ = build_seconds_ = 0.0f;
    build_quiet_until_ = clock_ + 4.0;  // the energy keeps rising after a drop: not a build
  }

  if (clock_ < next_snapshot_ || !measured_ || clock_ < settled_at_) return;
  next_snapshot_ = clock_ + 0.5;
  float* s = &snapshots_[(snapshot_count_ % kSnapshots) * kValues];
  s[0] = energy_mid_;
  s[1] = bright_mid_;
  s[2] = f.roughness_slow;
  s[3] = f.pulse_slow;
  s[4] = f.energy;  // fast: shows whether a rise was gradual or a step
  ++snapshot_count_;
  auto at = [&](size_t back, size_t v) {  // `back` snapshots ago (0 = newest)
    return snapshots_[((snapshot_count_ - 1 - back) % kSnapshots) * kValues + v];
  };

  // Build: least-squares slope of energy and brightness (1 s averages) over the last 4 s.
  if (snapshot_count_ >= 8) {
    constexpr size_t kSpan = 8;
    float slope[2] = {0.0f, 0.0f};
    for (size_t v = 0; v < 2; ++v) {
      float sx = 0, sy = 0, sxx = 0, sxy = 0;
      for (size_t i = 0; i < kSpan; ++i) {
        const float x = static_cast<float>(i) * 0.5f, y = at(kSpan - 1 - i, v);
        sx += x, sy += y, sxx += x * x, sxy += x * y;
      }
      slope[v] = (kSpan * sxy - sx * sy) / (kSpan * sxx - sx * sx);  // per second
    }
    float build = clamp01(std::max(0.0f, slope[0]) * 3.0f + std::max(0.0f, slope[1]) * 6.0f);
    // A build rises bit by bit; a sudden change (a new section) rises mostly in one step.
    float total = 0.0f, biggest = 0.0f;
    for (size_t i = 0; i + 1 < kSpan; ++i) {
      const float step_up = at(i, 4) - at(i + 1, 4);
      total += std::max(0.0f, step_up);
      biggest = std::max(biggest, step_up);
    }
    if (total > 0.05f && biggest > 0.5f * total) build *= 0.2f;
    // The 1 s averages still catching up after a step, while the music itself stays level.
    build *= clamp01(total / 0.15f);
    f.build = follow(f.build, in.silent || clock_ < build_quiet_until_ ? 0.0f : build, 0.5f, 0.5f);
  }

  // Section change: the last 1.5 s against 7-10 s ago.
  if (snapshot_count_ >= 21 && !in.silent) {
    const float weight[kValues] = {1.0f, 1.0f, 1.0f, 0.5f, 0.0f};
    float novelty = 0.0f;
    for (size_t v = 0; v < kValues; ++v) {
      float recent = 0.0f, past = 0.0f;
      for (size_t i = 0; i < 3; ++i) recent += at(i, v) / 3.0f;
      for (size_t i = 14; i <= 20; ++i) past += at(i, v) / 7.0f;
      novelty += weight[v] * std::fabs(recent - past);
    }
    // Counted once per change: the music must settle (novelty low again) before the next.
    if (novelty < 0.15f) section_armed_ = true;
    if (section_armed_ && novelty > 0.3f && clock_ - last_section_ > 8.0) {
      ++f.section_count;
      last_section_ = clock_;
      section_armed_ = false;
    }
  }
}

}  // namespace captionfx
