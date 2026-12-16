// "Now playing" on macOS, from two sources:
//
// MediaRemote, the system's own (Control Center's): any player, browsers included. It is
// private, and since macOS 15.4 it only answers Apple's processes, so mediaremote-adapter
// (third_party/mediaremote-adapter) has /usr/bin/perl load its framework and print the
// updates as JSON lines, one process for as long as CaptionFX runs. It is started through
// captionfx-now-playing.pl, which ends it when CaptionFX goes away, however it goes.
//
// AppleScript, asking Music and Spotify (the players with a scripting dictionary) directly:
// where the adapter isn't there, has stopped, or hasn't yet shown it is answered (macOS
// could close the way it works in any update). Only players already running are asked
// (asking one launches it), and only then is osascript started, so nothing runs while no
// player does. The first question to each player asks the user for Automation permission.
//
// A background thread does both: it reads the adapter as its updates come, and asks the
// players once a second; current() reads the cached result.

#include <captionfx/media.hpp>

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include <fcntl.h>
#include <mach-o/dyld.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern char** environ;

namespace captionfx {
namespace {

using Clock = std::chrono::steady_clock;

// ---- AppleScript: Music and Spotify ---------------------------------------------------------

struct Player {
  const char* bundle_id;
  const char* app;   ///< Its AppleScript name.
  const char* name;  ///< Track::player.
};

constexpr Player kPlayers[] = {
    {"com.apple.Music", "Music", "music"},
    {"com.spotify.client", "Spotify", "spotify"},
};

bool running(const char* bundle_id) {
  @autoreleasepool {
    NSArray* apps = [NSRunningApplication
        runningApplicationsWithBundleIdentifier:[NSString stringWithUTF8String:bundle_id]];
    return apps.count > 0;
  }
}

/// Runs osascript with the script on its standard input; its output, "" on failure.
std::string osascript(const std::string& script) {
  // Single quotes can't appear in the script below, so it passes through the shell as is.
  const std::string cmd = "/usr/bin/osascript -e '" + script + "' 2>/dev/null";
  std::FILE* p = popen(cmd.c_str(), "r");
  if (!p) return {};
  std::string out;
  char buf[512];
  while (size_t n = std::fread(buf, 1, sizeof buf, p)) out.append(buf, n);
  pclose(p);
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
  return out;
}

std::optional<Track> ask(const Player& player) {
  // "state<TAB>artist<TAB>title"; "is running" first so a player that just quit isn't relaunched.
  const std::string app = player.app;
  const std::string script =
      "if application \"" + app + "\" is running then tell application \"" + app +
      "\" to if player state is playing then return \"playing\" & tab & (artist of current track) & tab & "
      "(name of current track)";
  const std::string out = osascript(script);
  const auto t1 = out.find('\t');
  if (out.rfind("playing", 0) != 0 || t1 == std::string::npos) return std::nullopt;
  const auto t2 = out.find('\t', t1 + 1);
  Track t;
  t.player = player.name;
  if (t2 == std::string::npos) {
    t.title = out.substr(t1 + 1);
  } else {
    t.artist = out.substr(t1 + 1, t2 - t1 - 1);
    t.title = out.substr(t2 + 1);
  }
  if (t.artist == "missing value") t.artist.clear();
  return t;
}

std::optional<Track> ask_players() {
  for (const Player& p : kPlayers) {
    if (!running(p.bundle_id)) continue;
    if (auto t = ask(p)) return t;
  }
  return std::nullopt;
}

// ---- MediaRemote, through mediaremote-adapter -----------------------------------------------

constexpr const char* kScript = "captionfx-now-playing.pl";
constexpr const char* kFramework = "MediaRemoteAdapter.framework";

/// The folder with the adapter's framework and scripts: <prefix>/lib/captionfx/mediaremote-adapter
/// next to the installed program, or the build tree's; empty when there is none.
std::filesystem::path adapter_dir() {
  std::vector<std::filesystem::path> dirs;
  std::uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string exe(size, '\0');
  if (_NSGetExecutablePath(exe.data(), &size) == 0) {
    exe.resize(std::strlen(exe.c_str()));
    std::error_code ec;
    auto path = std::filesystem::canonical(exe, ec);
    if (ec) path = exe;
    dirs.push_back(path.parent_path().parent_path() / "lib/captionfx/mediaremote-adapter");
  }
#ifdef CAPTIONFX_MEDIAREMOTE_BUILD_DIR
  dirs.emplace_back(CAPTIONFX_MEDIAREMOTE_BUILD_DIR);
#endif
  for (const auto& d : dirs) {
    std::error_code ec;
    if (std::filesystem::exists(d / kScript, ec) && std::filesystem::exists(d / kFramework, ec)) return d;
  }
  return {};
}

/// Track::player for an app: its name, in lower case ("safari"), as the other platforms'.
std::string player_name(NSString* bundle_id) {
  NSString* name = nil;
  if (bundle_id.length) {
    NSArray<NSRunningApplication*>* apps = [NSRunningApplication runningApplicationsWithBundleIdentifier:bundle_id];
    name = apps.firstObject.localizedName;
    if (!name.length) name = [bundle_id componentsSeparatedByString:@"."].lastObject;
  }
  return name.length ? std::string(name.lowercaseString.UTF8String) : std::string("mediaremote");
}

NSString* string_value(NSDictionary* d, NSString* key) {
  id v = d[key];
  return [v isKindOfClass:[NSString class]] ? (NSString*)v : nil;
}

/// One line of the adapter's stream (--no-diff: each one the whole state).
struct Update {
  bool valid = false;      ///< A line of the stream at all.
  bool has_media = false;  ///< Some player reports something (playing or not).
  std::optional<Track> track;  ///< What plays, if anything does.
};

Update parse(const std::string& line) {
  Update u;
  @autoreleasepool {
    NSData* data = [NSData dataWithBytes:line.data() length:line.size()];
    id json = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
    if (![json isKindOfClass:[NSDictionary class]]) return u;
    id payload = ((NSDictionary*)json)[@"payload"];
    if (![payload isKindOfClass:[NSDictionary class]]) return u;
    u.valid = true;
    NSDictionary* p = payload;
    NSString* title = string_value(p, @"title");
    if (!title.length) return u;
    u.has_media = true;
    id playing = p[@"playing"];
    if (![playing isKindOfClass:[NSNumber class]] || ![playing boolValue]) return u;
    // A browser plays through a helper (com.apple.WebKit.GPU): the app is its parent.
    NSString* app = string_value(p, @"parentApplicationBundleIdentifier");
    if (!app.length) app = string_value(p, @"bundleIdentifier");
    Track t;
    t.player = player_name(app);
    t.title = title.UTF8String;
    if (NSString* artist = string_value(p, @"artist")) t.artist = artist.UTF8String;
    u.track = std::move(t);
  }
  return u;
}

/// The adapter's process: /usr/bin/perl captionfx-now-playing.pl ... stream.
class Adapter {
 public:
  Adapter() = default;
  Adapter(const Adapter&) = delete;
  Adapter& operator=(const Adapter&) = delete;
  ~Adapter() { stop(); }

  [[nodiscard]] bool running() const { return pid_ > 0; }
  [[nodiscard]] int fd() const { return out_; }

  /// Starts it; false (with the reason in error) when it can't.
  bool start(const std::filesystem::path& dir, std::string& error) {
    int in[2], out[2];
    if (pipe(in) != 0) {
      error = std::strerror(errno);
      return false;
    }
    if (pipe(out) != 0) {
      error = std::strerror(errno);
      close(in[0]);
      close(in[1]);
      return false;
    }
    // Ours: its standard input's writing end (held, never written: its end tells the watcher
    // CaptionFX is gone) and its output's reading end.
    fcntl(in[1], F_SETFD, FD_CLOEXEC);
    fcntl(out[0], F_SETFD, FD_CLOEXEC);
    fcntl(out[0], F_SETFL, O_NONBLOCK);

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, in[0], 0);
    posix_spawn_file_actions_adddup2(&fa, out[1], 1);
    posix_spawn_file_actions_adddup2(&fa, 2, 2);  // stderr kept (CaptionFX's log)
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    // Nothing else of CaptionFX's open in it; default signals, none blocked; its own process
    // group, so a terminal's Ctrl-C reaches CaptionFX only (which then ends it).
    sigset_t none, defaults;
    sigemptyset(&none);
    sigemptyset(&defaults);
    sigaddset(&defaults, SIGTERM);
    sigaddset(&defaults, SIGINT);
    sigaddset(&defaults, SIGPIPE);
    posix_spawnattr_setsigmask(&attr, &none);
    posix_spawnattr_setsigdefault(&attr, &defaults);
    posix_spawnattr_setpgroup(&attr, 0);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGMASK |
                                        POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETPGROUP);

    const std::string script = (dir / kScript).string();
    const std::string framework = (dir / kFramework).string();
    std::vector<std::string> args = {"/usr/bin/perl", script, framework, "stream",
                                     "--no-diff",     "--no-artwork", "--debounce=100"};
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = -1;
    const int rc = posix_spawn(&pid, argv[0], &fa, &attr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&attr);
    close(in[0]);
    close(out[1]);
    if (rc != 0) {
      error = std::string("/usr/bin/perl: ") + std::strerror(rc);
      close(in[1]);
      close(out[0]);
      return false;
    }
    pid_ = pid;
    in_ = in[1];
    out_ = out[0];
    buffer_.clear();
    return true;
  }

  /// Reads what it has printed; its complete lines in lines. False at its end (it exited).
  bool read(std::vector<std::string>& lines) {
    char buf[8192];
    for (;;) {
      const ssize_t n = ::read(out_, buf, sizeof buf);
      if (n > 0) {
        buffer_.append(buf, static_cast<size_t>(n));
        continue;
      }
      if (n < 0 && errno == EINTR) continue;
      const bool open = n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
      for (size_t nl; (nl = buffer_.find('\n')) != std::string::npos;) {
        lines.push_back(buffer_.substr(0, nl));
        buffer_.erase(0, nl + 1);
      }
      if (buffer_.size() > (1u << 20)) buffer_.clear();  // no line is this long: not its output
      return open;
    }
  }

  /// Ends it (SIGTERM, then SIGKILL after a second) and returns how it exited.
  int stop() {
    if (pid_ <= 0) return 0;
    if (in_ >= 0) close(in_);  // the watcher's cue too
    in_ = -1;
    kill(pid_, SIGTERM);
    int status = 0;
    const auto deadline = Clock::now() + std::chrono::seconds(1);
    while (waitpid(pid_, &status, WNOHANG) == 0) {
      if (Clock::now() >= deadline) {
        kill(pid_, SIGKILL);
        waitpid(pid_, &status, 0);
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    close_fds();
    return status;
  }

  /// After read() returned false: waits for it and returns how it exited.
  int reap() {
    int status = 0;
    if (pid_ > 0) {
      // Its watcher (if it outlived it) ends at this end of its input.
      if (in_ >= 0) close(in_);
      in_ = -1;
      while (waitpid(pid_, &status, 0) < 0 && errno == EINTR) {
      }
    }
    close_fds();
    return status;
  }

 private:
  void close_fds() {
    if (in_ >= 0) close(in_);
    if (out_ >= 0) close(out_);
    in_ = out_ = -1;
    pid_ = -1;
  }

  pid_t pid_ = -1;
  int in_ = -1;
  int out_ = -1;
  std::string buffer_;
};

std::string describe(int status) {
  if (WIFEXITED(status)) return "exit status " + std::to_string(WEXITSTATUS(status));
  if (WIFSIGNALED(status)) return "signal " + std::to_string(WTERMSIG(status));
  return "status " + std::to_string(status);
}

// ---- the backend --------------------------------------------------------------------------

class MacNowPlaying final : public NowPlaying {
 public:
  MacNowPlaying() {
    if (pipe(wake_) == 0) {
      fcntl(wake_[0], F_SETFD, FD_CLOEXEC);
      fcntl(wake_[1], F_SETFD, FD_CLOEXEC);
    } else {
      wake_[0] = wake_[1] = -1;
    }
    thread_ = std::thread([this] { run(); });
  }
  ~MacNowPlaying() override {
    {
      std::lock_guard lock(mutex_);
      stopping_ = true;
    }
    if (wake_[1] >= 0) {
      const char c = 0;
      (void)!write(wake_[1], &c, 1);
    }
    thread_.join();
    for (int fd : wake_)
      if (fd >= 0) close(fd);
  }

  [[nodiscard]] std::optional<Track> current() const override {
    std::lock_guard lock(mutex_);
    return track_;
  }

 private:
  [[nodiscard]] bool stopping() const {
    std::lock_guard lock(mutex_);
    return stopping_;
  }

  void run() {
    const std::filesystem::path dir = adapter_dir();
    Adapter adapter;
    std::optional<Track> from_adapter;
    bool answered = false;  // the adapter has reported some player: MediaRemote answers it
    auto next_start = Clock::now();
    auto started = Clock::now();
    auto backoff = std::chrono::seconds(5);
    auto next_ask = Clock::now();
    std::optional<Track> from_players;

    while (!stopping()) {
      const auto now = Clock::now();
      if (!dir.empty() && !adapter.running() && now >= next_start) {
        std::string error;
        if (adapter.start(dir, error)) {
          started = now;
        } else {
          std::cerr << "captionfx: now playing: MediaRemote's adapter didn't start (" << error
                    << "); asking Music and Spotify instead\n";
          next_start = now + backoff;
          backoff = std::min<std::chrono::seconds>(backoff * 2, std::chrono::minutes(5));
        }
      }

      // Music and Spotify, while the adapter can't be relied on (not there, not running, or
      // not yet shown to be answered) and reports nothing playing.
      const bool rely = adapter.running() && answered;
      if (rely || from_adapter) {
        from_players.reset();
      } else if (now >= next_ask) {
        from_players = ask_players();
        next_ask = Clock::now() + std::chrono::seconds(1);
      }
      {
        std::lock_guard lock(mutex_);
        track_ = from_adapter ? from_adapter : from_players;
      }

      // Until the adapter prints, the next question to the players, the next start, or a stop.
      auto until = Clock::now() + std::chrono::seconds(1);
      if (!rely) until = std::min(until, next_ask);
      if (!dir.empty() && !adapter.running()) until = std::min(until, next_start);
      const auto wait = std::chrono::duration_cast<std::chrono::milliseconds>(until - Clock::now()).count();
      pollfd fds[2] = {{wake_[0], POLLIN, 0}, {adapter.fd(), POLLIN, 0}};
      const int n = poll(fds, adapter.running() ? 2 : 1, static_cast<int>(std::max<long long>(wait, 0)));
      if (n <= 0 || !adapter.running() || !(fds[1].revents & (POLLIN | POLLHUP | POLLERR))) continue;

      std::vector<std::string> lines;
      const bool open = adapter.read(lines);
      for (const auto& line : lines) {
        const Update u = parse(line);
        if (!u.valid) continue;
        answered = answered || u.has_media;
        from_adapter = u.track;
      }
      if (!open) {
        const int status = adapter.reap();
        from_adapter.reset();
        answered = false;
        if (stopping()) break;
        // Started again later; sooner after a long run than after one that ended at once.
        if (Clock::now() - started > std::chrono::minutes(1)) backoff = std::chrono::seconds(5);
        std::cerr << "captionfx: now playing: MediaRemote's adapter ended (" << describe(status)
                  << "); asking Music and Spotify until it is started again in " << backoff.count() << " s\n";
        next_start = Clock::now() + backoff;
        backoff = std::min<std::chrono::seconds>(backoff * 2, std::chrono::minutes(5));
      }
    }
    adapter.stop();
  }

  mutable std::mutex mutex_;
  bool stopping_ = false;
  std::optional<Track> track_;
  int wake_[2] = {-1, -1};  ///< The destructor's wake-up for the thread's poll().
  std::thread thread_;
};

}  // namespace

std::unique_ptr<NowPlaying> make_now_playing() { return std::make_unique<MacNowPlaying>(); }

}  // namespace captionfx
