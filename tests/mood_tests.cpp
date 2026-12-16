// The mood analysis against the standard test signals (test_signals.hpp): the reference
// that says what each dimension must tell apart.

#include <captionfx/analyzer.hpp>
#include <captionfx/test_signals.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace captionfx;

namespace {

struct Sample {
  float time;
  AudioFrame audio;
};

/// Runs a test signal through the analyser (with `needs`), noting the frame every `every` s.
std::vector<Sample> run(const std::string& id, unsigned needs = kNeedsAll, float every = 0.05f) {
  constexpr int kRate = 48000;
  const auto signal = make_test_signal(id, kRate);
  EXPECT_FALSE(signal.empty()) << id;
  Analyzer a(kRate);
  a.set_needs(needs);
  std::vector<Sample> out;
  const size_t step = static_cast<size_t>(every * kRate);
  for (size_t at = 0; at + step <= signal.size(); at += step) {
    a.push(std::span<const float>(signal).subspan(at, step));
    out.push_back({static_cast<float>(at + step) / kRate, a.latest()});
  }
  return out;
}

/// Mean of a value over [from, to) seconds.
template <typename F>
float mean(const std::vector<Sample>& s, float from, float to, F value) {
  float sum = 0.0f;
  int n = 0;
  for (const auto& x : s)
    if (x.time >= from && x.time < to) {
      sum += value(x.audio.mood);
      ++n;
    }
  return n ? sum / static_cast<float>(n) : 0.0f;
}

/// When a counter first reached `count` (seconds), or -1.
template <typename F>
float first_time(const std::vector<Sample>& s, std::uint64_t count, F counter) {
  for (const auto& x : s)
    if (counter(x.audio.mood) >= count) return x.time;
  return -1.0f;
}

auto sections = [](const MoodFrame& m) { return m.section_count; };
auto drops = [](const MoodFrame& m) { return m.drop_count; };

}  // namespace

TEST(Mood, EverySignalExists) {
  for (const auto& t : test_signals()) {
    const auto s = make_test_signal(t.id, 48000);
    EXPECT_NEAR(static_cast<float>(s.size()) / 48000.0f, t.seconds, 0.01f) << t.id;
    EXPECT_TRUE(std::all_of(s.begin(), s.end(), [](float v) { return std::fabs(v) <= 1.0f; })) << t.id;
  }
  EXPECT_TRUE(make_test_signal("no such signal", 48000).empty());
}

TEST(Mood, SilenceIsCalmAndEventless) {
  const auto s = run("silence");
  const MoodFrame& m = s.back().audio.mood;
  EXPECT_EQ(m.energy, 0.0f);
  EXPECT_EQ(m.speech, 0.0f);
  EXPECT_EQ(m.tempo, 0.0f);
  EXPECT_EQ(m.section_count, 0u);
  EXPECT_EQ(m.drop_count, 0u);
  EXPECT_EQ(m.build, 0.0f);
}

TEST(Mood, TimbreTellsRockFromABallad) {
  const auto rock = run("rock", kNeedsMood), ballad = run("ballad", kNeedsMood);
  auto bright = [](const MoodFrame& m) { return m.brightness_slow; };
  auto rough = [](const MoodFrame& m) { return m.roughness_slow; };
  EXPECT_GT(mean(rock, 4, 12, bright), mean(ballad, 4, 12, bright) + 0.3f);
  EXPECT_GT(mean(rock, 4, 12, rough), mean(ballad, 4, 12, rough) + 0.25f);
  EXPECT_GT(mean(rock, 4, 12, [](const MoodFrame& m) { return m.pulse_slow; }),
            mean(ballad, 4, 12, [](const MoodFrame& m) { return m.pulse_slow; }) + 0.3f);
}

TEST(Mood, EnergyRisesIntoTheChorus) {
  const auto s = run("sections", kNeedsMood);
  auto energy = [](const MoodFrame& m) { return m.energy_slow; };
  EXPECT_GT(mean(s, 18, 24, energy), mean(s, 6, 12, energy) + 0.2f);
}

TEST(Mood, SpeechIsTellingApartFromMusic) {
  auto speech = [](const MoodFrame& m) { return m.speech; };
  EXPECT_GT(mean(run("speech", kNeedsSpeech), 4, 12, speech), 0.7f);
  for (const char* music : {"ballad", "rock", "edm", "sections", "tempo_120"})
    EXPECT_LT(mean(run(music, kNeedsSpeech), 4, 100, speech), 0.15f) << music;
}

TEST(Mood, TempoOfTheReferenceTracks) {
  for (const auto& [id, bpm, tolerance] :
       {std::tuple{"tempo_90", 90.0f, 0.02f}, {"tempo_120", 120.0f, 0.02f}, {"tempo_150", 150.0f, 0.02f},
        {"edm", 128.0f, 0.02f}, {"rock", 140.0f, 0.03f}}) {
    const auto s = run(id, kNeedsTempo);
    EXPECT_NEAR(s.back().audio.mood.tempo, bpm, bpm * tolerance) << id;
    EXPECT_GT(s.back().audio.mood.tempo_confidence, 0.6f) << id;
  }
  // Speech has a syllable rhythm, but no tempo.
  EXPECT_LT(mean(run("speech", kNeedsTempo), 4, 12, [](const MoodFrame& m) { return m.tempo_confidence; }), 0.4f);
}

TEST(Mood, BeatPhaseIsOnTheKicks) {
  const auto s = run("tempo_120", kNeedsTempo, 0.01f);
  int on = 0, beats = 0;
  for (const auto& x : s) {
    if (x.time < 4.0f) continue;
    const float after_kick = std::fmod(x.time, 0.5f);
    if (after_kick > 0.055f && after_kick < 0.065f) {  // 60 ms after each kick
      ++beats;
      on += x.audio.mood.beat_phase < 0.25f ? 1 : 0;
    }
  }
  ASSERT_GT(beats, 8);
  EXPECT_GE(on, beats * 9 / 10);
}

TEST(Mood, OneSectionChangeAtTheChorus) {
  const auto s = run("sections");
  EXPECT_EQ(s.back().audio.mood.section_count, 1u);
  const float at = first_time(s, 1, sections);
  EXPECT_GT(at, 12.0f);
  EXPECT_LT(at, 18.0f);
  EXPECT_EQ(s.back().audio.mood.drop_count, 0u);  // a sudden chorus is not a drop
  for (const char* steady : {"ballad", "rock", "speech", "tempo_90"}) {
    const auto t = run(steady);
    EXPECT_EQ(t.back().audio.mood.section_count, 0u) << steady;
    EXPECT_EQ(t.back().audio.mood.drop_count, 0u) << steady;
  }
}

TEST(Mood, BuildThenDrop) {
  const auto s = run("edm");
  auto build = [](const MoodFrame& m) { return m.build; };
  EXPECT_GT(mean(s, 11.0f, 13.5f, build), 0.6f);  // the riser and snare roll
  EXPECT_LT(mean(s, 2.0f, 6.0f, build), 0.15f);    // the groove before it
  EXPECT_EQ(s.back().audio.mood.drop_count, 1u);
  const float at = first_time(s, 1, drops);
  EXPECT_GT(at, 13.4f);
  EXPECT_LT(at, 14.5f);
  EXPECT_LT(mean(s, 15.0f, 18.0f, build), 0.15f);  // after the drop it is no build
  for (const char* steady : {"ballad", "rock", "speech"})
    EXPECT_LT(mean(run(steady), 4, 100, build), 0.15f) << steady;
}

TEST(Mood, OnlyWhatIsAskedForIsComputed) {
  const auto none = run("rock", kNeedsNothing);
  EXPECT_EQ(none.back().audio.mood.computed, 0u);
  EXPECT_EQ(none.back().audio.mood.energy, 0.0f);
  EXPECT_EQ(none.back().audio.mood.tempo, 0.0f);
  const auto mood = run("rock", kNeedsMood);
  EXPECT_EQ(mood.back().audio.mood.computed, static_cast<unsigned>(kNeedsMood));
  EXPECT_GT(mood.back().audio.mood.energy_slow, 0.0f);
  EXPECT_EQ(mood.back().audio.mood.tempo, 0.0f);
  EXPECT_EQ(mood.back().audio.mood.speech, 0.0f);
  // Sections need the mood too.
  EXPECT_EQ(run("rock", kNeedsSections).back().audio.mood.computed,
            static_cast<unsigned>(kNeedsSections | kNeedsMood));
}

TEST(Mood, NeedsDirective) {
  EXPECT_EQ(parse_analysis_needs("// @name X\nvoid main() {}\n"), 0u);
  EXPECT_EQ(parse_analysis_needs("// @needs tempo\n"), static_cast<unsigned>(kNeedsTempo));
  EXPECT_EQ(parse_analysis_needs("// @needs mood speech\n// @needs tempo\n"),
            static_cast<unsigned>(kNeedsMood | kNeedsSpeech | kNeedsTempo));
  EXPECT_EQ(parse_analysis_needs("// @needs sections\n"), static_cast<unsigned>(kNeedsSections | kNeedsMood));
  EXPECT_EQ(parse_analysis_needs("float needs = 1.0; // not @needs-like code\n"), 0u);
  EXPECT_EQ(analysis_needs_names(kNeedsMood | kNeedsTempo), "mood tempo");
  EXPECT_EQ(analysis_needs_names(0), "none");
}
