// @name Ripple Pool
// @description Water that ripples with the music and takes on the song's mood.
// @param drop    0.5 3.0 1.4 "Stone size"
// @param rain    0.0 2.0 0.8 "Drops with the music"
// @param swell   0.0 2.0 1.0 "Waves from the spectrum"
// @param calm    0.90 0.999 0.985 "Wave life"
// @toggle bolts 1 "Lightning on the hardest hits"
// @color water  #0a2f5c "Water"
// @color glint  #9fe8ff "Highlights"
// @color low    #ff5a8a "Bass light"
// @color high   #7ff0ff "Treble light"
// @choice pool "Accent glow|Spectrum|Dark" 1 "Pool floor"
// @needs tempo speech sections
#include "mood.glsl"

// Per-pixel memory: r = height now, g = height one frame ago, b = this column's band
// level last frame (to see it rise).
float heightAt(vec2 c) {
  c = clamp(c, vec2(0.5), iResolution.xy - 0.5);
  return cfxPrevState(c).r;
}

float hash(vec2 p) { return cfxHash(p); }

float band(float u) { return texture(iChannel0, vec2(clamp(u, 0.0, 1.0), 0.25)).r; }

// Average energy over a stretch of the (log-spaced) spectrum.
float bandRange(float from, float to) {
  float sum = 0.0;
  for (int i = 0; i < 6; i++) sum += band(mix(from, to, (float(i) + 0.5) / 6.0));
  return sum / 6.0;
}

// The light of a pitch: bass warm, mids the highlight colour, treble cool.
vec3 pitchColor(float u) {
  // Each new section of the song swaps the bass and treble light.
  bool swap = cfxSection % 2 == 1;
  vec3 lo = swap ? high : low, hi = swap ? low : high;
  return u < 0.5 ? mix(lo, glint, u * 2.0) : mix(glint, hi, u * 2.0 - 1.0);
}

// Smooth 1D value noise, for the lightning's path.
float noise1(float x) {
  float i = floor(x);
  return mix(hash(vec2(i, 0.5)), hash(vec2(i + 1.0, 0.5)), smoothstep(0.0, 1.0, x - i));
}

// The lightning bolt of shock number n: its height at x, jagged at two scales.
float boltY(float x, float n) {
  return iResolution.y * (0.5 + 0.55 * (noise1(x / (40.0 * cfxScale) + n * 7.0) - 0.5) +
                          0.25 * (noise1(x / (7.0 * cfxScale) + n * 13.0) - 0.5));
}

const float COLUMNS = 14.0;  // stretches of water, each fed by its part of the spectrum
const float TAU = 6.2831853;

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec4 prev = cfxPrevState(fragCoord);
  float frames = clamp(iTimeDelta * 60.0, 0.25, 4.0);  // this frame in 60 fps frames
  float bass = bandRange(0.0, 0.12);
  float treble = bandRange(0.62, 0.95);

  // Discrete wave equation: neighbours pull the surface, the previous frame gives momentum.
  float sum = heightAt(fragCoord + vec2(1, 0)) + heightAt(fragCoord - vec2(1, 0)) +
              heightAt(fragCoord + vec2(0, 1)) + heightAt(fragCoord - vec2(0, 1));
  // Damping per second (the same at any frame rate), and much stronger as the music fades,
  // so the pool settles within about half a second of silence.
  float loud = smoothstep(0.015, 0.12, cfxLevel);
  float h = (sum * 0.5 - prev.g) * pow(calm * mix(0.9, 1.0, loud), frames);

  float column = floor(fragCoord.x / iResolution.x * COLUMNS);
  float u = (column + 0.5) / COLUMNS;
  float level = band(u);
  vec2 centre = vec2(u * iResolution.x, iResolution.y * (0.35 + 0.3 * hash(vec2(column, 9.0))));

  // The spectrum itself: a wave source in every column, beating as strongly as its band
  // plays. Its period grows with lower pitch (waves move about a pixel per frame here), so
  // bass rolls in long swells and treble in fine chop.
  float period = mix(48.0, 7.0, pow(u, 0.8));  // frames
  float phase = TAU * (float(iFrame) / period + hash(vec2(column, 5.0)));
  float spread = iResolution.y * mix(0.32, 0.14, u);
  vec2 d = fragCoord - centre;
  // Intense passages chop harder, calm ones lie flatter; someone talking calms it further.
  float energy = cfxEnergy.x;
  float talk = cfxSpeech;
  h -= swell * 0.35 * mix(0.45, 1.3, energy) * (1.0 - 0.6 * talk) * pow(level, 1.4) * sin(phase) *
       exp(-dot(d, d) / (spread * spread));

  // Lightning on a shock (the hardest hits) and on a drop: the bolt strikes the water too.
  float flash = max(cfxShock, cfxDrop);
  float bolt = 0.0;
  if (bolts && flash > 0.02) {
    float dist = abs(fragCoord.y - boltY(fragCoord.x, float(cfxShocks + 31 * cfxDrops)));
    bolt = flash * (exp(-pow(dist / (1.1 * cfxScale), 2.0)) + 0.35 * exp(-dist / (5.0 * cfxScale)));
    if (flash > 0.98) h -= 0.8 * exp(-pow(dist / (1.5 * cfxScale), 2.0));
  }
  // A drop splashes the whole pool.
  if (cfxDrop > 0.97) h -= 1.6 * exp(-pow((fragCoord.y - iResolution.y * 0.5) / (iResolution.y * 0.35), 2.0));

  float r = drop * 2.5 * cfxScale;
  // A stone on each beat, as heavy as the bass (and the song's punch) behind it, on the bass
  // (left) side. With a steady tempo the stone lands on the beat itself, not after it.
  bool beat = cfxTempoConfidence > 0.5 ? cfxBeatPhase < prev.a - 0.5 : cfxBeat > 0.93;
  if (beat) {
    vec2 stone = vec2((0.04 + 0.4 * hash(vec2(float(cfxBeats), 1.0))) * iResolution.x,
                      (0.3 + 0.4 * hash(vec2(2.0, float(cfxBeats)))) * iResolution.y);
    float weight = clamp(0.35 + bass * 1.6, 0.35, 1.6) * mix(0.7, 1.4, cfxPunch.y) * (1.0 - 0.7 * talk);
    float size = r * mix(0.8, 1.3, clamp(bass * 1.5, 0.0, 1.0));
    h -= 3.0 * weight * exp(-dot(fragCoord - stone, fragCoord - stone) / (size * size));
  }

  // Each column also drops a ripple when its part of the spectrum jumps (attacks, notes).
  float rise = (level - prev.b) / frames;
  // Rough music (distortion, cymbals) and a build-up rain more; talking rains less.
  float threshold = 0.05 / max(rain * mix(0.7, 1.6, cfxRoughness.y) * (1.0 + cfxBuild) * (1.0 - 0.6 * talk), 0.05);
  if (rise > threshold) {
    float seed = column * 7.31 + float(iFrame) * 0.137;
    vec2 at = vec2((column + 0.2 + 0.6 * hash(vec2(seed, 3.1))) / COLUMNS * iResolution.x,
                   (0.2 + 0.6 * hash(vec2(4.7, seed))) * iResolution.y);
    float size = r * mix(1.1, 0.4, u);
    float strength = clamp(rise / threshold - 1.0, 0.0, 1.5) * mix(1.4, 0.7, u);
    h -= strength * exp(-dot(fragCoord - at, fragCoord - at) / (size * size));
  }
  cfxState = vec4(clamp(h, -4.0, 4.0), prev.r, level, cfxBeatPhase);

  // Shading: the slope bends the view of the pool floor and catches the light.
  vec2 slope = vec2(heightAt(fragCoord + vec2(1, 0)) - heightAt(fragCoord - vec2(1, 0)),
                    heightAt(fragCoord + vec2(0, 1)) - heightAt(fragCoord - vec2(0, 1)));
  vec3 n = normalize(vec3(-slope * 1.5, 1.0));
  // Treble sparkles; a build-up makes the whole surface shimmer more and more.
  float spec = pow(max(dot(n, normalize(vec3(0.3, 0.5, 1.0))), 0.0), 60.0) * (1.0 + treble * 1.5) * (1.0 + 1.5 * cfxBuild);
  float wave = clamp(length(slope) * 0.6, 0.0, 1.0);

  // The floor's light: each stretch lit as brightly as its band plays, in its pitch's
  // colour, seen through the moving water.
  vec2 uv = fragCoord / iResolution.xy + slope * 0.02;
  float power = pow(band(uv.x), 0.8);
  // The song's mood colour (Mood colours, Mood strength) over the pitch colours.
  vec3 moodColor = cfx_mood_color();
  vec3 light = mix(pitchColor(uv.x), moodColor, moodStrength * 0.7) * power;
  vec3 waterColor = mix(water, moodColor * 0.35, moodStrength);
  vec3 glintColor = mix(mix(glint, mix(glint, moodColor, 0.6), moodStrength), vec3(1.0), cfxBuild * 0.5);

  if (!cfxBackground) {
    // Only the ripples: their light and shade over the title bar (straight alpha).
    vec3 color = mix(light + waterColor * 0.5, glintColor, clamp(spec * 2.0, 0.0, 1.0));
    color = mix(color, vec3(1.0), clamp(bolt, 0.0, 1.0));
    fragColor = vec4(color, clamp(wave * 0.8 + spec * 1.2 + power * wave * 0.6 + bolt, 0.0, 1.0));
    return;
  }

  vec3 bottom;
  if (pool == 0) bottom = cfxAccent * (0.25 + 0.35 * sin(uv.x * 9.0 + iTime * 0.4) * sin(uv.y * 5.0)) + light * 0.6;
  else if (pool == 1) bottom = waterColor * 0.35 + light * (0.55 + 0.45 * (1.0 - uv.y));
  else bottom = vec3(0.02);
  vec3 color = mix(waterColor, bottom, 0.6) * (0.7 + 0.5 * wave) + glintColor * spec * 1.4 + light * wave * 0.5;
  color += vec3(bolt);  // the flash lights the whole strip a little, the bolt a lot
  color += moodColor * flash * 0.12;
  fragColor = vec4(color, 1.0);
}
