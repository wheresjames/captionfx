// @name Plasma
// @description Classic demo-scene plasma that swirls faster and brighter with the beat.
// @param speed      0.0 3.0 1.0  "Speed"
// @param scale      0.2 3.0 1.0  "Pattern size"
// @param saturation 0.0 1.0 0.85 "Colourfulness"
// @toggle pulse 1 "Pulse on beats"

vec3 hsv(float h, float s, float v) {
  vec3 k = clamp(abs(mod(h * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
  return v * mix(vec3(1.0), k, s);
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  // Work in strip-height units so the pattern looks the same at any width.
  vec2 p = fragCoord / iResolution.y / scale;
  float t = iTime * speed * (1.0 + 0.8 * cfxLevel);
  float v = sin(p.x * 1.7 + t);
  v += sin(p.y * 2.3 - t * 1.3);
  v += sin((p.x + p.y) * 1.1 + t * 0.7);
  v += sin(length(p - vec2(iResolution.x / iResolution.y * 0.5 / scale + sin(t * 0.3) * 3.0, 0.5)) * 2.5 - t);
  float hue = v * 0.125 + t * 0.05;
  float bright = 0.45 + 0.35 * cfxLevel + (pulse ? 0.35 * cfxBeat : 0.0);
  fragColor = vec4(hsv(hue, saturation, bright * (0.75 + 0.25 * sin(v * 3.0))), 1.0);
}
