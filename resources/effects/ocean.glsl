// @name Ocean
// @description Rolling waves under a sky that follows the song: a glassy evening sea when calm, a heaving, foaming one when intense.
// @param swell  0.2 2.0 1.0 "Wave height"
// @param chop   0.0 2.0 1.0 "Choppiness"
// @param speed  0.2 3.0 1.0 "Speed"
// @color sea   #0b3d6b "Sea"
// @color sky   #ff9a5c "Sky"
// @toggle foam 1 "Foam"
// @needs tempo speech sections
#include "mood.glsl"

// Per-pixel memory (the same everywhere): r = how far the waves have rolled, so they speed
// up and slow down without jumping.

float band(float x) { return texture(iChannel0, vec2(x, 0.25)).r; }

float g_height;  // the song's intensity, shaping every wave
float g_rough;

// Height of one wave layer at x (strip heights); depth 0 = far, 1 = near.
float wave(float x, float depth, float t) {
  float bass = band(0.05), treble = band(0.6);
  float k = mix(2.5, 0.9, depth);
  float h = 0.5 * sin(x * k + t) + 0.25 * sin(x * k * 2.1 - t * 1.3 + depth * 4.0);
  h *= swell * (0.25 + 0.75 * bass) * mix(0.45, 1.35, g_height);
  h += chop * (0.02 + 0.12 * treble) * mix(0.4, 1.8, g_rough) * sin(x * k * 6.3 + t * 3.1 + depth * 9.0);
  return h;
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  float x = fragCoord.x / iResolution.y;
  vec4 prev = cfxPrevState(fragCoord);

  float intensity = cfx_mood_intensity();
  g_height = clamp(intensity + 0.4 * cfxBuild + 0.6 * cfxDrop, 0.0, 1.4);
  g_rough = cfxRoughness.y * intensity;
  float rate = speed * mix(0.5, 1.6, intensity) * (1.0 - 0.5 * cfxSpeech);
  float t = mod(prev.r + iTimeDelta * rate, 6283.0);
  cfxState = vec4(t, 0.0, 0.0, 0.0);

  // The sky: the effect's colour turned towards the song's mood; heavy and grey when the
  // music is intense and rough.
  vec3 skyColor = cfx_mood_tint(sky);
  float storm = smoothstep(0.3, 0.7, g_rough);
  skyColor = mix(skyColor, vec3(0.35, 0.36, 0.42), storm * 0.6);
  vec3 seaColor = mix(sea, sea * 0.6 + cfx_mood_color() * 0.15, moodStrength * 0.6);

  // Sky: warm at the horizon, darker above, with a soft sun glow.
  float horizon = 0.62;
  vec3 color = mix(skyColor, skyColor * 0.25 + vec3(0.05, 0.03, 0.12), smoothstep(horizon, 1.0, uv.y));
  // The sun sits higher for bright-sounding music, and moves on with each new section.
  float aspect = iResolution.x / iResolution.y;
  float sunX = aspect * (0.2 + 0.6 * fract(0.5 + 0.37 * float(cfxSection)));
  float sunY = horizon + 0.25 * cfxBrightness.y;
  color += skyColor * 0.6 * (1.0 - storm * 0.7) * exp(-length(vec2(x - sunX, (uv.y - sunY) * 2.0)) * 1.2);
  color += vec3(0.8, 0.85, 1.0) * max(cfxShock, cfxDrop) * 0.35 * (1.0 - uv.y * 0.3);  // a flash

  // Without a background the sky is left out: only the waves, over the title bar.
  vec3 skyBack = color;
  float cover = 0.0;

  // A surge with each beat: every crest lifts a little.
  float surge = (cfxTempoConfidence > 0.4 ? exp(-cfxBeatPhase * 4.0) : cfxBeat) * intensity;

  // Three layers, far to near; nearer layers sit lower, are taller and move faster.
  float sunDist = abs(x - sunX);
  for (int i = 0; i < 3; ++i) {
    float depth = float(i) / 2.0;
    float base = mix(horizon - 0.06, 0.3, depth);
    float h = base + mix(0.16, 0.5, depth) * wave(x + depth * 7.0, depth, t * (0.5 + 0.7 * depth)) +
              0.05 * surge * depth;
    float under = (h - uv.y) * iResolution.y;  // pixels below the crest
    if (under > -1.0) {
      float edge = clamp(under + 0.5, 0.0, 1.0);  // anti-aliased crest
      // Distant water is hazy and takes on the sky colour; near water is deep.
      vec3 water = mix(seaColor * (1.05 - 0.35 * depth), seaColor * (0.55 - 0.25 * depth),
                       clamp(under / (iResolution.y * 0.6), 0.0, 1.0));
      water = mix(water, skyColor * 0.6, (1.0 - depth) * 0.4);  // haze on distant water
      // Sun glitter: only in the sun's path, sparkling with the treble; calm water mirrors more.
      float facing = exp(-sunDist * mix(1.6, 0.8, depth));
      float sparkle = step(0.7, cfxHash(vec2(floor(x * 40.0), floor(t * 6.0))));
      water += skyColor * facing * exp(-under * 0.35) * (0.3 + 0.9 * band(0.75) * sparkle) * (1.0 - storm * 0.6);
      // Whitecaps: foam on the crests as the sea gets rough, on the beat, and on a drop.
      if (foam) {
        float whitecap = clamp(0.5 * g_rough + 0.4 * surge + cfxDrop, 0.0, 1.0);
        float n = 0.5 + 0.5 * sin(x * 9.0 + t * 1.7 + depth * 5.0) * sin(x * 3.7 - t * 0.9);
        water = mix(water, vec3(0.92, 0.96, 1.0),
                    smoothstep(2.0 + 3.0 * whitecap, 0.0, under) * whitecap * (0.4 + 0.6 * n) * (0.3 + 0.7 * depth));
      }
      color = mix(color, water, edge);
      cover = mix(cover, 1.0, edge);
    }
  }
  fragColor = cfxScene(color, skyBack, cover, vec3(0.0));
}
