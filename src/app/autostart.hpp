#pragma once

#include <filesystem>
#include <string>

namespace captionfx {

/// ~/.config/autostart/captionfx.desktop (XDG autostart). On Windows the entry is the
/// "CaptionFX" value of HKCU\Software\Microsoft\Windows\CurrentVersion\Run instead, and
/// this is empty.
std::filesystem::path autostart_path();
bool autostart_enabled();
/// Creates or removes the autostart entry; exec is the absolute program path.
bool set_autostart(bool enable, const std::string& exec, std::string* error = nullptr);

}  // namespace captionfx
