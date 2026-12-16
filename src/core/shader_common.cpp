// GL-independent parts of the shader layer: parameters, audio packing, discovery.

#include <captionfx/shader.hpp>

#include <captionfx/config.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <optional>
#include <set>
#include <sstream>
#ifdef _WIN32
#include <windows.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>

#include <cstdint>
#include <cstring>
#endif

namespace captionfx {

namespace {

std::string trim_copy(std::string_view v) {
  while (!v.empty() && std::isspace(static_cast<unsigned char>(v.front()))) v.remove_prefix(1);
  while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.remove_suffix(1);
  return std::string(v);
}

/// Rest of a line as a label: trimmed, surrounding quotes removed.
std::string label_from(std::istringstream& words) {
  std::string rest;
  std::getline(words, rest);
  rest = trim_copy(rest);
  if (rest.size() >= 2 && rest.front() == '"' && rest.back() == '"') rest = rest.substr(1, rest.size() - 2);
  return rest;
}

bool is_identifier(const std::string& n) {
  return !n.empty() && !std::isdigit(static_cast<unsigned char>(n[0])) &&
         std::all_of(n.begin(), n.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}

/// Text after "// @tag" on a comment line, or nullopt.
std::optional<std::string> directive(const std::string& line, std::string_view tag) {
  const size_t slashes = line.find("//");
  if (slashes == std::string::npos) return std::nullopt;
  const size_t at = line.find(tag, slashes);
  if (at == std::string::npos) return std::nullopt;
  // Only whitespace may sit between "//" and the tag, and a word boundary must follow it.
  for (size_t i = slashes + 2; i < at; ++i)
    if (!std::isspace(static_cast<unsigned char>(line[i]))) return std::nullopt;
  const size_t after = at + tag.size();
  if (after < line.size() && !std::isspace(static_cast<unsigned char>(line[after]))) return std::nullopt;
  return line.substr(after);
}

}  // namespace

std::string ShaderParam::value_string() const {
  switch (type) {
    case ShaderParamType::Color: return to_hex_color(color);
    case ShaderParamType::Toggle: return value > 0.5f ? "1" : "0";
    case ShaderParamType::Choice: return std::to_string(static_cast<int>(value));
    case ShaderParamType::Float: break;
  }
  std::ostringstream os;
  os << value;
  return os.str();
}

bool ShaderParam::set_value(std::string_view text) {
  const std::string t = trim_copy(text);
  if (type == ShaderParamType::Color) {
    const auto c = parse_hex_color(t);
    if (!c) return false;
    color = *c;
    return true;
  }
  if (type == ShaderParamType::Choice) {
    for (size_t i = 0; i < choices.size(); ++i) {  // a label works too ("Fast")
      std::string a = choices[i], b = t;
      for (char& c : a) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      for (char& c : b) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      if (a == b) {
        value = static_cast<float>(i);
        return true;
      }
    }
    char* end = nullptr;
    const long index = std::strtol(t.c_str(), &end, 10);
    if (t.empty() || end != t.c_str() + t.size() || index < 0 || index >= static_cast<long>(choices.size()))
      return false;
    value = static_cast<float>(index);
    return true;
  }
  if (type == ShaderParamType::Toggle && (t == "true" || t == "false")) {
    value = t == "true" ? 1.0f : 0.0f;
    return true;
  }
  char* end = nullptr;
  const float v = std::strtof(t.c_str(), &end);
  if (t.empty() || end != t.c_str() + t.size()) return false;
  value = type == ShaderParamType::Toggle ? (v > 0.5f ? 1.0f : 0.0f) : std::clamp(v, min, max);
  return true;
}

std::vector<ShaderParam> parse_shader_params(const std::string& source) {
  std::vector<ShaderParam> params;
  std::istringstream in(source);
  for (std::string line; std::getline(in, line);) {
    ShaderParam p;
    if (auto rest = directive(line, "@param")) {
      std::istringstream words(*rest);
      if (!(words >> p.name >> p.min >> p.max >> p.value)) continue;
      if (p.min > p.max) std::swap(p.min, p.max);
      p.value = std::clamp(p.value, p.min, p.max);
      p.label = label_from(words);
    } else if (auto rest = directive(line, "@color")) {
      std::istringstream words(*rest);
      std::string hex;
      if (!(words >> p.name >> hex)) continue;
      const auto c = parse_hex_color(hex);
      if (!c) continue;
      p.type = ShaderParamType::Color;
      p.color = *c;
      p.label = label_from(words);
    } else if (auto rest = directive(line, "@choice")) {
      std::istringstream words(*rest);
      std::string list;
      int index = 0;
      if (!(words >> p.name >> std::quoted(list) >> index)) continue;
      for (size_t pos = 0; pos <= list.size();) {
        const size_t bar = list.find('|', pos);
        const std::string item = trim_copy(list.substr(pos, bar - pos));
        if (!item.empty()) p.choices.push_back(item);
        if (bar == std::string::npos) break;
        pos = bar + 1;
      }
      if (p.choices.empty()) continue;
      p.type = ShaderParamType::Choice;
      p.min = 0.0f;
      p.max = static_cast<float>(p.choices.size() - 1);
      p.value = static_cast<float>(std::clamp(index, 0, static_cast<int>(p.choices.size()) - 1));
      p.label = label_from(words);
    } else if (auto rest = directive(line, "@toggle")) {
      std::istringstream words(*rest);
      int on = 0;
      if (!(words >> p.name >> on)) continue;
      p.type = ShaderParamType::Toggle;
      p.min = 0.0f;
      p.max = 1.0f;
      p.value = on ? 1.0f : 0.0f;
      p.label = label_from(words);
    } else {
      continue;
    }
    if (!is_identifier(p.name)) continue;
    if (std::any_of(params.begin(), params.end(), [&](const ShaderParam& q) { return q.name == p.name; })) continue;
    if (p.label.empty()) p.label = p.name;
    params.push_back(std::move(p));
  }
  return params;
}

std::string expand_shader_includes(const std::string& source, const std::filesystem::path& effect_dir,
                                   std::string* error) {
  std::vector<std::filesystem::path> include_dirs = {effect_dir / "include"};
  for (const auto& d : shader_search_dirs()) include_dirs.push_back(d / "include");
  std::ostringstream out;
  std::istringstream in(source);
  int line_no = 0;
  int source_index = 0;
  for (std::string line; std::getline(in, line);) {
    ++line_no;
    const size_t first = line.find_first_not_of(" \t");
    if (first == std::string::npos || line.compare(first, 8, "#include") != 0) {
      out << line << "\n";
      continue;
    }
    const size_t open = line.find('"', first);
    const size_t close = open == std::string::npos ? open : line.find('"', open + 1);
    const std::string name = close == std::string::npos ? std::string() : line.substr(open + 1, close - open - 1);
    std::string text;
    bool found = false;
    if (!name.empty() && name.find("..") == std::string::npos) {
      for (const auto& dir : include_dirs) {
        std::ifstream f(dir / name, std::ios::binary);
        if (!f) continue;
        std::stringstream ss;
        ss << f.rdbuf();
        text = ss.str();
        found = true;
        break;
      }
    }
    if (!found || text.find("#include") != std::string::npos) {
      if (error)
        *error += "line " + std::to_string(line_no) + ": " +
                  (found ? "nested #include in '" + name + "' is not supported" : "cannot find '" + name + "'") + "\n";
      out << "// " << line << "\n";
      continue;
    }
    // Included code is its own source string; then resume the effect at its next line.
    out << "#line 1 " << ++source_index << "\n" << text;
    if (!text.empty() && text.back() != '\n') out << "\n";
    out << "#line " << (line_no + 1) << " 0\n";
  }
  return out.str();
}

bool shader_draws_title(const std::string& source) {
  std::istringstream in(source);
  for (std::string line; std::getline(in, line);)
    if (directive(line, "@titletext")) return true;
  return false;
}

TextOnlyRule shader_text_only(const std::string& source) {
  std::istringstream in(source);
  for (std::string line; std::getline(in, line);) {
    auto rest = directive(line, "@textonly");
    if (!rest) continue;
    TextOnlyRule rule;
    rule.declared = true;
    std::istringstream words(*rest);
    std::string word, name;
    if (words >> word && word == "unless" && words >> name) rule.unless = name;
    return rule;
  }
  return {};
}

bool text_only_active(const TextOnlyRule& rule, const std::vector<ShaderParam>& params,
                      const std::map<std::string, std::string>& overrides) {
  if (!rule.declared) return false;
  if (rule.unless.empty()) return true;
  for (ShaderParam p : params) {
    if (p.name != rule.unless) continue;
    if (auto it = overrides.find(p.name); it != overrides.end()) p.set_value(it->second);
    return p.value < 0.5f;  // the effect's own background is off
  }
  return true;  // unknown toggle: treat as text only
}

std::string load_shader_source(const std::filesystem::path& path, std::string* error) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return expand_shader_includes(ss.str(), path.parent_path(), error);
}

std::map<int, std::string> parse_shader_errors(const std::string& log) {
  std::map<int, std::string> errors;
  std::istringstream in(log);
  for (std::string line; std::getline(in, line);) {
    size_t i = line.find_first_not_of(" \t");
    if (i == std::string::npos) continue;
    if (line.compare(i, 6, "ERROR:") == 0) i = line.find_first_not_of(" \t", i + 6);
    // Source-string index, then ':' or '(' and the line number.
    size_t j = i;
    while (j < line.size() && std::isdigit(static_cast<unsigned char>(line[j]))) ++j;
    if (j == i || j >= line.size() || (line[j] != ':' && line[j] != '(')) continue;
    if (line.compare(i, j - i, "0") != 0) continue;  // an included file, not the effect itself
    size_t k = ++j;
    while (k < line.size() && std::isdigit(static_cast<unsigned char>(line[k]))) ++k;
    if (k == j) continue;
    std::string& msg = errors[std::stoi(line.substr(j, k - j))];
    msg += (msg.empty() ? "" : "\n") + trim_copy(line);
  }
  return errors;
}

void fill_shader_audio(const AudioFrame& audio, ShaderInputs& in) {
  // Stretch the log-spaced bands across 512 texels (linear interpolation).
  for (int i = 0; i < 512; ++i) {
    const float f = static_cast<float>(i) / 511.0f * (AudioFrame::kBands - 1);
    const int b = static_cast<int>(f);
    const int b1 = std::min(b + 1, AudioFrame::kBands - 1);
    in.spectrum[i] = audio.spectrum[b] + (audio.spectrum[b1] - audio.spectrum[b]) * (f - b);
  }
  static_assert(AudioFrame::kWaveformSize == 512);
  std::copy(std::begin(audio.waveform), std::end(audio.waveform), in.waveform);
  in.level = audio.level;
  in.peak = audio.peak;
  in.beats = static_cast<int>(audio.beat_count);
  in.excite = audio.excite;
  in.mood = audio.mood;
  in.shocks = static_cast<int>(audio.shock_count);
}

namespace {

std::string env(const char* name) {
  const char* v = std::getenv(name);
  return v ? v : "";
}

std::filesystem::path executable_dir() {
#ifdef _WIN32
  std::wstring path(MAX_PATH, L'\0');
  for (;;) {
    const DWORD n = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (n == 0) return {};
    if (n < path.size()) {
      path.resize(n);
      return std::filesystem::path(path).parent_path();
    }
    path.resize(path.size() * 2);
  }
#elif defined(__APPLE__)
  std::uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string path(size, '\0');
  if (_NSGetExecutablePath(path.data(), &size) != 0) return {};
  path.resize(std::strlen(path.c_str()));
  std::error_code ec;
  const auto exe = std::filesystem::canonical(path, ec);
  return ec ? std::filesystem::path(path).parent_path() : exe.parent_path();
#else
  std::error_code ec;
  const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
  return ec ? std::filesystem::path() : exe.parent_path();
#endif
}

#ifdef _WIN32
std::filesystem::path wenv(const wchar_t* name) {
  const wchar_t* v = _wgetenv(name);
  return v ? std::filesystem::path(v) : std::filesystem::path();
}
#endif

}  // namespace

std::vector<std::filesystem::path> shader_search_dirs() {
  std::vector<std::filesystem::path> dirs;
#ifdef _WIN32
  // Next to config.toml (%APPDATA%), then the install's share/ (and the source tree).
  dirs.push_back(default_config_path().parent_path() / "effects");
#if defined(CAPTIONFX_SOURCE_EFFECTS_DIR) && defined(CAPTIONFX_BUILD_DIR)
  if (const auto exe = executable_dir();
      !exe.empty() && exe.generic_string().rfind(std::filesystem::path(CAPTIONFX_BUILD_DIR).generic_string(), 0) == 0)
    dirs.push_back(CAPTIONFX_SOURCE_EFFECTS_DIR);
#endif
  if (const auto local = wenv(L"LOCALAPPDATA"); !local.empty()) dirs.push_back(local / "captionfx/effects");
  if (const auto exe = executable_dir(); !exe.empty()) dirs.push_back(exe.parent_path() / "share/captionfx/effects");
#ifdef CAPTIONFX_SOURCE_EFFECTS_DIR
  dirs.push_back(CAPTIONFX_SOURCE_EFFECTS_DIR);
#endif
  return dirs;
#elif defined(__APPLE__)
  // Next to config.toml (~/Library/Application Support/CaptionFX), then the install's.
  dirs.push_back(default_config_path().parent_path() / "effects");
#if defined(CAPTIONFX_SOURCE_EFFECTS_DIR) && defined(CAPTIONFX_BUILD_DIR)
  if (const auto exe = executable_dir(); !exe.empty() && exe.string().rfind(CAPTIONFX_BUILD_DIR, 0) == 0)
    dirs.push_back(CAPTIONFX_SOURCE_EFFECTS_DIR);
#endif
  if (const auto exe = executable_dir(); !exe.empty()) {
    dirs.push_back(exe.parent_path() / "share/captionfx/effects");  // <prefix>/bin/../share
    dirs.push_back(exe.parent_path() / "Resources/effects");        // CaptionFX.app/Contents/MacOS/..
  }
#ifdef CAPTIONFX_SOURCE_EFFECTS_DIR
  dirs.push_back(CAPTIONFX_SOURCE_EFFECTS_DIR);
#endif
  return dirs;
#else
  const std::filesystem::path home = env("HOME");
  std::filesystem::path config = env("XDG_CONFIG_HOME");
  if (config.empty()) config = home / ".config";
  dirs.push_back(config / "captionfx/effects");  // the user's own effects win
#if defined(CAPTIONFX_SOURCE_EFFECTS_DIR) && defined(CAPTIONFX_BUILD_DIR)
  // Running from a build tree: the source effects are newer than anything installed.
  if (const auto exe = executable_dir();
      !exe.empty() && exe.string().rfind(CAPTIONFX_BUILD_DIR, 0) == 0)
    dirs.push_back(CAPTIONFX_SOURCE_EFFECTS_DIR);
#endif
  std::filesystem::path data = env("XDG_DATA_HOME");
  if (data.empty()) data = home / ".local/share";
  dirs.push_back(data / "captionfx/effects");
  if (const auto exe = executable_dir(); !exe.empty())
    dirs.push_back(exe.parent_path() / "share/captionfx/effects");  // <prefix>/bin/../share
  std::string data_dirs = env("XDG_DATA_DIRS");
  if (data_dirs.empty()) data_dirs = "/usr/local/share:/usr/share";
  for (size_t pos = 0; pos <= data_dirs.size();) {
    const size_t colon = data_dirs.find(':', pos);
    dirs.push_back(std::filesystem::path(data_dirs.substr(pos, colon - pos)) / "captionfx/effects");
    if (colon == std::string::npos) break;
    pos = colon + 1;
  }
#ifdef CAPTIONFX_SOURCE_EFFECTS_DIR
  dirs.push_back(CAPTIONFX_SOURCE_EFFECTS_DIR);  // last resort, e.g. tools run from elsewhere
#endif
  return dirs;
#endif
}

std::filesystem::path find_shader(const std::string& name_or_path) {
  if (name_or_path.empty()) return {};
  std::error_code ec;
  const std::filesystem::path direct(name_or_path);
  if (direct.extension() == ".glsl" && std::filesystem::is_regular_file(direct, ec)) return direct;
  for (const auto& dir : shader_search_dirs()) {
    const auto p = dir / (name_or_path + ".glsl");
    if (std::filesystem::is_regular_file(p, ec)) return p;
  }
  return {};
}

std::filesystem::path user_shader_dir() { return shader_search_dirs().front(); }

ShaderInfo read_shader_info(const std::filesystem::path& path) {
  ShaderInfo info;
  info.path = path;
  info.id = path.stem().string();
  info.title = info.id;
  std::ifstream in(path, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  const std::string raw = ss.str();
  std::istringstream lines(raw);
  for (std::string line; std::getline(lines, line);) {
    if (auto v = directive(line, "@name"); v && !trim_copy(*v).empty()) info.title = trim_copy(*v);
    if (auto v = directive(line, "@description"); v && info.description.empty()) info.description = trim_copy(*v);
  }
  info.params = parse_shader_params(expand_shader_includes(raw, path.parent_path()));  // incl. included options
  std::error_code ec;
  const auto dir = std::filesystem::weakly_canonical(user_shader_dir(), ec);
  info.user = !ec && std::filesystem::weakly_canonical(path.parent_path(), ec) == dir;
  return info;
}

std::vector<ShaderInfo> list_shader_infos() {
  std::vector<ShaderInfo> infos;
  for (const auto& name : list_shaders())
    if (auto path = find_shader(name); !path.empty()) infos.push_back(read_shader_info(path));
  std::sort(infos.begin(), infos.end(), [](const ShaderInfo& a, const ShaderInfo& b) { return a.title < b.title; });
  return infos;
}

std::string new_shader_template(const std::string& title) {
  return "// @name " + title + R"(
// @description What this effect does, in one line.
// @param speed 0.0 3.0 1.0 "Speed"
// @color tint #40c0ff "Colour"
// @toggle flash 1 "Flash on beats"

// fragCoord is in pixels from the bottom-left; iResolution.xy is the strip size.
// iChannel0: audio (row y=0.25 spectrum 0..1, row y=0.75 waveform around 0.5).
// iChannel1: the previous frame. cfxLevel, cfxBeat (1 -> 0 after a beat), cfxAccent.
void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  float band = texture(iChannel0, vec2(uv.x, 0.25)).r;
  float wave = 0.5 + 0.5 * sin(uv.x * 20.0 - iTime * 3.0 * speed);
  vec3 color = tint * (0.2 + band) * wave;
  if (flash) color += vec3(0.6) * cfxBeat;
  vec3 previous = texture(iChannel1, uv).rgb * 0.8;  // trails
  fragColor = vec4(max(color, previous), 1.0);
}
)";
}

std::vector<std::string> list_shaders() {
  std::set<std::string> names;
  for (const auto& dir : shader_search_dirs()) {
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec))
      if (entry.path().extension() == ".glsl") names.insert(entry.path().stem().string());
  }
  return {names.begin(), names.end()};
}

}  // namespace captionfx
