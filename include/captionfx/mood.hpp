#pragma once

/**
 * @file mood.hpp
 * @brief The song's mood: a few independent, normalized dimensions plus song-level events.
 *
 * Computed from what the Analyzer already has each hop (spectrum magnitudes, spectral flux,
 * onsets, loudness), and only for the parts an effect asks for (AnalysisNeeds; shaders say
 * so with `// @needs ...`). Every dimension is 0..1 with a fast value (about 0.15 s, for
 * motion) and a slow one (about 4 s, for colour and character), so effects need no
 * smoothing of their own.
 *
 * - energy: short-term loudness against the song's own level (calm .. intense), a smoother
 *   cousin of Title Toy's excitement.
 * - brightness: where the spectrum's weight sits (spectral centroid; warm/dark .. bright/harsh).
 * - roughness: noise-like against tonal (spectral flatness; pure tones, voice .. distortion,
 *   cymbals). Brightness and roughness do not depend on the volume: they carry the genre.
 * - punch: peaks against the average (crest factor; squashed .. hard-hitting).
 * - pulse: onsets per second (sparse, floating .. driving).
 */

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace captionfx {

/// What an effect needs analysed beyond the basics (level, spectrum, beats, excitement).
enum AnalysisNeeds : unsigned {
  kNeedsNothing = 0,
  kNeedsMood = 1u << 0,      ///< energy, brightness, roughness, punch, pulse
  kNeedsTempo = 1u << 1,     ///< tempo, its confidence, beat phase
  kNeedsSpeech = 1u << 2,    ///< speech likelihood
  kNeedsSections = 1u << 3,  ///< section changes, build-up, drops (needs mood)
  kNeedsAll = kNeedsMood | kNeedsTempo | kNeedsSpeech | kNeedsSections,
};

/// Parses `// @needs mood tempo speech sections` lines (any number, words in any order).
unsigned parse_analysis_needs(const std::string& source);
/// "mood tempo" style names of a needs mask.
std::string analysis_needs_names(unsigned needs);

struct MoodFrame {
  // kNeedsMood: 0..1, fast and slow.
  float energy = 0.0f, energy_slow = 0.0f;
  float brightness = 0.0f, brightness_slow = 0.0f;
  float roughness = 0.0f, roughness_slow = 0.0f;
  float punch = 0.0f, punch_slow = 0.0f;
  float pulse = 0.0f, pulse_slow = 0.0f;
  // kNeedsTempo.
  float tempo = 0.0f;             ///< Beats per minute, 0 while unknown.
  float tempo_confidence = 0.0f;  ///< 0..1: how clearly periodic the onsets are.
  float beat_phase = 0.0f;        ///< 0 on a (predicted) beat, rising to 1 at the next.
  // kNeedsSpeech.
  float speech = 0.0f;  ///< 0..1: how much this sounds like someone talking.
  // kNeedsSections.
  float build = 0.0f;               ///< 0..1: energy (and brightness) rising for several seconds.
  std::uint64_t section_count = 0;  ///< Steps when the character of the music changes for good.
  std::uint64_t drop_count = 0;     ///< Steps when a build-up releases into a sudden loud part.
  unsigned computed = 0;            ///< The AnalysisNeeds these values cover.
};

/**
 * One analysis hop's worth of input, from the Analyzer. Spectrum magnitudes are linear,
 * bins 0..N/2 of an N-point FFT.
 */
struct MoodInput {
  std::span<const float> magnitudes;
  float bin_hz = 0.0f;   ///< Frequency step between bins.
  float rms = 0.0f;      ///< This hop's RMS.
  float peak = 0.0f;     ///< This hop's largest absolute sample.
  float flux = 0.0f;     ///< Spectral flux (onset strength).
  bool onset = false;    ///< The onset detector fired this hop.
  bool silent = false;
  float hop_seconds = 0.01f;
};

class MoodAnalyzer {
 public:
  /// Analyses one hop for the needs given (others keep their last values, mostly zero).
  void update(const MoodInput& in, unsigned needs);
  [[nodiscard]] const MoodFrame& frame() const { return frame_; }

 private:
  void update_mood(const MoodInput& in);
  void update_tempo(const MoodInput& in);
  void update_speech(const MoodInput& in);
  void update_sections(const MoodInput& in);

  MoodFrame frame_;
  // Mood.
  bool started_ = false;
  bool measured_ = false;  ///< The first audible spectrum has been measured.
  double settled_at_ = 0.0;  ///< When the slow values have settled (sections start then).
  float short_power_ = 0.0f;   ///< ~0.3 s mean square.
  float song_db_ = -60.0f;     ///< The song's own level (dB), slow.
  float peak_env_ = 0.0f;      ///< Peak hold for the crest factor.
  float crest_power_ = 0.0f;   ///< ~1 s mean square for the crest factor.
  std::vector<float> onset_times_;  ///< Seconds of recent onsets (pulse).
  double clock_ = 0.0;
  // Tempo.
  std::vector<float> envelope_;  ///< Onset strength per hop, a ring (~6 s).
  size_t envelope_pos_ = 0;
  int hops_until_tempo_ = 0;
  float period_hops_ = 0.0f;  ///< Beat period in hops (0: unknown).
  float phase_hops_ = 0.0f;   ///< Hops since the last predicted beat.
  int pending_tempo_votes_ = 0;
  float pending_period_ = 0.0f;
  // Speech.
  std::vector<float> mid_env_;  ///< Mid-band (voice) envelope per hop, a ring (~1.6 s).
  size_t mid_pos_ = 0;
  int hops_until_speech_ = 0;
  float voice_ratio_ = 0.0f;
  float bass_ratio_ = 0.0f;
  // Sections.
  std::vector<float> snapshots_;  ///< Slow mood vectors every 0.5 s (4 values each), a ring.
  size_t snapshot_count_ = 0;
  double next_snapshot_ = 0.0;
  double last_section_ = -100.0;
  double last_drop_ = -100.0;
  float build_peak_ = 0.0f;   ///< The highest build in the last couple of seconds.
  float energy_avg_ = 0.0f;   ///< ~1 s average energy, to see a jump.
  float energy_mid_ = 0.0f, bright_mid_ = 0.0f;  ///< ~1 s energy and brightness (build).
  float low_share_ = 0.0f, low_avg_ = 0.0f;  ///< Share of power below 150 Hz, now and ~1.5 s.
  bool section_armed_ = true;  ///< The music has been steady since the last change.
  double build_quiet_until_ = 0.0;  ///< No build right after a drop.
  float build_seconds_ = 0.0f;  ///< How long the build has lasted (a sudden jump is no build).
};

}  // namespace captionfx
