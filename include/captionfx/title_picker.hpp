#pragma once

/**
 * @file title_picker.hpp
 * @brief Chooses the title text from the window title and the playing song.
 */

#include <captionfx/config.hpp>
#include <captionfx/media.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace captionfx {

struct TitlePick {
  std::string text;
  bool song = false;  ///< The text is the song (not the window title).
};

/// Remembers the last song so TitleSource::SongThenWindow can announce each new one.
class TitlePicker {
 public:
  /// A song missing for at most this long (a missed MPRIS poll) counts as still playing.
  static constexpr double kDropout = 1.5;

  /**
   * now is in seconds (any monotonic clock); song_seconds is how long a new song is shown.
   * again_after_pause also announces the same song when it resumes after a pause (MPRIS
   * reports no song while paused).
   */
  TitlePick pick(TitleSource source, const std::optional<Track>& track, std::string_view window_title, double now,
                 double song_seconds, bool again_after_pause = true);

 private:
  std::string last_key_;   ///< Track title of the last song seen.
  std::string held_;       ///< Its display text, kept through brief dropouts.
  double missing_since_ = -1.0;  ///< When the song was first seen missing; < 0 while present.
  double song_until_ = -1.0;
};

/// Whether a title change deserves the animated transition: only changes that involve
/// the song (a new song, or switching between song and window title). Ordinary window
/// title updates (a terminal retitling itself) and a song's details filling in
/// ("Title" -> "Artist – Title") switch instantly.
bool animate_title_change(const TitlePick& before, const TitlePick& after);

}  // namespace captionfx
