// @name Starfield
// @description Stars drifting past that speed up with the song: a quiet drift when calm, warp speed when intense, a jump on the drop.
// @param density 0.1 1.0 0.5 "Star density"
// @param speed   0.0 3.0 1.0 "Drift speed"
// @param trails  0.0 0.95 0.6 "Trails"
// @color tint #cfe4ff "Star colour"
// @needs tempo speech sections
#include "mood.glsl"

// Per-pixel memory (the same everywhere): r = how far the stars have travelled, g = how
// fast (smoothed), so warp speed builds up and dies away.

float hash(vec2 p) { return cfxHash(p); }

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec4 prev = cfxPrevState(fragCoord);
  float intensity = cfx_mood_intensity();

  // Speed: a drift when calm, racing when intense, climbing through a build towards a
  // warp jump on the drop. Smoothed so it surges rather than jumps.
  float target = speed * (mix(0.4, 3.0, intensity * intensity) + 6.0 * cfxBuild * cfxBuild + 20.0 * cfxDrop) *
                 (1.0 - 0.6 * cfxSpeech);
  float v = mix(target, prev.g, pow(0.5, iTimeDelta / 0.35));
  float travelled = mod(prev.r + v * iTimeDelta * 12.0 * cfxScale, 1.0e5);
  cfxState = vec4(travelled, v, 0.0, 0.0);

  // Stretch into streaks at speed.
  float streak = 1.0 + 2.5 * smoothstep(1.5, 8.0, v);
  // A soft pulse on each beat.
  float beat = cfxTempoConfidence > 0.4 ? exp(-cfxBeatPhase * 6.0) : cfxBeat;
  vec3 starColor = mix(tint, cfx_mood_color(), moodStrength * 0.6);
  starColor /= max(max(starColor.r, max(starColor.g, starColor.b)), 0.05);

  vec3 color = vec3(0.0);
  // Three layers at different depths drift at different speeds.
  for (int layer = 0; layer < 3; ++layer) {
    float depth = 1.0 + float(layer);
    float cell = 6.0 * depth * cfxScale;
    vec2 p = fragCoord + vec2(travelled / depth, 0.0);
    vec2 id = floor(p / cell);
    vec2 local = fract(p / cell) - 0.5;
    float present = step(1.0 - density * mix(0.25, 0.45, intensity), hash(id + float(layer) * 17.0));
    vec2 offset = vec2(hash(id + 3.1), hash(id + 7.7)) - 0.5;
    vec2 q = local - offset * 0.6;
    q.x /= streak / depth + (1.0 - 1.0 / depth);  // nearer stars streak more
    float d = length(q);
    float twinkle = 0.5 + 0.5 * sin(iTime * (2.0 + 3.0 * hash(id)) + hash(id) * 30.0);
    float size = (0.08 + 0.05 * cfxLevel + 0.08 * beat * intensity) / depth;
    // Each star a little of the palette, so a calm song sparkles cool and an intense one
    // hot; at full brightness whatever the palette's shade.
    vec3 c = mix(starColor, cfx_mood_palette(intensity, hash(id + 2.0)), 0.35 * moodStrength);
    c /= max(max(c.r, max(c.g, c.b)), 0.05);
    color += c * present * smoothstep(size, 0.0, d) * (0.4 + 0.8 * twinkle) * (1.4 - 0.3 * depth);
  }
  color += vec3(0.9, 0.95, 1.0) * cfxDrop * 0.5;  // the flash of the jump

  vec3 previous = cfxLightOf(texture(iChannel1, fragCoord / iResolution.xy));
  color = max(color, previous * trails);
  fragColor = cfxLight(color, vec3(0.0));
}
