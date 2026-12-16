// The song's mood, for effects that want to follow it. Include this file and the effect
// gets CaptionFX's mood analysis, the standard Mood options in Settings, and the helpers
// below. (Uniforms: cfxEnergy, cfxBrightness, cfxRoughness, cfxPunch, cfxPulse as vec2
// fast/slow 0..1; see docs/captionfx.md, "Mood".)
//
// @needs mood speech
// @choice moodPalette "Title Toy|Seasons|Ice and fire|Neon night|Desktop accent" 1 "Mood colours"
// @param  moodStrength 0.0 1.0 0.8 "Mood strength"

// The palette's colour for an energy (calm .. intense) and brightness (warm/dark .. bright).
vec3 cfx_mood_palette(float energy, float brightness) {
  float e = clamp(energy, 0.0, 1.0), b = clamp(brightness, 0.0, 1.0);
  if (moodPalette == 0) return cfxMood(e);  // Title Toy: one ramp, cool green .. red
  if (moodPalette == 4) {                   // around the desktop's accent colour
    vec3 base = mix(cfxAccent * 0.25, cfxAccent, e);
    return mix(base, mix(base, vec3(1.0), 0.5), b * 0.6);
  }
  // Four corners: calm/dark, calm/bright, intense/dark, intense/bright.
  vec3 c00, c01, c10, c11;
  if (moodPalette == 1) {  // Seasons: deep sea green, pale sky, crimson, amber
    c00 = vec3(0.04, 0.22, 0.20); c01 = vec3(0.55, 0.78, 0.82);
    c10 = vec3(0.55, 0.04, 0.22); c11 = vec3(1.00, 0.62, 0.12);
  } else if (moodPalette == 2) {  // Ice and fire: navy, ice, ember, flame
    c00 = vec3(0.02, 0.07, 0.25); c01 = vec3(0.55, 0.85, 1.00);
    c10 = vec3(0.45, 0.03, 0.00); c11 = vec3(1.00, 0.85, 0.35);
  } else {  // Neon night: violet, teal, magenta, hot pink
    c00 = vec3(0.10, 0.00, 0.25); c01 = vec3(0.00, 0.65, 0.75);
    c10 = vec3(0.75, 0.00, 0.55); c11 = vec3(1.00, 0.25, 0.35);
  }
  return mix(mix(c00, c01, b), mix(c10, c11, b), e);
}

// How intense the music is overall, 0..1 (cfxIntensity(): a steady ballad about 0.2,
// steady rock about 0.9).
float cfx_mood_intensity() { return cfxIntensity(); }

// The song's colour right now: its intensity and brightness, and a white flash on a shock.
vec3 cfx_mood_color() {
  vec3 c = cfx_mood_palette(cfx_mood_intensity(), cfxBrightness.y);
  return mix(c, vec3(1.0), clamp(cfxShock, 0.0, 1.0) * 0.85);
}

// An effect's own colour turned towards the song's mood, as far as Mood strength says.
vec3 cfx_mood_tint(vec3 own) { return mix(own, cfx_mood_color(), moodStrength); }

// How fast things should move: slow when calm, quick when intense (about 0.5 .. 1.6).
float cfx_mood_speed() { return mix(1.0, mix(0.5, 1.6, cfx_mood_intensity()), moodStrength); }

// 1 when the music is calm (or someone talks): a cue to settle down.
float cfx_mood_calm() { return 1.0 - cfx_mood_intensity(); }
