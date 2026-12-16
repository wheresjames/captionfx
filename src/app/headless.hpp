#pragma once

#include <filesystem>

namespace captionfx {

/// Runs without any UI until SIGINT/SIGTERM, reloading the config file when it changes.
int run_headless(const std::filesystem::path& config_path);

}  // namespace captionfx
