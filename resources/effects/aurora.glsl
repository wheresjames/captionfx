// @name Aurora
// @description Curtains of light that follow the song's mood: slow and cool when calm, fast and fiery when intense.
// @param speed      0.0 3.0 1.0   "Speed"
// @param brightness 0.0 2.0 1.0   "Brightness"
// @param trails     0.0 0.98 0.75 "Trails"
// @color low  #1ae69a "Colour 1"
// @color high #8050ff "Colour 2"
// @needs tempo speech sections
#include "mood.glsl"

// Per-pixel memory (the same everywhere): r = how far the curtains have drifted, so they
// speed up and slow down without jumping.

float hash(vec2 p) { return cfxHash(p); }

float noise(vec2 p) {
  vec2 i = floor(p), f = fract(p);
  vec2 u = f * f * (3.0 - 2.0 * f);
  return mix(mix(hash(i), hash(i + vec2(1, 0)), u.x),
             mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), u.x), u.y);
}

float spectrum(float x) { return texture(iChannel0, vec2(x, 0.25)).r; }

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  float aspect = iResolution.x / iResolution.y;
  vec4 prev = cfxPrevState(fragCoord);

  float intensity = cfx_mood_intensity();
  float talk = cfxSpeech;
  float build = cfxBuild;

  // Drift: slow and stately when calm, racing when intense or building.
  float rate = speed * cfx_mood_speed() * (1.0 + 1.5 * build) * (1.0 - 0.5 * talk);
  float t = mod(prev.r + iTimeDelta * rate, 10000.0);
  cfxState = vec4(t, 0.0, 0.0, 0.0);

  // A pulse of light rolling along the curtains on each beat.
  float beat = cfxTempoConfidence > 0.4 ? exp(-cfxBeatPhase * 6.0) : cfxBeat;

  // The curtains' colours: the effect's own, turned towards the song's mood, and
  // shifting a little with each new section.
  float shift = 0.17 * float(cfxSection);
  vec3 moodCalm = cfx_mood_palette(intensity * 0.6, fract(cfxBrightness.y + shift));
  vec3 moodHot = cfx_mood_palette(min(intensity + 0.3, 1.0), fract(cfxBrightness.y + 0.4 + shift));

  vec3 color = vec3(0.0);
  for (int i = 0; i < 3; ++i) {
    float fi = float(i);
    float x = uv.x * aspect * (0.08 + 0.04 * fi) + t * (0.05 + 0.03 * fi) + fi * 7.1;
    float wave = noise(vec2(x, t * 0.2 + fi)) * 0.6 + 0.2;
    // Mirrored, so the spectrum wraps round without a seam.
    float band = spectrum(1.0 - abs(1.0 - 2.0 * fract(uv.x * 0.35 + fi * 0.21)));
    // A build lifts the curtains; rough music folds them more.
    float fold = cfxRoughness.y * 0.15 * (noise(vec2(x * 6.0, t)) - 0.5);
    // A curtain: a bright, sharp lower edge fading upwards, hanging lower and reaching
    // higher as the music grows (and as a build lifts it).
    float edge = wave * 0.7 - 0.1 + fold - 0.25 * band;
    float reach = mix(0.25, 0.9, max(intensity, build)) + 0.4 * band;
    float above = uv.y - edge;
    float curtain = smoothstep(-0.04, 0.03, above) * exp(-max(above, 0.0) / reach * 2.2);
    // Vertical rays drifting along it, finer and quicker when the music is intense.
    float rays = noise(vec2(uv.x * aspect * mix(5.0, 11.0, intensity) + fi * 3.0 + t * 0.3, t * 0.4 + fi));
    curtain *= 0.35 + 0.9 * rays * rays;
    float shimmer = 0.7 + 0.3 * noise(vec2(uv.x * aspect * 3.0 + fi, t * mix(2.0, 6.0, intensity)));
    vec3 own = mix(low, high, fi * 0.5);
    // Calm music keeps the classic aurora colours; intensity turns them towards the mood's
    // hot colours. Kept saturated, so overlapping curtains don't wash out to grey.
    vec3 hotTint = mix(moodCalm, moodHot, 0.5 + 0.5 * fi * 0.5);
    vec3 tint = mix(own, hotTint, moodStrength * smoothstep(0.2, 0.8, intensity));
    tint = tint / max(max(tint.r, max(tint.g, tint.b)), 0.05);
    float roll = beat * exp(-pow(fract(uv.x - cfxBeatPhase * 0.5 - fi * 0.3) - 0.5, 2.0) * 30.0);
    color += tint * curtain * shimmer * (0.5 + 0.8 * band + 0.6 * roll * intensity);
  }
  color *= brightness * (0.35 + 0.5 * intensity + 0.3 * build) * (1.0 - 0.4 * talk);
  // A drop flares the whole sky; a shock flickers it white.
  color += mix(moodHot, vec3(1.0), 0.3) * cfxDrop * 0.6 * (1.0 - uv.y * 0.5);
  color += vec3(0.8, 0.9, 1.0) * cfxShock * 0.25;
  color = 1.0 - exp(-1.4 * color);  // soft tone mapping keeps overlaps from clipping to white

  // Feedback: blend in a slightly risen copy of the last frame for glowing trails.
  vec3 previous = cfxLightOf(texture(iChannel1, (fragCoord - vec2(0.0, 0.6)) / iResolution.xy));
  color = max(color, previous * trails);
  fragColor = cfxLight(color, vec3(0.0));
}
