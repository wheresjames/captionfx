// Offscreen GLSL ES 3.0 effect renderer: on EGL (Linux; Windows through ANGLE), or on
// macOS's CGL (OpenGL 4.1 core, which runs the same shaders once their #version line says
// so; deprecated by Apple but shipped, on Metal on Apple silicon).
//
// The strip is tiny (tens of thousands of pixels), so a read-back into the CPU
// Surface costs well under a millisecond and keeps every overlay backend
// unchanged. Two framebuffers ping-pong so iChannel1 is always the last frame.

#include <captionfx/shader.hpp>

#ifdef __APPLE__
#define GL_SILENCE_DEPRECATION
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#else
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <cstring>
#include <sstream>
#include <string_view>
#include <vector>

namespace captionfx {
namespace {

constexpr const char* kVertex = R"(#version 300 es
void main() {
  // One triangle that covers the viewport.
  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Copies the (possibly half-float) feedback frame into an RGBA8 target so the
// read-back moves a quarter of the bytes and needs no float conversion.
constexpr const char* kCopy = R"(#version 300 es
precision highp float;
uniform sampler2D src;
out vec4 color;
void main() { color = texelFetch(src, ivec2(gl_FragCoord.xy), 0); }
)";

constexpr const char* kPrelude = R"(#version 300 es
precision highp float;
precision highp int;
uniform vec3 iResolution;
uniform float iTime;
uniform float iTimeDelta;
uniform int iFrame;
uniform sampler2D iChannel0;
uniform sampler2D iChannel1;
uniform float cfxLevel;
uniform float cfxPeak;
uniform float cfxBeat;
uniform int cfxBeats;
uniform float cfxExcite;
uniform float cfxShock;
uniform int cfxShocks;
uniform vec2 cfxEnergy;
uniform vec2 cfxBrightness;
uniform vec2 cfxRoughness;
uniform vec2 cfxPunch;
uniform vec2 cfxPulse;
uniform float cfxTempo;
uniform float cfxTempoConfidence;
uniform float cfxBeatPhase;
uniform float cfxSpeech;
uniform float cfxBuild;
uniform float cfxDrop;
uniform int cfxDrops;
uniform int cfxSection;
uniform vec3 cfxAccent;
uniform vec4 cfxTitleArea;
uniform float cfxScale;
uniform bool cfxBackground;
uniform sampler2D cfxTitleMask;
uniform sampler2D cfx_PrevStateTex;
layout(location = 0) out vec4 cfx_FragColor;
layout(location = 1) out vec4 cfx_StateOut;
vec4 cfxState;  // per-pixel memory written this frame (defaults to the previous value)
vec4 cfxPrevState(vec2 fragCoord) { return texelFetch(cfx_PrevStateTex, ivec2(fragCoord), 0); }
// Random numbers 0..1 from any input (PCG on the float's bits). Unlike the usual
// fract(sin(x) * 43758.5) hash this stays random for large inputs: time-driven inputs grow
// for as long as CaptionFX runs, and a float32 sin() hash of them turns into stripes.
uint cfx_pcg(uint v) {
  uint s = v * 747796405u + 2891336453u;
  uint w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
  return (w >> 22u) ^ w;
}
float cfx_unit(uint h) { return float(h >> 8u) / 16777215.0; }
float cfxHash(float x) { return cfx_unit(cfx_pcg(floatBitsToUint(x))); }
float cfxHash(vec2 p) { uvec2 q = floatBitsToUint(p); return cfx_unit(cfx_pcg(q.x ^ cfx_pcg(q.y))); }
float cfxHash(vec3 p) {
  uvec3 q = floatBitsToUint(p);
  return cfx_unit(cfx_pcg(q.x ^ cfx_pcg(q.y ^ cfx_pcg(q.z))));
}
vec2 cfxHash2(vec2 p) { return vec2(cfxHash(p), cfxHash(p + vec2(17.31, 5.17))); }
// Title Toy's "My Favorite" colours for an excitement (usually cfxExcite): dark and cool
// when calm, hot red as the music swells past its recent level, white on a shock.
vec3 cfxMood(float excite) {
  float a = clamp(excite, 0.0, 1.0);
  vec3 c = vec3(a, 1.0 - a, 1.0 - a);
  c = clamp(c + max(c, vec3(1.0 / 255.0)) * (a - 0.5), 0.0, 1.0);  // Title Toy's brighten
  return mix(c, vec3(1.0), clamp(cfxShock, 0.0, 1.0));
}
// How intense the music is overall, 0..1 (needs `@needs mood speech`): its energy against its
// own level, how driving and how rough it is, a touch of the moment, and less while someone
// talks. A steady ballad reads about 0.2, steady rock about 0.9.
float cfxIntensity() {
  float raw = 0.5 * cfxEnergy.y + 0.3 * cfxPulse.y + 0.2 * cfxRoughness.y + 0.25 * (cfxEnergy.x - cfxEnergy.y);
  return smoothstep(0.25, 0.75, raw * (1.0 - 0.5 * cfxSpeech));
}
// Light (additive, any brightness) on a background: opaque while Draw background is on,
// otherwise only the light, as straight alpha over the title bar.
vec4 cfxLight(vec3 light, vec3 background) {
  if (cfxBackground) return vec4(background + light, 1.0);
  light = clamp(light, 0.0, 1.0);
  float a = max(light.r, max(light.g, light.b));
  return vec4(a > 0.0 ? light / a : vec3(0.0), a);
}
// A scene: `color` is the finished pixel, painted over the backdrop colour `back`, whose
// foreground (painted with mix(), coverage 0..1) covers `coverage` of it; `light` is added
// glow. Opaque while Draw background is on; otherwise the foreground and glow alone, as
// straight alpha (exact for a foreground painted over `back` with mix()).
vec4 cfxScene(vec3 color, vec3 back, float coverage, vec3 light) {
  if (cfxBackground) return vec4(color + light, 1.0);
  float c = clamp(coverage, 0.0, 1.0);
  vec3 surface = c > 1e-3 ? clamp((color - back * (1.0 - c)) / c, 0.0, 1.0) : vec3(0.0);
  vec3 lit = clamp(surface * c + max(light, 0.0), 0.0, 1.0);  // premultiplied
  float a = max(c, max(lit.r, max(lit.g, lit.b)));
  return vec4(a > 0.0 ? clamp(lit / a, 0.0, 1.0) : vec3(0.0), a);
}
// The light in a pixel cfxLight wrote (for trails read back from iChannel1); exact for a
// black background.
vec3 cfxLightOf(vec4 written) { return cfxBackground ? written.rgb : written.rgb * written.a; }
)";

constexpr const char* kEpilogue = R"(
void main() {
  cfxState = cfxPrevState(gl_FragCoord.xy);
  vec4 color = vec4(0.0, 0.0, 0.0, 1.0);
  mainImage(color, gl_FragCoord.xy);
  cfx_FragColor = clamp(color, 0.0, 1.0);
  cfx_StateOut = cfxState;
}
)";

bool has_extension(const char* list, const char* name) {
  if (!list) return false;
  const size_t n = std::strlen(name);
  for (const char* p = list; (p = std::strstr(p, name)); p += n)
    if ((p == list || p[-1] == ' ') && (p[n] == ' ' || p[n] == '\0')) return true;
  return false;
}

/// The shaders are GLSL ES 3.00; desktop OpenGL 4.1 (macOS) takes them as GLSL 4.10.
std::string for_this_gl(const char* source) {
  std::string s(source);
#ifdef __APPLE__
  constexpr std::string_view es = "#version 300 es";
  // Desktop GLSL also has built-in noise1..noise4 (deprecated, returning vectors) that GLSL
  // ES doesn't: an effect's own noise2() would clash with them, so effects get theirs renamed.
  if (s.compare(0, es.size(), es) == 0)
    s.replace(0, es.size(),
              "#version 410 core\n#define noise1 cfx_noise1\n#define noise2 cfx_noise2\n"
              "#define noise3 cfx_noise3\n#define noise4 cfx_noise4");
#endif
  return s;
}

#ifdef __APPLE__

/// A CGL context with no drawable: everything renders into framebuffers.
class GlContext {
 public:
  GlContext() = default;
  GlContext(const GlContext&) = delete;
  GlContext& operator=(const GlContext&) = delete;
  ~GlContext() {
    if (!context_) return;
    if (CGLGetCurrentContext() == context_) CGLSetCurrentContext(nullptr);
    CGLDestroyContext(context_);
  }

  bool open(std::string* error, std::string* name) {
    // Accelerated if there is a GPU; Apple's software renderer otherwise (a VM without one).
    for (const bool accelerated : {true, false}) {
      std::vector<CGLPixelFormatAttribute> attrs = {
          kCGLPFAOpenGLProfile, static_cast<CGLPixelFormatAttribute>(kCGLOGLPVersion_3_2_Core),
          kCGLPFAAllowOfflineRenderers};
      if (accelerated) {
        attrs.push_back(kCGLPFAAccelerated);
      } else {
        attrs.push_back(kCGLPFARendererID);
        attrs.push_back(static_cast<CGLPixelFormatAttribute>(kCGLRendererGenericFloatID));
      }
      attrs.push_back(static_cast<CGLPixelFormatAttribute>(0));
      CGLPixelFormatObj format = nullptr;
      GLint count = 0;
      if (CGLChoosePixelFormat(attrs.data(), &format, &count) != kCGLNoError || !format) continue;
      const CGLError e = CGLCreateContext(format, nullptr, &context_);
      CGLDestroyPixelFormat(format);
      if (e == kCGLNoError && context_) {
        *name = accelerated ? "CGL" : "CGL, software";
        return true;
      }
      context_ = nullptr;
    }
    if (error) *error = "no OpenGL 4.1 context (CGL)";
    return false;
  }
  [[nodiscard]] bool ok() const { return context_ != nullptr; }
  bool make_current() { return context_ && CGLSetCurrentContext(context_) == kCGLNoError; }
  /// Desktop GL core profile: no GL_EXTENSIONS string, float targets always renderable.
  static constexpr bool kCore = true;

 private:
  CGLContextObj context_ = nullptr;
};

#else

/// PCI vendor id ("0x8086", "0x10de", ...) of a DRM device node, or "".
std::string pci_vendor(const char* drm_file) {
  const std::string node = std::string(drm_file).substr(std::string(drm_file).find_last_of('/') + 1);
  std::FILE* f = std::fopen(("/sys/class/drm/" + node + "/device/vendor").c_str(), "r");
  if (!f) return {};
  char buf[16] = {};
  const size_t n = std::fread(buf, 1, sizeof buf - 1, f);
  std::fclose(f);
  std::string v(buf, n);
  while (!v.empty() && (v.back() == '\n' || v.back() == ' ')) v.pop_back();
  return v;
}

struct SharedDisplay {
  EGLDisplay display = EGL_NO_DISPLAY;
  std::string name;
};

/**
 * Picks the display to render on. Preference: Mesa on real hardware (usually the
 * integrated GPU), Mesa software, then any other device, so a laptop's discrete
 * GPU is not woken for a title bar. CAPTIONFX_GL=any keeps the first device found.
 * Probing initializes and terminates candidate displays, so it runs exactly once,
 * before any renderer has a context (see shared_display()).
 */
SharedDisplay choose_display() {
  auto get_platform_display = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
      eglGetProcAddress("eglGetPlatformDisplayEXT"));
  auto query_devices = reinterpret_cast<PFNEGLQUERYDEVICESEXTPROC>(eglGetProcAddress("eglQueryDevicesEXT"));
  auto device_string = reinterpret_cast<PFNEGLQUERYDEVICESTRINGEXTPROC>(
      eglGetProcAddress("eglQueryDeviceStringEXT"));
  const char* client = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
  const char* pref = std::getenv("CAPTIONFX_GL");
  const bool any = pref && std::string(pref) == "any";

  EGLDisplay best = EGL_NO_DISPLAY;
  int best_score = -1;
  std::string best_name;
  auto consider = [&](EGLDisplay d, int score, const std::string& name) {
    if (d == EGL_NO_DISPLAY) return;
    EGLint major = 0, minor = 0;
    if (!eglInitialize(d, &major, &minor)) return;
    if (score > best_score) {
      if (best != EGL_NO_DISPLAY) eglTerminate(best);
      best = d;
      best_score = score;
      best_name = name;
    } else {
      eglTerminate(d);
    }
  };

  if (get_platform_display && query_devices && has_extension(client, "EGL_EXT_platform_device")) {
    EGLDeviceEXT devices[16];
    EGLint n = 0;
    if (query_devices(16, devices, &n)) {
      for (EGLint i = 0; i < n && !(any && best_score >= 0); ++i) {
        const char* ext = device_string ? device_string(devices[i], EGL_EXTENSIONS) : nullptr;
        const bool software = has_extension(ext, "EGL_MESA_device_software");
        const bool drm = has_extension(ext, "EGL_EXT_device_drm");
        // Mesa also lists GPUs it cannot drive (e.g. NVIDIA on the proprietary
        // driver); initializing those only prints warnings, so skip them up front.
        if (drm && !has_extension(ext, "EGL_NV_device_cuda") && device_string) {
          const char* file = device_string(devices[i], EGL_DRM_DEVICE_FILE_EXT);
          if (file && pci_vendor(file) == "0x10de") continue;
        }
        EGLDisplay d = get_platform_display(EGL_PLATFORM_DEVICE_EXT, devices[i], nullptr);
        EGLint major = 0, minor = 0;
        if (d == EGL_NO_DISPLAY || !eglInitialize(d, &major, &minor)) continue;
        const char* vendor_c = eglQueryString(d, EGL_VENDOR);
        const std::string vendor = vendor_c ? vendor_c : "";
        eglTerminate(d);
        const bool mesa = vendor.find("Mesa") != std::string::npos;
        const int score = mesa && drm && !software ? 30 : mesa && software ? 20 : 10;
        consider(get_platform_display(EGL_PLATFORM_DEVICE_EXT, devices[i], nullptr), any ? 100 - i : score,
                 "device " + std::to_string(i) + (software ? " (software)" : ""));
      }
    }
  }
  if (best_score < 0 && get_platform_display && has_extension(client, "EGL_MESA_platform_surfaceless"))
    consider(get_platform_display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr), 5, "surfaceless");
  if (best_score < 0) consider(eglGetDisplay(EGL_DEFAULT_DISPLAY), 1, "default");
  return {best, best_name};
}


/// The display every renderer in this process shares, chosen on first use.
const SharedDisplay& shared_display() {
  static const SharedDisplay display = choose_display();  // thread-safe one-time init
  return display;
}

/// An OpenGL ES 3 context on the shared EGL display, surfaceless where it can be.
class GlContext {
 public:
  GlContext() = default;
  GlContext(const GlContext&) = delete;
  GlContext& operator=(const GlContext&) = delete;
  ~GlContext() {
    if (display_ == EGL_NO_DISPLAY) return;
    eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (context_ != EGL_NO_CONTEXT) eglDestroyContext(display_, context_);
    if (surface_ != EGL_NO_SURFACE) eglDestroySurface(display_, surface_);
    // No eglTerminate: EGL hands out one display per device to the whole process,
    // so terminating it would destroy every other renderer's context as well.
  }

  bool open(std::string* error, std::string* name) {
    const SharedDisplay& shared = shared_display();
    display_ = shared.display;
    *name = shared.name;
    if (display_ == EGL_NO_DISPLAY) return fail(error, "no usable EGL display");
    if (!eglBindAPI(EGL_OPENGL_ES_API)) return fail(error, "EGL cannot bind OpenGL ES");
    // Surfaceless contexts need no surface type; otherwise a 1x1 pbuffer anchors the context.
    const bool surfaceless = has_extension(eglQueryString(display_, EGL_EXTENSIONS), "EGL_KHR_surfaceless_context");
    const EGLint with_pbuffer[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE};
    // EGL_SURFACE_TYPE defaults to EGL_WINDOW_BIT, which surfaceless displays never offer.
    const EGLint any_surface[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, 0, EGL_NONE};
    EGLConfig config = nullptr;
    EGLint count = 0;
    if (!eglChooseConfig(display_, surfaceless ? any_surface : with_pbuffer, &config, 1, &count) || count == 0)
      return fail(error, "no OpenGL ES 3 EGL config");
    const EGLint ctx_attrs[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 0, EGL_NONE};
    context_ = eglCreateContext(display_, config, EGL_NO_CONTEXT, ctx_attrs);
    if (context_ == EGL_NO_CONTEXT) return fail(error, "cannot create an OpenGL ES 3 context");
    if (!surfaceless) {
      const EGLint pb[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
      surface_ = eglCreatePbufferSurface(display_, config, pb);
      if (surface_ == EGL_NO_SURFACE) return fail(error, "cannot create a pbuffer surface");
    }
    return true;
  }
  [[nodiscard]] bool ok() const { return display_ != EGL_NO_DISPLAY && context_ != EGL_NO_CONTEXT; }
  bool make_current() {
    return display_ != EGL_NO_DISPLAY && eglMakeCurrent(display_, surface_, surface_, context_);
  }
  static constexpr bool kCore = false;

 private:
  static bool fail(std::string* error, const std::string& what) {
    if (error) *error = what;
    return false;
  }
  EGLDisplay display_ = EGL_NO_DISPLAY;
  EGLContext context_ = EGL_NO_CONTEXT;
  EGLSurface surface_ = EGL_NO_SURFACE;
};

#endif

class GlShaderRenderer final : public ShaderRenderer {
 public:
  ~GlShaderRenderer() override {
    if (!gl_.ok()) return;
    make_current();
    destroy_targets();
    if (program_) glDeleteProgram(program_);
    if (copy_program_) glDeleteProgram(copy_program_);
    if (audio_tex_) glDeleteTextures(1, &audio_tex_);
    if (title_tex_) glDeleteTextures(1, &title_tex_);
    if (vao_) glDeleteVertexArrays(1, &vao_);
    // gl_ releases the context itself.
  }

  bool open(std::string* error) {
    if (!gl_.open(error, &platform_)) return false;
    if (!make_current()) return fail(error, "cannot make the GL context current");

    // Half-float feedback avoids banding in slow fades; RGBA8 is the portable fallback.
    // Desktop GL (core) can always render to it, and has no GL_EXTENSIONS string to ask.
    if constexpr (GlContext::kCore) {
      half_float_ = true;
    } else {
      const char* ext = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
      half_float_ = has_extension(ext, "GL_EXT_color_buffer_half_float") ||
                    has_extension(ext, "GL_EXT_color_buffer_float");
    }
    std::ostringstream d;
    d << glGetString(GL_RENDERER) << " (" << platform_ << (half_float_ ? ", RGBA16F" : ", RGBA8") << ")";
    description_ = d.str();

    std::string copy_error;
    copy_program_ = link(kCopy, &copy_error);
    if (!copy_program_) return fail(error, "internal copy shader: " + copy_error);
    glGenTextures(1, &title_tex_);
    glBindTexture(GL_TEXTURE_2D, title_tex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenVertexArrays(1, &vao_);
    glGenTextures(1, &audio_tex_);
    glBindTexture(GL_TEXTURE_2D, audio_tex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 512, 2, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    while (glGetError() != GL_NO_ERROR) {
    }  // start clean: render() reports the errors of its own frame
    return true;
  }

  bool load(const std::string& source, std::string* error) override {
    if (!make_current()) return fail(error, "GL context lost");
    params_ = parse_shader_params(source);
    std::string fragment = kPrelude;
    for (const auto& p : params_) {
      const char* type = p.type == ShaderParamType::Color    ? "vec3"
                         : p.type == ShaderParamType::Toggle ? "bool"
                         : p.type == ShaderParamType::Choice ? "int"
                                                             : "float";
      fragment += std::string("uniform ") + type + " " + p.name + ";\n";
    }
    fragment += "#line 1\n" + source + kEpilogue;  // errors report the effect file's lines

    const GLuint program = link(fragment.c_str(), error);
    if (!program) return false;
    if (program_) glDeleteProgram(program_);
    program_ = program;
    cache_locations();
    clear_targets_ = true;  // a new effect starts from black
    return true;
  }

  bool render(const ShaderInputs& in, Surface& out, std::string* error) override {
    if (!program_) return fail(error, "no shader loaded");
    if (in.width <= 0 || in.height <= 0) return fail(error, "empty strip");
    if (!make_current()) return fail(error, "GL context lost");
    if (in.width != w_ || in.height != h_) {
      destroy_targets();
      w_ = in.width;
      h_ = in.height;
      if (!create_targets()) {
        destroy_targets();  // no half-made targets: the next frame tries again from scratch
        return fail(error, "cannot create framebuffers");
      }
      clear_targets_ = true;
    }
    if (clear_targets_) {
      for (GLuint fbo : fbo_) {  // clears the image and the per-pixel memory
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
      }
      clear_targets_ = false;
    }

    // Audio texture: row 0 spectrum, row 1 waveform remapped to 0..1 (as Shadertoy does).
    std::uint8_t audio[2][512];
    for (int i = 0; i < 512; ++i) {
      audio[0][i] = static_cast<std::uint8_t>(std::clamp(in.spectrum[i], 0.0f, 1.0f) * 255.0f + 0.5f);
      audio[1][i] = static_cast<std::uint8_t>(std::clamp(in.waveform[i] * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
    }
    glBindTexture(GL_TEXTURE_2D, audio_tex_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 512, 2, GL_RED, GL_UNSIGNED_BYTE, audio);

    const int prev = current_;
    const int next = 1 - current_;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_[next]);
    glViewport(0, 0, w_, h_);
    glUseProgram(program_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, audio_tex_);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, tex_[prev]);
    upload_title(in);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, title_tex_);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, state_[prev]);
    set_uniforms(in);
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    current_ = next;

    // Copy to the RGBA8 target, read back, flip to top-down, premultiply alpha.
    glBindFramebuffer(GL_FRAMEBUFFER, out_fbo_);
    glUseProgram(copy_program_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_[current_]);
    glUniform1i(copy_src_, 0);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    pixels_.resize(static_cast<size_t>(w_) * h_ * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w_, h_, GL_RGBA, GL_UNSIGNED_BYTE, pixels_.data());
    if (const GLenum e = glGetError(); e != GL_NO_ERROR) {
      std::ostringstream m;
      m << "GL error 0x" << std::hex << e << " during render";
      return fail(error, m.str());
    }
    out.resize(w_, h_);
    constexpr float k = 1.0f / 255.0f;
    for (int y = 0; y < h_; ++y) {
      const std::uint8_t* src = &pixels_[static_cast<size_t>(h_ - 1 - y) * w_ * 4];
      Rgba* dst = &out.at(0, y);
      for (int x = 0; x < w_; ++x, src += 4) {
        const float a = src[3] * k;
        dst[x] = {src[0] * k * a, src[1] * k * a, src[2] * k * a, a};
      }
    }
    return true;
  }

  [[nodiscard]] std::string description() const override { return description_; }
  [[nodiscard]] const std::vector<ShaderParam>& params() const override { return params_; }

 private:
  bool make_current() { return gl_.make_current(); }

  /// Compiles the shared vertex shader with a fragment shader and links them.
  GLuint link(const char* fragment, std::string* error) {
    const GLuint vs = compile(GL_VERTEX_SHADER, kVertex, error);
    if (!vs) return 0;
    const GLuint fs = compile(GL_FRAGMENT_SHADER, fragment, error);
    if (!fs) {
      glDeleteShader(vs);
      return 0;
    }
    const GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
      if (error) *error = "link failed: " + info_log(program, true);
      glDeleteProgram(program);
      return 0;
    }
    return program;
  }

  void cache_locations() {
    auto loc = [this](const char* name) { return glGetUniformLocation(program_, name); };
    u_ = {loc("iResolution"), loc("iTime"),     loc("iTimeDelta"), loc("iFrame"),     loc("iChannel0"),
          loc("iChannel1"),   loc("cfxLevel"),  loc("cfxPeak"),    loc("cfxBeat"),    loc("cfxBeats"),
          loc("cfxExcite"),   loc("cfxShock"),  loc("cfxShocks"),
          loc("cfxEnergy"),   loc("cfxBrightness"), loc("cfxRoughness"), loc("cfxPunch"), loc("cfxPulse"),
          loc("cfxTempo"),    loc("cfxTempoConfidence"), loc("cfxBeatPhase"), loc("cfxSpeech"), loc("cfxBuild"),
          loc("cfxDrop"),     loc("cfxDrops"), loc("cfxSection"),
          loc("cfxAccent"),   loc("cfxTitleArea"), loc("cfxScale"), loc("cfxBackground"), loc("cfxTitleMask"),
          loc("cfx_PrevStateTex")};
    param_locations_.clear();
    for (const auto& p : params_) param_locations_.push_back(loc(p.name.c_str()));
    copy_src_ = glGetUniformLocation(copy_program_, "src");
  }

  GLuint compile(GLenum type, const char* source, std::string* error) {
    const std::string text = for_this_gl(source);
    const char* src = text.c_str();
    const GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
      if (error) *error = info_log(s, false);
      glDeleteShader(s);
      return 0;
    }
    return s;
  }

  static std::string info_log(GLuint object, bool program) {
    GLint len = 0;
    if (program) glGetProgramiv(object, GL_INFO_LOG_LENGTH, &len);
    else glGetShaderiv(object, GL_INFO_LOG_LENGTH, &len);
    std::string log(static_cast<size_t>(std::max(len, 1)), '\0');
    if (program) glGetProgramInfoLog(object, len, nullptr, log.data());
    else glGetShaderInfoLog(object, len, nullptr, log.data());
    while (!log.empty() && (log.back() == '\0' || log.back() == '\n')) log.pop_back();
    return log;
  }

  bool create_targets() {
    glGenFramebuffers(2, fbo_);
    glGenTextures(2, tex_);
    glGenTextures(2, state_);
    for (int i = 0; i < 2; ++i) {
      glBindTexture(GL_TEXTURE_2D, tex_[i]);
      if (half_float_) glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, w_, h_, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
      else glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w_, h_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      // Per-pixel memory: unfiltered, read with texelFetch.
      glBindTexture(GL_TEXTURE_2D, state_[i]);
      if (half_float_) glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, w_, h_, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
      else glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w_, h_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
      glBindFramebuffer(GL_FRAMEBUFFER, fbo_[i]);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex_[i], 0);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, state_[i], 0);
      const GLenum buffers[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
      glDrawBuffers(2, buffers);
      if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
    }
    glBindTexture(GL_TEXTURE_2D, title_tex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w_, h_, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
    title_generation_ = ~std::uint64_t{0};  // force an upload
    glGenRenderbuffers(1, &out_rb_);
    glBindRenderbuffer(GL_RENDERBUFFER, out_rb_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w_, h_);
    glGenFramebuffers(1, &out_fbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, out_fbo_);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, out_rb_);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  }

  void destroy_targets() {
    if (fbo_[0]) glDeleteFramebuffers(2, fbo_);
    if (tex_[0]) glDeleteTextures(2, tex_);
    if (state_[0]) glDeleteTextures(2, state_);
    state_[0] = state_[1] = 0;
    if (out_fbo_) glDeleteFramebuffers(1, &out_fbo_);
    if (out_rb_) glDeleteRenderbuffers(1, &out_rb_);
    fbo_[0] = fbo_[1] = tex_[0] = tex_[1] = out_fbo_ = out_rb_ = 0;
    w_ = h_ = 0;
  }

  /// Places the title mask into a strip-sized texture (bottom-left origin) when it changes.
  void upload_title(const ShaderInputs& in) {
    if (in.title_generation == title_generation_) return;
    title_generation_ = in.title_generation;
    title_pixels_.assign(static_cast<size_t>(w_) * h_, 0);
    if (const AlphaMask* m = in.title_mask) {
      for (int y = 0; y < m->height; ++y) {
        const int ty = in.title_y + y;  // top-down strip row
        if (ty < 0 || ty >= h_) continue;
        for (int x = 0; x < m->width; ++x) {
          const int tx = in.title_x + x;
          if (tx < 0 || tx >= w_) continue;
          title_pixels_[static_cast<size_t>(h_ - 1 - ty) * w_ + tx] = m->data[static_cast<size_t>(y) * m->width + x];
        }
      }
    }
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, title_tex_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w_, h_, GL_RED, GL_UNSIGNED_BYTE, title_pixels_.data());
  }

  void set_uniforms(const ShaderInputs& in) {
    glUniform3f(u_.resolution, static_cast<float>(w_), static_cast<float>(h_), 1.0f);
    glUniform1f(u_.time, in.time);
    glUniform1f(u_.time_delta, in.dt);
    glUniform1i(u_.frame, in.frame);
    glUniform1i(u_.channel0, 0);
    glUniform1i(u_.channel1, 1);
    glUniform1f(u_.level, in.level);
    glUniform1f(u_.peak, in.peak);
    glUniform1f(u_.beat, in.beat);
    glUniform1i(u_.beats, in.beats);
    glUniform1f(u_.excite, in.excite);
    glUniform1f(u_.shock, in.shock);
    glUniform1i(u_.shocks, in.shocks);
    const MoodFrame& m = in.mood;
    glUniform2f(u_.energy, m.energy, m.energy_slow);
    glUniform2f(u_.brightness, m.brightness, m.brightness_slow);
    glUniform2f(u_.roughness, m.roughness, m.roughness_slow);
    glUniform2f(u_.punch, m.punch, m.punch_slow);
    glUniform2f(u_.pulse, m.pulse, m.pulse_slow);
    glUniform1f(u_.tempo, m.tempo);
    glUniform1f(u_.tempo_confidence, m.tempo_confidence);
    glUniform1f(u_.beat_phase, m.beat_phase);
    glUniform1f(u_.speech, m.speech);
    glUniform1f(u_.build, m.build);
    glUniform1f(u_.drop, in.drop);
    glUniform1i(u_.drops, static_cast<int>(m.drop_count));
    glUniform1i(u_.section, static_cast<int>(m.section_count));
    glUniform3f(u_.accent, in.accent.r, in.accent.g, in.accent.b);
    // Title area arrives top-left based; fragCoord is bottom-left based.
    glUniform4f(u_.title_area, static_cast<float>(in.title_area.x),
                static_cast<float>(h_ - in.title_area.bottom()), static_cast<float>(in.title_area.w),
                static_cast<float>(in.title_area.h));
    glUniform1f(u_.scale, in.scale);
    glUniform1i(u_.background, in.background ? 1 : 0);
    glUniform1i(u_.title_mask, 2);
    glUniform1i(u_.prev_state, 3);
    for (size_t i = 0; i < params_.size(); ++i) {
      ShaderParam p = params_[i];
      if (auto it = in.params.find(p.name); it != in.params.end()) p.set_value(it->second);
      switch (p.type) {
        case ShaderParamType::Color: glUniform3f(param_locations_[i], p.color.r, p.color.g, p.color.b); break;
        case ShaderParamType::Toggle: glUniform1i(param_locations_[i], p.value > 0.5f ? 1 : 0); break;
        case ShaderParamType::Choice: glUniform1i(param_locations_[i], static_cast<int>(p.value)); break;
        case ShaderParamType::Float: glUniform1f(param_locations_[i], p.value); break;
      }
    }
  }

  bool fail(std::string* error, const std::string& what) {
    if (error) *error = what;
    return false;
  }

  GlContext gl_;
  std::string platform_;
  std::string description_;
  bool half_float_ = false;
  GLuint program_ = 0;
  GLuint vao_ = 0;
  GLuint audio_tex_ = 0;
  GLuint fbo_[2] = {};
  GLuint tex_[2] = {};
  int current_ = 0;
  int w_ = 0;
  int h_ = 0;
  bool clear_targets_ = true;
  std::vector<ShaderParam> params_;
  std::vector<GLint> param_locations_;
  struct Uniforms {
    GLint resolution, time, time_delta, frame, channel0, channel1, level, peak, beat, beats, excite, shock, shocks,
        energy, brightness, roughness, punch, pulse, tempo, tempo_confidence, beat_phase, speech, build, drop, drops,
        section, accent,
        title_area, scale, background, title_mask, prev_state;
  } u_{};
  GLuint state_[2] = {};
  GLuint title_tex_ = 0;
  std::uint64_t title_generation_ = ~std::uint64_t{0};
  std::vector<std::uint8_t> title_pixels_;
  GLuint copy_program_ = 0;
  GLint copy_src_ = -1;
  GLuint out_fbo_ = 0;
  GLuint out_rb_ = 0;
  std::vector<std::uint8_t> pixels_;
};

}  // namespace

std::unique_ptr<ShaderRenderer> make_shader_renderer(std::string* error) {
  auto r = std::make_unique<GlShaderRenderer>();
  if (!r->open(error)) return nullptr;
  return r;
}

}  // namespace captionfx
