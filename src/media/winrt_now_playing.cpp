// "Now playing" on Windows through the system media sessions (the System Media Transport
// Controls every media app publishes to: the volume flyout's player). A background thread
// polls them twice a second; current() only reads the cached result. The Windows
// counterpart of the MPRIS reader.

#include <captionfx/media.hpp>

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace captionfx {
namespace {

using winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession;
using winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager;
using winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionPlaybackStatus;

/// The player's name from its app id: "Spotify.exe" -> "Spotify",
/// "Microsoft.ZuneMusic_8wekyb3d8bbwe!Microsoft.ZuneMusic" -> "Microsoft.ZuneMusic".
std::string player_name(const winrt::hstring& app_id) {
  std::string id = winrt::to_string(app_id);
  if (const auto bang = id.rfind('!'); bang != std::string::npos) id = id.substr(bang + 1);
  if (id.size() > 4 && (id.ends_with(".exe") || id.ends_with(".EXE"))) id.resize(id.size() - 4);
  if (const auto slash = id.find_last_of("\\/"); slash != std::string::npos) id = id.substr(slash + 1);
  return id;
}

class WinrtNowPlaying final : public NowPlaying {
 public:
  WinrtNowPlaying() : thread_([this] { run(); }) {}
  ~WinrtNowPlaying() override {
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
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    GlobalSystemMediaTransportControlsSessionManager manager{nullptr};
    std::unique_lock lock(mutex_);
    while (!stopping_) {
      lock.unlock();
      std::optional<Track> found;
      try {
        if (!manager) manager = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
        found = poll(manager);
      } catch (const winrt::hresult_error&) {
        manager = nullptr;  // ask again on the next round
      }
      lock.lock();
      track_ = std::move(found);
      wake_.wait_for(lock, std::chrono::milliseconds(500), [this] { return stopping_; });
    }
    lock.unlock();
    manager = nullptr;
    winrt::uninit_apartment();
  }

  /// The session that is playing: the system's current one when it plays, else the first
  /// that does.
  static std::optional<Track> poll(const GlobalSystemMediaTransportControlsSessionManager& manager) {
    if (auto current = manager.GetCurrentSession(); current && playing(current)) return track_of(current);
    for (const auto& session : manager.GetSessions())
      if (playing(session)) return track_of(session);
    return std::nullopt;
  }

  static bool playing(const GlobalSystemMediaTransportControlsSession& session) {
    const auto info = session.GetPlaybackInfo();
    return info && info.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
  }

  static Track track_of(const GlobalSystemMediaTransportControlsSession& session) {
    Track track;
    track.player = player_name(session.SourceAppUserModelId());
    if (const auto props = session.TryGetMediaPropertiesAsync().get()) {
      track.title = winrt::to_string(props.Title());
      track.artist = winrt::to_string(props.Artist());
    }
    return track;
  }

  mutable std::mutex mutex_;
  std::condition_variable wake_;
  bool stopping_ = false;
  std::optional<Track> track_;
  std::thread thread_;  // last: starts after the members above exist
};

}  // namespace

std::unique_ptr<NowPlaying> make_now_playing() { return std::make_unique<WinrtNowPlaying>(); }

}  // namespace captionfx
