// Shared trails for the CaptionFX effects (Fade in the classic layer model): what happens to
// the previous frame. Include after palette.glsl. Adds this option:
//
// @choice trail "Up / Down|Right / Left|Burst|Slow|Fast|Off" 3 "Trail"

float cfx_decay(float half_life) { return pow(0.5, iTimeDelta / max(half_life, 1e-3)); }

/// The previous frame, moved and faded by the chosen trail (straight alpha).
vec4 cfx_trail(vec2 fragCoord) {
  vec2 res = iResolution.xy;
  vec2 from = fragCoord;
  float half_life = 0.35;
  float flip = (cfxBeats % 2 == 0) ? 1.0 : -1.0;  // scroll direction flips on beats
  if (trail == 0) {         // Up / Down
    from.y -= flip * 1.6 * res.y * iTimeDelta;
    half_life = 0.22;
  } else if (trail == 1) {  // Right / Left
    from.x -= flip * 0.35 * min(res.x, res.y * 12.0) * iTimeDelta;
    half_life = 0.45;
  } else if (trail == 2) {  // Burst: zoom out from the middle, kicked by beats
    float zoom = 1.0 + iTimeDelta * (0.8 + 3.0 * cfxBeat);
    from = res * 0.5 + (fragCoord - res * 0.5) / zoom;
    half_life = 0.3;
  } else if (trail == 4) {  // Fast
    half_life = 0.07;
  } else if (trail == 5) {  // Off
    return vec4(0.0);
  }
  if (any(lessThan(from, vec2(0.0))) || any(greaterThan(from, res))) return vec4(0.0);
  vec4 previous = texture(iChannel1, from / res);
  previous.a *= cfx_decay(half_life);
  return previous.a < 0.01 ? vec4(0.0) : previous;
}

