#include "autostart.hpp"

#include <captionfx/config.hpp>

#include <cstdlib>
#include <fstream>

#ifdef _WIN32
#include <windows.h>
#endif

namespace captionfx {

#ifdef _WIN32

namespace {
constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kValue = L"CaptionFX";

std::wstring widen(const std::string& s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring out(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
  return out;
}
}  // namespace

std::filesystem::path autostart_path() { return {}; }

bool autostart_enabled() {
  return RegGetValueW(HKEY_CURRENT_USER, kRunKey, kValue, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

bool set_autostart(bool enable, const std::string& exec, std::string* error) {
  HKEY key = nullptr;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
    if (error) *error = "cannot open the Run key in the registry";
    return false;
  }
  LSTATUS rc = ERROR_SUCCESS;
  if (enable) {
    std::wstring command = L"\"" + std::filesystem::path(widen(exec)).make_preferred().wstring() + L"\"";
    rc = RegSetValueExW(key, kValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
                        static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
  } else {
    rc = RegDeleteValueW(key, kValue);
    if (rc == ERROR_FILE_NOT_FOUND) rc = ERROR_SUCCESS;
  }
  RegCloseKey(key);
  if (rc != ERROR_SUCCESS && error) *error = "cannot change the Run entry in the registry";
  return rc == ERROR_SUCCESS;
}

#elif defined(__APPLE__)

// A LaunchAgent: launchd starts it at login.
std::filesystem::path autostart_path() {
  const char* home = std::getenv("HOME");
  return std::filesystem::path(home ? home : ".") / "Library" / "LaunchAgents" / "com.wheresjames.captionfx.plist";
}

bool autostart_enabled() {
  std::error_code ec;
  return std::filesystem::exists(autostart_path(), ec);
}

namespace {
std::string xml_escape(const std::string& s) {
  std::string out;
  for (char c : s) {
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else out += c;
  }
  return out;
}
}  // namespace

bool set_autostart(bool enable, const std::string& exec, std::string* error) {
  const auto path = autostart_path();
  std::error_code ec;
  if (!enable) {
    std::filesystem::remove(path, ec);
    if (ec && error) *error = ec.message();
    return !ec;
  }
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::trunc);
  if (!out) {
    if (error) *error = "cannot write " + path.string();
    return false;
  }
  out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
         "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
         "<plist version=\"1.0\">\n<dict>\n"
         "  <key>Label</key><string>com.wheresjames.captionfx</string>\n"
         "  <key>ProgramArguments</key><array><string>" << xml_escape(exec) << "</string></array>\n"
         "  <key>RunAtLoad</key><true/>\n"
         "  <key>ProcessType</key><string>Interactive</string>\n"
         "</dict>\n</plist>\n";
  return static_cast<bool>(out);
}

#else

std::filesystem::path autostart_path() {
  return default_config_path().parent_path().parent_path() / "autostart" / "captionfx.desktop";
}

bool autostart_enabled() {
  std::error_code ec;
  return std::filesystem::exists(autostart_path(), ec);
}

bool set_autostart(bool enable, const std::string& exec, std::string* error) {
  const auto path = autostart_path();
  std::error_code ec;
  if (!enable) {
    std::filesystem::remove(path, ec);
    if (ec && error) *error = ec.message();
    return !ec;
  }
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::trunc);
  if (!out) {
    if (error) *error = "cannot write " + path.string();
    return false;
  }
  out << "[Desktop Entry]\n"
         "Type=Application\n"
         "Name=CaptionFX\n"
         "Comment=Audio effects in the active title bar\n"
         "Exec=\"" << exec << "\"\n"
         "Icon=captionfx\n"
         "Terminal=false\n"
         "X-GNOME-Autostart-enabled=true\n";
  return static_cast<bool>(out);
}

#endif

}  // namespace captionfx
