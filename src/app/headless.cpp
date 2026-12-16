#include "headless.hpp"

#include "controller.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include <poll.h>
#endif

#include <atomic>
#include <chrono>
#include <csignal>
#include <iostream>

namespace captionfx {
namespace {
std::atomic<bool> g_stop{false};
void on_signal(int) { g_stop = true; }

std::filesystem::file_time_type mtime(const std::filesystem::path& p) {
  std::error_code ec;
  auto t = std::filesystem::last_write_time(p, ec);
  return ec ? std::filesystem::file_time_type{} : t;
}

Config load_or_default(const std::filesystem::path& path) {
  Config config;
  std::vector<std::string> warnings;
  if (!load_config(path, config, &warnings)) std::cerr << "captionfx: cannot read " << path << "\n";
  for (const auto& w : warnings) std::cerr << "captionfx: " << path.filename().string() << ": " << w << "\n";
  return config;
}
}  // namespace

int run_headless(const std::filesystem::path& config_path) {
  std::signal(SIGINT, on_signal);
  std::signal(SIGTERM, on_signal);

  Controller controller;
  std::string error;
  if (!controller.start(load_or_default(config_path), &error)) {
    std::cerr << "captionfx: " << error << "\n";
    return 1;
  }
  std::cerr << "captionfx: running headless with " << config_path << " (" << controller.stats().overlay_status
            << ")\n";

  using clock = std::chrono::steady_clock;
  auto next_frame = clock::now();
  auto next_check = clock::now() + std::chrono::seconds(1);
  auto last_mtime = mtime(config_path);
  while (!g_stop) {
    const auto now = clock::now();
    if (now >= next_frame) {
      controller.process_events();
      controller.tick();
      next_frame += controller.frame_interval();
      if (next_frame < now) next_frame = now + controller.frame_interval();  // don't spiral
    }
    if (now >= next_check) {
      next_check = now + std::chrono::seconds(1);
      if (const auto m = mtime(config_path); m != last_mtime) {
        last_mtime = m;
        controller.apply(load_or_default(config_path));
        std::cerr << "captionfx: configuration reloaded\n";
      }
    }
    const auto wait = std::chrono::duration_cast<std::chrono::milliseconds>(next_frame - clock::now());
#ifdef _WIN32
    // Wait for the next frame or a window message (the overlay's window); WM_QUIT stops.
    MsgWaitForMultipleObjects(0, nullptr, FALSE, static_cast<DWORD>(std::max<long long>(0, wait.count())), QS_ALLINPUT);
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) g_stop = true;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    controller.process_events();
#else
    pollfd pfd{controller.event_fd(), POLLIN, 0};
    poll(&pfd, 1, static_cast<int>(std::max<long long>(0, wait.count())));
    if (pfd.revents & POLLIN) controller.process_events();
#endif
  }
  return 0;
}

}  // namespace captionfx
