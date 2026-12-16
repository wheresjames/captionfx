// @name Chrome Text
// @description The title as bevelled chrome: a mirrored horizon runs through the letters and a glint sweeps across on beats.
// @choice metal "Chrome|Gold|Rose gold|Palette" 0 "Metal"
// @param bevel   0.5 3.0 1.5 "Bevel size"
// @param shine   0.0 2.0 1.0 "Shine"
// @param speed   0.0 2.0 0.5 "Reflection drift"
// @toggle outline 1 "Dark outline"
// @titletext
// @textonly
#include "palette.glsl"

float mask(vec2 p) { return texture(cfxTitleMask, p / iResolution.xy).r; }

// The letters as a height map: the mask softened over a small disc, so edges slope.
float heightAt(vec2 p, float r) {
  float s = mask(p) * 2.0;
  for (int i = 0; i < 8; ++i) {
    float a = float(i) * 0.7854;
    s += mask(p + vec2(cos(a), sin(a)) * r);
  }
  return s / 10.0;
}

// Environment seen in the metal: sky above a sharp horizon, dark ground below,
// with a bright band just under the horizon (the classic airbrushed chrome look).
vec3 environment(float y, vec3 sky, vec3 ground) {
  vec3 c = y > 0.0 ? mix(sky * 0.9, sky * 0.35 + vec3(0.25), smoothstep(0.0, 1.0, y))
                   : mix(ground, ground * 0.25, smoothstep(0.0, -0.6, y));
  c += vec3(1.0) * exp(-pow((y + 0.08) * 14.0, 2.0)) * 0.9;  // hot horizon line
  c += sky * 0.5 * exp(-pow((y + 0.45) * 5.0, 2.0));         // light bouncing off the ground
  return c;
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  float px = cfxScale;
  float r = bevel * px;
  float m = mask(fragCoord);

  // Dark outline (a dilated mask) keeps the metal readable on any backdrop.
  float rim = 0.0;
  if (outline) {
    for (int i = 0; i < 8; ++i) {
      float a = float(i) * 0.7854;
      rim = max(rim, mask(fragCoord + vec2(cos(a), sin(a)) * 1.3 * px));
    }
  }
  if (max(m, rim) < 0.003) {
    fragColor = vec4(0.0);
    return;
  }

  // Normal from the height map's slope.
  float hx = heightAt(fragCoord + vec2(px, 0.0), r) - heightAt(fragCoord - vec2(px, 0.0), r);
  float hy = heightAt(fragCoord + vec2(0.0, px), r) - heightAt(fragCoord - vec2(0.0, px), r);
  vec3 n = normalize(vec3(-hx, -hy, 0.45));

  // Metal colours.
  vec3 sky, ground, tint;
  if (metal == 0) { sky = vec3(0.55, 0.75, 1.0); ground = vec3(0.32, 0.22, 0.16); tint = vec3(1.0); }
  else if (metal == 1) { sky = vec3(1.0, 0.86, 0.5); ground = vec3(0.4, 0.2, 0.05); tint = vec3(1.0, 0.85, 0.55); }
  else if (metal == 2) { sky = vec3(1.0, 0.75, 0.7); ground = vec3(0.35, 0.15, 0.15); tint = vec3(1.0, 0.8, 0.75); }
  else { sky = cfx_palette(0.9); ground = cfx_palette(0.15) * 0.6; tint = mix(vec3(1.0), cfx_palette(0.6), 0.5); }

  // Reflection coordinate: position within the text line, bent by the surface normal, so the
  // horizon cuts through the middle of the letters and wraps around the bevels.
  float ty = (fragCoord.y - (cfxTitleArea.y + cfxTitleArea.w * 0.5)) / max(cfxTitleArea.w, 1.0);
  float drift = 0.06 * sin(iTime * speed + fragCoord.x / max(cfxTitleArea.w, 1.0) * 0.4);
  float y = ty * 1.4 + n.y * 1.2 + drift - 0.12 * cfxLevel;
  vec3 color = environment(y, sky, ground) * tint;

  // Key light on the bevels.
  vec3 l = normalize(vec3(-0.4, 0.7, 0.6));
  float spec = pow(max(dot(reflect(-l, n), vec3(0.0, 0.0, 1.0)), 0.0), 18.0);
  color += vec3(1.0) * spec * 0.6 * shine;

  // A diagonal glint sweeping across the title, launched by each beat.
  float age = 1.0 - cfxBeat;  // 0 at the beat
  float sweepX = cfxTitleArea.x + cfxTitleArea.z * (age * 1.6 - 0.3);
  float diag = (fragCoord.x - sweepX) + (fragCoord.y - cfxTitleArea.y) * 0.8;
  color += vec3(1.0) * exp(-pow(diag / (4.0 * px), 2.0)) * cfxBeat * 1.2 * shine;
  // Little star sparkles on bright points of the bevel at loud moments.
  color += vec3(1.0) * pow(spec, 4.0) * cfxPeak * shine;

  color = 1.0 - exp(-1.6 * color);
  // Metal over its dark rim.
  vec3 rimColor = vec3(0.03, 0.03, 0.05);
  float a = max(m, rim * 0.85);
  fragColor = vec4(mix(rimColor, color, m / max(a, 1e-3)), a);
}
