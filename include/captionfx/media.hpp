#pragma once

/**
 * @file media.hpp
 * @brief "Now playing" metadata from the desktop's media players.
 */

#include <map>
#include <memory>
#include <optional>
#include <string>

namespace captionfx {

struct Track {
  std::string player;
  std::string artist;
  std::string title;

  /// "Artist - Title", or just the title.
  [[nodiscard]] std::string display() const {
    if (artist.empty()) return title;
    if (title.empty()) return artist;
    return artist + " – " + title;
  }
  friend bool operator==(const Track&, const Track&) = default;
};

/**
 * Whether a player that says "Playing" really is, judged by its position: Firefox keeps
 * the last video "Playing" after it has ended (its position stays at the end), and
 * would otherwise be taken for the song playing until the browser closes.
 */
class PlaybackProgress {
 public:
  /// A track of known length whose position hasn't moved for this long has stopped.
  static constexpr double kStall = 3.0;

  /// position and length in microseconds (position < 0: not reported; length <= 0: unknown,
  /// such as a live stream, which is never judged stalled); now in seconds, any monotonic clock.
  bool playing(const std::string& player, const std::string& title, long long position, long long length,
               double now) {
    if (position < 0) return true;                          // nothing to judge by
    if (length > 0 && position >= length - 500000) return false;  // at the end
    Seen& s = seen_[player];
    if (s.title != title || s.position != position) {
      s = {title, position, now};
      return true;
    }
    return length <= 0 || now - s.since <= kStall;
  }

 private:
  struct Seen {
    std::string title;
    long long position = -1;
    double since = 0.0;
  };
  std::map<std::string, Seen> seen_;
};

class NowPlaying {
 public:
  virtual ~NowPlaying() = default;
  /// The currently playing track, if any player reports Playing. Thread-safe and cheap.
  [[nodiscard]] virtual std::optional<Track> current() const = 0;
};

/// Starts the default backend (polls in the background). Null when none is compiled in.
std::unique_ptr<NowPlaying> make_now_playing();

}  // namespace captionfx
