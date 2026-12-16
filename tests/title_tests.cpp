// Title selection (song vs window title) and the animated title transition.

#include <captionfx/media.hpp>
#include <captionfx/title_picker.hpp>
#include <captionfx/title_transition.hpp>

#include <gtest/gtest.h>

#include <numeric>

using namespace captionfx;

namespace {
Track song(const std::string& title) { return Track{"player", "Artist", title}; }

int coverage(const AlphaMask& m) { return std::accumulate(m.data.begin(), m.data.end(), 0); }

AlphaMask solid(int w, int h) {
  AlphaMask m;
  m.width = w;
  m.height = h;
  m.data.assign(static_cast<size_t>(w) * h, 255);
  return m;
}
}  // namespace

TEST(TitlePicker, SongThenWindowAnnouncesEachNewSong) {
  TitlePicker p;
  const auto src = TitleSource::SongThenWindow;
  EXPECT_EQ(p.pick(src, std::nullopt, "Editor", 0.0, 5.0).text, "Editor");
  auto a = p.pick(src, song("One"), "Editor", 1.0, 5.0);
  EXPECT_TRUE(a.song);
  EXPECT_EQ(a.text, "Artist – One");
  EXPECT_TRUE(p.pick(src, song("One"), "Editor", 5.9, 5.0).song);   // still announcing
  EXPECT_FALSE(p.pick(src, song("One"), "Editor", 6.1, 5.0).song);  // back to the window
  EXPECT_TRUE(p.pick(src, song("Two"), "Editor", 7.0, 5.0).song);   // the next song
  EXPECT_TRUE(p.pick(src, std::nullopt, "Editor", 8.0, 5.0).song);   // gone: bridged briefly
  EXPECT_FALSE(p.pick(src, std::nullopt, "Editor", 9.6, 5.0).song);  // stopped: window title
}

TEST(TitlePicker, NotBeingAskedIsNotAPause) {
  // No window decorated for a while (the picker is not called): no re-announcement.
  TitlePicker p;
  const auto src = TitleSource::SongThenWindow;
  EXPECT_TRUE(p.pick(src, song("One"), "W", 0.0, 5.0).song);
  EXPECT_FALSE(p.pick(src, song("One"), "W", 30.0, 5.0).song);
}

TEST(TitlePicker, ResumeAfterPauseIsOptional) {
  for (bool again : {true, false}) {
    TitlePicker p;
    const auto src = TitleSource::SongThenWindow;
    EXPECT_TRUE(p.pick(src, song("One"), "W", 0.0, 5.0, again).song);
    EXPECT_FALSE(p.pick(src, song("One"), "W", 6.0, 5.0, again).song);  // announcement over
    EXPECT_FALSE(p.pick(src, std::nullopt, "W", 7.0, 5.0, again).song);  // paused
    EXPECT_EQ(p.pick(src, song("One"), "W", 20.0, 5.0, again).song, again) << "again_after_pause=" << again;
  }
}

TEST(TitlePicker, BriefDropoutIsNotAPause) {
  // A missed MPRIS poll (the song gone for one second) neither flickers to the window
  // title nor re-announces the song.
  TitlePicker p;
  const auto src = TitleSource::Auto;
  EXPECT_TRUE(p.pick(src, song("One"), "W", 0.0, 5.0).song);
  EXPECT_TRUE(p.pick(src, std::nullopt, "W", 1.0, 5.0).song);   // bridged
  EXPECT_FALSE(p.pick(src, std::nullopt, "W", 2.6, 5.0).song);  // missing > 1.5 s: a real pause
  TitlePicker q;
  const auto ann = TitleSource::SongThenWindow;
  q.pick(ann, song("One"), "W", 0.0, 5.0);
  q.pick(ann, song("One"), "W", 6.0, 5.0);
  q.pick(ann, std::nullopt, "W", 7.0, 5.0);                   // poll missed
  EXPECT_FALSE(q.pick(ann, song("One"), "W", 8.0, 5.0).song);  // back after 1 s: not "resumed"
}

TEST(TitlePicker, DetailsFillingInAreTheSameSong) {
  TitlePicker p;
  const auto src = TitleSource::SongThenWindow;
  EXPECT_TRUE(p.pick(src, Track{"p", "", "One"}, "W", 0.0, 5.0).song);
  EXPECT_TRUE(p.pick(src, song("One"), "W", 1.0, 5.0).song);    // artist arrives
  EXPECT_FALSE(p.pick(src, song("One"), "W", 5.5, 5.0).song);   // not re-announced from 1.0
  EXPECT_FALSE(animate_title_change({"One", true}, {"Artist – One", true}));
}

TEST(TitlePicker, OtherSources) {
  auto pick = [](TitleSource src, const std::optional<Track>& t) { return TitlePicker{}.pick(src, t, "W", 0, 5).text; };
  EXPECT_EQ(pick(TitleSource::Auto, song("One")), "Artist – One");
  EXPECT_EQ(pick(TitleSource::Auto, std::nullopt), "W");
  EXPECT_EQ(pick(TitleSource::NowPlaying, std::nullopt), "");
  EXPECT_EQ(pick(TitleSource::Window, song("One")), "W");
  EXPECT_EQ(pick(TitleSource::None, song("One")), "");
}

TEST(TitlePicker, OnlySongChangesAreAnimated) {
  EXPECT_TRUE(animate_title_change({"W", false}, {"S", true}));
  EXPECT_TRUE(animate_title_change({"S", true}, {"W", false}));
  EXPECT_TRUE(animate_title_change({"S1", true}, {"S2", true}));
  EXPECT_FALSE(animate_title_change({"vim a", false}, {"vim b", false}));  // a terminal retitling
  EXPECT_FALSE(animate_title_change({"S", true}, {"S", true}));
}

TEST(TitleTransition, SmokeDissolvesOldAndFadesInNew) {
  TitleTransition t;
  EXPECT_EQ(t.new_alpha(), 1.0f);  // idle: the new title is fully there
  t.start({solid(40, 10), 5, 3, {1, 1, 1}}, TitleTransitionStyle::Smoke, 1.0f);
  ASSERT_TRUE(t.active());
  const int full = coverage(t.old_mask());
  EXPECT_EQ(full, 40 * 10 * 255);
  EXPECT_LT(t.new_alpha(), 0.01f);

  t.update(0.3f);  // halfway through dissolving
  const int half = coverage(t.old_mask());
  EXPECT_GT(half, 0);
  EXPECT_LT(half, full);
  Surface s;
  s.resize(60, 20);
  t.draw_smoke(s);  // some smoke has risen from dissolved pixels
  float smoke = 0.0f;
  for (const Rgba& p : s.pixels()) smoke += p.a;
  EXPECT_GT(smoke, 0.0f);

  t.update(0.5f);
  EXPECT_TRUE(t.old_mask().empty());  // fully gone
  EXPECT_GT(t.new_alpha(), 0.3f);
  t.update(TitleTransition::kDuration);
  EXPECT_FALSE(t.active());
  EXPECT_EQ(t.new_alpha(), 1.0f);
}

TEST(TitleTransition, ComposeCombinesOldAndNewForShaders) {
  TitleTransition t;
  t.start({solid(4, 2), 0, 0, {1, 1, 1}}, TitleTransitionStyle::Fade, 1.0f);
  const AlphaMask next = solid(4, 2);
  AlphaMask out;
  t.compose(&next, 6, 0, 10, 2, out);
  ASSERT_EQ(out.width, 10);
  EXPECT_EQ(out.data[0], 255);  // old title, not faded yet
  EXPECT_EQ(out.data[6], 0);    // new title, not faded in yet
  t.update(1.0f);
  t.compose(&next, 6, 0, 10, 2, out);
  EXPECT_EQ(out.data[0], 0);
  EXPECT_EQ(out.data[6], 255);
}

TEST(TitleTransition, NoneAndEmptyOld) {
  TitleTransition t;
  t.start({solid(4, 2), 0, 0, {}}, TitleTransitionStyle::None, 1.0f);
  EXPECT_FALSE(t.active());
  t.start({}, TitleTransitionStyle::Smoke, 1.0f);  // nothing shown before: just fade in
  EXPECT_TRUE(t.active());
  EXPECT_TRUE(t.old_mask().empty());
  EXPECT_LT(t.new_alpha(), 0.01f);
}

TEST(PlaybackProgress, EndedVideoStillPlayingIsNot) {
  // Firefox: "Playing", at 85 s of an 85 s video, forever.
  PlaybackProgress p;
  EXPECT_FALSE(p.playing("firefox", "Old video", 85000000, 85000000, 0.0));
  EXPECT_FALSE(p.playing("firefox", "Old video", 85000000, 85000000, 10.0));
}

TEST(PlaybackProgress, StuckPositionStopsAfterAWhile) {
  PlaybackProgress p;
  EXPECT_TRUE(p.playing("x", "Song", 10000000, 200000000, 0.0));
  EXPECT_TRUE(p.playing("x", "Song", 11000000, 200000000, 1.0));   // moving
  EXPECT_TRUE(p.playing("x", "Song", 11000000, 200000000, 3.0));   // stuck, not for long
  EXPECT_FALSE(p.playing("x", "Song", 11000000, 200000000, 4.5));  // stuck > 3 s
  EXPECT_TRUE(p.playing("x", "Song", 12000000, 200000000, 5.0));   // moving again
  EXPECT_TRUE(p.playing("x", "Next", 12000000, 200000000, 9.0));   // a new track starts fresh
}

TEST(PlaybackProgress, NoInformationMeansPlaying) {
  PlaybackProgress p;
  EXPECT_TRUE(p.playing("x", "Song", -1, 200000000, 0.0));  // no Position
  EXPECT_TRUE(p.playing("live", "Stream", 0, 0, 0.0));      // live stream: no length
  EXPECT_TRUE(p.playing("live", "Stream", 0, 0, 100.0));    // never judged stalled
}
