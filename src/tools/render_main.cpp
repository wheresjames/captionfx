// captionfx-render: renders an effect offline into a PNG contact sheet.
// Used to tune effects and as a smoke test that needs no display or audio.

#include "png_writer.hpp"

#include <captionfx/analyzer.hpp>
#include <captionfx/engine.hpp>
#include <captionfx/shader.hpp>
#include <captionfx/text.hpp>
#include <captionfx/mood.hpp>
#include <captionfx/test_signals.hpp>
#include <captionfx/wav.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

using namespace captionfx;

namespace {
void usage() {
  std::cout << "Usage: captionfx-render [options] OUT.png\n\n"
               "  --colors ID --fade ID --draw ID   Effect layers (see --list)\n"
               "  --wav FILE        Audio input (default: built-in test signal)\n"
               "  --signal NAME     A standard test signal as input (see --list-signals)\n"
               "  --list-signals    List the standard test signals\n"
               "  --write-wav FILE  Write the input audio (e.g. a --signal) to a 16-bit WAV and stop\n"
               "  --trace           Print the audio analysis (mood, tempo, speech, sections) every\n"
               "                    --every seconds instead of rendering (no OUT.png)\n"
               "  --size WxH        Strip size in pixels (default 900x36)\n"
               "  --frames N        Rows in the contact sheet (default 8)\n"
               "  --every SECONDS   Time between rows (default 0.25)\n"
               "  --fps N           Simulated frame rate (default 60)\n"
               "  --clock-start S   Start the effect clock (iTime) at S seconds: how it looks after running for hours\n"
               "  --title TEXT      Title text (enables show_title)\n"
               "  --background      Turn Draw background on (effects with an optional backdrop; default off)\n"
               "  --no-background   Turn Draw background off\n"
               "  --title2 TEXT     Switch to this title (animated) at --switch-at seconds\n"
               "  --switch-at S     When to switch (default 1, counted after the warm-up)\n"
               "  --transition T    smoke | fade | none (default smoke)\n"
               "  --recreate        Render as a recreated title bar (WM-style title)\n"
               "  --classic         Original Title Toy (2002) effects\n"
               "  --shader NAME     GLSL shader effect (name or .glsl path)\n"
               "  --param NAME=V    Shader parameter value (repeatable)\n"
               "  --list            List effect ids\n";
}
void list(const char* what, std::span<const EffectInfo> catalog) {
  std::cout << what << ":";
  for (const auto& e : catalog) std::cout << " " << e.id;
  std::cout << "\n";
}
}  // namespace

/// --write-wav: the input as a mono 16-bit WAV.
int write_wav_file(const std::string& path, const WavData& audio) {
  std::ofstream out(path, std::ios::binary);
  auto u32 = [&](std::uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
  auto u16 = [&](std::uint16_t v) { out.write(reinterpret_cast<const char*>(&v), 2); };
  const auto bytes = static_cast<std::uint32_t>(audio.mono.size() * 2);
  out.write("RIFF", 4);
  u32(36 + bytes);
  out.write("WAVEfmt ", 8);
  u32(16);
  u16(1);
  u16(1);
  u32(static_cast<std::uint32_t>(audio.sample_rate));
  u32(static_cast<std::uint32_t>(audio.sample_rate * 2));
  u16(2);
  u16(16);
  out.write("data", 4);
  u32(bytes);
  for (float v : audio.mono) u16(static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f))));
  if (!out) {
    std::cerr << path << ": cannot write\n";
    return 1;
  }
  return 0;
}

/// --trace: every analysed value over the input, as a table.
int print_trace(Analyzer& analyzer, const WavData& audio, float every) {
  analyzer.set_needs(kNeedsAll);
  std::printf("%6s %5s %5s | %9s %9s %9s %9s %9s | %5s %4s %5s | %6s | %5s %3s %3s\n", "time", "level", "excit",
              "energy", "bright", "rough", "punch", "pulse", "bpm", "conf", "phase", "speech", "build", "sec", "drp");
  const size_t step = static_cast<size_t>(every * audio.sample_rate);
  std::uint64_t shocks = 0;
  for (size_t at = 0; at + step <= audio.mono.size(); at += step) {
    analyzer.push(std::span<const float>(audio.mono).subspan(at, step));
    const AudioFrame a = analyzer.latest();
    const MoodFrame& m = a.mood;
    std::printf("%6.2f %5.2f %4.2f%c | %4.2f/%4.2f %4.2f/%4.2f %4.2f/%4.2f %4.2f/%4.2f %4.2f/%4.2f | %5.1f %4.2f %5.2f | %6.2f | "
                "%5.2f %3llu %3llu\n",
                static_cast<double>(at + step) / audio.sample_rate, a.level, a.excite, a.shock_count != shocks ? '*' : ' ',
                m.energy, m.energy_slow, m.brightness, m.brightness_slow, m.roughness, m.roughness_slow, m.punch,
                m.punch_slow, m.pulse, m.pulse_slow, m.tempo, m.tempo_confidence, m.beat_phase, m.speech, m.build,
                static_cast<unsigned long long>(m.section_count), static_cast<unsigned long long>(m.drop_count));
    shocks = a.shock_count;
  }
  return 0;
}

int main(int argc, char** argv) {
  EffectSettings settings;
  settings.shader.clear();  // --draw / --classic mean the C++ effects; --shader picks a shader
  std::vector<std::pair<std::string, std::string>> pending_params;  // --param before/after --shader
  std::string wav_path, out_path, title, title2, signal, write_wav;
  bool trace = false;
  float switch_at = 1.0f;
  bool recreate = false;
  int width = 900, height = 36, frames = 8, fps = 60;
  double clock_start = 0.0;  // iTime at the first frame
  float every = 0.25f;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) {
        std::cerr << "missing value for " << a << "\n";
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--colors") settings.colors = next();
    else if (a == "--fade") settings.fade = next();
    else if (a == "--draw") settings.draw = next();
    else if (a == "--wav") wav_path = next();
    else if (a == "--signal") signal = next();
    else if (a == "--trace") trace = true;
    else if (a == "--write-wav") write_wav = next();
    else if (a == "--list-signals") {
      for (const auto& t : test_signals())
        std::cout << "  " << t.id << std::string(12 - std::min<size_t>(11, t.id.size()), ' ') << t.seconds << " s  "
                  << t.description << "\n";
      return 0;
    }
    else if (a == "--classic") settings.classic = true;
    else if (a == "--shader") settings.shader = next();
    else if (a == "--param") {
      const std::string kv = next();
      const size_t eq = kv.find('=');
      if (eq == std::string::npos) {
        std::cerr << "--param expects NAME=VALUE\n";
        return 2;
      }
      pending_params.emplace_back(kv.substr(0, eq), kv.substr(eq + 1));
    }
    else if (a == "--frames") frames = std::max(1, std::atoi(next().c_str()));
    else if (a == "--every") every = std::max(0.0f, static_cast<float>(std::atof(next().c_str())));
    else if (a == "--fps") fps = std::max(1, std::atoi(next().c_str()));
    else if (a == "--clock-start") clock_start = std::max(0.0, std::atof(next().c_str()));
    else if (a == "--title2") title2 = next();
    else if (a == "--switch-at") switch_at = static_cast<float>(std::atof(next().c_str()));
    else if (a == "--transition") settings.title_transition = title_transition_from_string(next());
    else if (a == "--recreate") recreate = true;
    else if (a == "--background") settings.draw_background = true;
    else if (a == "--no-background") settings.draw_background = false;
    else if (a == "--title") {
      title = next();
      settings.show_title = true;
    } else if (a == "--size") {
      const std::string v = next();
      if (std::sscanf(v.c_str(), "%dx%d", &width, &height) != 2 || width <= 0 || height <= 0) {
        std::cerr << "bad --size\n";
        return 2;
      }
    } else if (a == "--list") {
      list("colors", color_scheme_catalog());
      list("fade", fade_mode_catalog());
      list("draw", draw_mode_catalog());
      list("classic colors", classic_color_catalog());
      list("classic fade", classic_fade_catalog());
      list("classic draw", classic_draw_catalog());
      std::cout << "shaders:\n";
      for (const auto& info : list_shader_infos()) {
        std::cout << "  " << info.id << " (" << info.title << ")";
        for (const auto& p : info.params) std::cout << " " << p.name << "=" << p.value_string();
        std::cout << "\n";
      }
      return 0;
    } else if (a == "--help" || a == "-h") {
      usage();
      return 0;
    } else if (!a.empty() && a[0] != '-') out_path = a;
    else {
      usage();
      return 2;
    }
  }
  if (out_path.empty() && !trace && write_wav.empty()) {
    usage();
    return 2;
  }

  for (const auto& [name, value] : pending_params)
    settings.shader_params[find_shader(settings.shader).stem().string() + "." + name] = value;

  WavData audio;
  if (!signal.empty()) {
    audio.sample_rate = 48000;
    audio.mono = make_test_signal(signal, audio.sample_rate);
    if (audio.mono.empty()) {
      std::cerr << "unknown signal " << signal << " (--list-signals)\n";
      return 2;
    }
  } else if (!wav_path.empty()) {
    std::string error;
    if (!read_wav(wav_path, audio, &error)) {
      std::cerr << wav_path << ": " << error << "\n";
      return 1;
    }
  } else {
    audio.sample_rate = 48000;
    audio.mono = synth_test_signal(audio.sample_rate, 1.0f + frames * every);
  }

  if (!write_wav.empty()) return write_wav_file(write_wav, audio);
  Analyzer analyzer(audio.sample_rate);
  analyzer.set_classic(settings.classic);
  if (trace) return print_trace(analyzer, audio, every > 0.0f ? every : 0.25f);
  // Only what the effect asks for (`@needs`), as in the app.
  if (!settings.shader.empty()) {
    const auto path = find_shader(settings.shader);
    analyzer.set_needs(parse_analysis_needs(expand_shader_includes(load_shader_source(path), path.parent_path())));
  }
  EffectEngine engine;
  engine.configure(settings);
  auto text = make_text_renderer("Sans");
  engine.set_text_renderer(text.get());
  std::unique_ptr<ShaderRenderer> shader;
  if (!settings.shader.empty()) {
    std::string error;
    shader = make_shader_renderer(&error);
    if (!shader) {
      std::cerr << "shader effects unavailable: " << error << "\n";
      return 1;
    }
    std::cerr << "GL: " << shader->description() << "\n";
    engine.set_shader_renderer(shader.get());
  }

  // Composite each captured frame over a dark grey "title bar" for viewing.
  const int gap = 4;
  std::vector<std::uint8_t> rgb(static_cast<size_t>(width) * (height + gap) * frames * 3, 255);
  const size_t samples_per_frame = static_cast<size_t>(audio.sample_rate / fps);
  size_t cursor = 0;
  const int frames_per_row = std::max(1, static_cast<int>(every * fps));
  const int warmup = fps;  // let fades and analysers settle
  int row = 0;
  for (int f = 0; row < frames; ++f) {
    const size_t n = std::min(samples_per_frame, audio.mono.size() - std::min(cursor, audio.mono.size()));
    analyzer.push(std::span<const float>(audio.mono).subspan(std::min(cursor, audio.mono.size()), n));
    cursor += samples_per_frame;
    const AudioFrame a = analyzer.latest();
    FrameContext ctx;
    ctx.time = clock_start + static_cast<double>(f) / fps;
    ctx.dt = 1.0f / fps;
    ctx.width = width;
    ctx.height = height;
    ctx.audio = &a;
    const bool switched = !title2.empty() && f >= warmup + static_cast<int>(switch_at * fps);
    ctx.title = switched ? title2 : title;
    ctx.animate_title = true;
    const TitleStyle style = default_title_style(height);
    if (recreate) {
      ctx.title_style = &style;
      ctx.title_area = {0, 0, width, height};
    }
    const Surface& s = engine.render(ctx);
    if (f < warmup || (f - warmup) % frames_per_row) continue;
    for (int y = 0; y < height; ++y)
      for (int x = 0; x < width; ++x) {
        const Rgba& p = s.at(x, y);
        const float bg = 0.24f * (1.0f - p.a);
        std::uint8_t* o = &rgb[((static_cast<size_t>(row) * (height + gap) + y) * width + x) * 3];
        o[0] = static_cast<std::uint8_t>(clamp01(p.r + bg) * 255);
        o[1] = static_cast<std::uint8_t>(clamp01(p.g + bg) * 255);
        o[2] = static_cast<std::uint8_t>(clamp01(p.b + bg) * 255);
      }
    ++row;
  }
  if (!settings.shader.empty() && engine.shader_status().rfind("running", 0) != 0) {
    std::cerr << engine.shader_status() << "\n";
    return 1;
  }
  std::string error;
  if (!write_png_rgb(out_path, width, (height + gap) * frames, rgb, &error)) {
    std::cerr << out_path << ": " << error << "\n";
    return 1;
  }
  return 0;
}
