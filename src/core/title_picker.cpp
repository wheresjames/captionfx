#include <captionfx/title_picker.hpp>

namespace captionfx {
namespace {

bool ends_with(std::string_view s, std::string_view tail) {
  return s.size() >= tail.size() && s.substr(s.size() - tail.size()) == tail;
}

}  // namespace

TitlePick TitlePicker::pick(TitleSource source, const std::optional<Track>& track, std::string_view window_title,
                            double now, double song_seconds, bool again_after_pause) {
  std::string song = track ? track->display() : std::string();
  if (!song.empty()) {
    // Same song = same track title: players that send the artist a moment after the
    // title do not get the song announced twice.
    const std::string key = track->title.empty() ? song : track->title;
    // Resumed = it was seen missing for longer than a dropout (not merely that pick() was
    // not called for a while, e.g. while no window was decorated).
    const bool resumed = missing_since_ >= 0.0 && now - missing_since_ > kDropout;
    if (key != last_key_ || (resumed && again_after_pause)) song_until_ = now + song_seconds;
    last_key_ = key;
    held_ = song;
    missing_since_ = -1.0;
  } else if (!held_.empty()) {
    if (missing_since_ < 0.0) missing_since_ = now;
    if (now - missing_since_ <= kDropout) song = held_;  // bridge a missed MPRIS poll
  }
  const TitlePick window{std::string(window_title), false};
  const TitlePick playing{song, true};
  switch (source) {
    case TitleSource::None: return {};
    case TitleSource::Window: return window;
    case TitleSource::NowPlaying: return song.empty() ? TitlePick{} : playing;
    case TitleSource::Auto: return song.empty() ? window : playing;
    case TitleSource::SongThenWindow: return !song.empty() && now < song_until_ ? playing : window;
  }
  return window;
}

bool animate_title_change(const TitlePick& before, const TitlePick& after) {
  if (before.text == after.text) return false;
  // The same song's details filling in ("Title" -> "Artist – Title") just switches.
  if (before.song && after.song && (ends_with(after.text, before.text) || ends_with(before.text, after.text)))
    return false;
  return before.song || after.song;
}

}  // namespace captionfx
