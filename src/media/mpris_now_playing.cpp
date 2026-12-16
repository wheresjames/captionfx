// MPRIS "now playing" through sd-bus. A background thread polls the session bus
// once a second; current() only reads the cached result.

#include <captionfx/media.hpp>

#include <systemd/sd-bus.h>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

namespace captionfx {
namespace {

constexpr const char* kPrefix = "org.mpris.MediaPlayer2.";
constexpr const char* kPath = "/org/mpris/MediaPlayer2";
constexpr const char* kPlayer = "org.mpris.MediaPlayer2.Player";

class MprisNowPlaying final : public NowPlaying {
 public:
  MprisNowPlaying() : thread_([this] { run(); }) {}
  ~MprisNowPlaying() override {
    {
      std::lock_guard lock(mutex_);
      stopping_ = true;
    }
    wake_.notify_all();
    thread_.join();
  }

  [[nodiscard]] std::optional<Track> current() const override {
    std::lock_guard lock(mutex_);
    return track_;
  }

 private:
  void run() {
    sd_bus* bus = nullptr;
    std::unique_lock lock(mutex_);
    while (!stopping_) {
      lock.unlock();
      if (!bus && sd_bus_open_user(&bus) >= 0) sd_bus_set_method_call_timeout(bus, 500000);
      std::optional<Track> found;
      if (bus && !poll(bus, found)) {
        sd_bus_flush_close_unref(bus);  // reconnect on the next round
        bus = nullptr;
      }
      lock.lock();
      track_ = std::move(found);
      wake_.wait_for(lock, std::chrono::seconds(1), [this] { return stopping_; });
    }
    lock.unlock();
    if (bus) sd_bus_flush_close_unref(bus);
  }

  bool poll(sd_bus* bus, std::optional<Track>& found) {
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message* reply = nullptr;
    if (sd_bus_call_method(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                           "org.freedesktop.DBus", "ListNames", &err, &reply, "") < 0) {
      sd_bus_error_free(&err);
      return false;
    }
    char** names = nullptr;
    sd_bus_message_read_strv(reply, &names);
    sd_bus_message_unref(reply);
    for (char** n = names; n && *n; ++n) {
      if (!found && std::strncmp(*n, kPrefix, std::strlen(kPrefix)) == 0) {
        if (auto t = query_player(bus, *n)) found = std::move(t);
      }
      free(*n);
    }
    free(names);
    return true;
  }

  std::optional<Track> query_player(sd_bus* bus, const char* name) {
    sd_bus_error err = SD_BUS_ERROR_NULL;
    char* status = nullptr;
    if (sd_bus_get_property_string(bus, name, kPath, kPlayer, "PlaybackStatus", &err, &status) < 0) {
      sd_bus_error_free(&err);
      return std::nullopt;
    }
    const bool playing = status && std::strcmp(status, "Playing") == 0;
    free(status);
    if (!playing) return std::nullopt;

    Track track;
    track.player = name + std::strlen(kPrefix);
    sd_bus_message* reply = nullptr;
    if (sd_bus_get_property(bus, name, kPath, kPlayer, "Metadata", &err, &reply, "a{sv}") < 0) {
      sd_bus_error_free(&err);
      return track;
    }
    long long length = 0;
    if (sd_bus_message_enter_container(reply, 'a', "{sv}") > 0) {
      while (sd_bus_message_enter_container(reply, 'e', "sv") > 0) {
        const char* key = nullptr;
        if (sd_bus_message_read(reply, "s", &key) < 0) break;
        char type = 0;
        const char* contents = nullptr;
        sd_bus_message_peek_type(reply, &type, &contents);
        if (key && std::strcmp(key, "xesam:title") == 0 && contents && std::strcmp(contents, "s") == 0) {
          const char* title = nullptr;
          sd_bus_message_read(reply, "v", "s", &title);
          if (title) track.title = title;
        } else if (key && std::strcmp(key, "xesam:artist") == 0 && contents &&
                   std::strcmp(contents, "as") == 0) {
          sd_bus_message_enter_container(reply, 'v', "as");
          char** artists = nullptr;
          sd_bus_message_read_strv(reply, &artists);
          for (char** a = artists; a && *a; ++a) {
            if (!track.artist.empty()) track.artist += ", ";
            track.artist += *a;
            free(*a);
          }
          free(artists);
          sd_bus_message_exit_container(reply);
        } else if (key && std::strcmp(key, "mpris:length") == 0 && contents &&
                   (std::strcmp(contents, "x") == 0 || std::strcmp(contents, "t") == 0)) {
          int64_t v = 0;
          sd_bus_message_read(reply, "v", contents, &v);  // x and t are both 64 bits
          length = v;
        } else {
          sd_bus_message_skip(reply, "v");
        }
        sd_bus_message_exit_container(reply);
      }
    }
    sd_bus_message_unref(reply);
    // Still "Playing" with the position stuck (at the end of the track, or not moving):
    // it has stopped, whatever it says.
    int64_t position = -1;
    if (sd_bus_get_property_trivial(bus, name, kPath, kPlayer, "Position", &err, 'x', &position) < 0) {
      sd_bus_error_free(&err);
      position = -1;
    }
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (!progress_.playing(name, track.title, position, length, now)) return std::nullopt;
    return track;
  }

  mutable std::mutex mutex_;
  std::condition_variable wake_;
  bool stopping_ = false;
  std::optional<Track> track_;
  PlaybackProgress progress_;  ///< Only the polling thread uses it.
  std::thread thread_;  // last: starts after the members above exist
};

}  // namespace

std::unique_ptr<NowPlaying> make_now_playing() { return std::make_unique<MprisNowPlaying>(); }

}  // namespace captionfx
