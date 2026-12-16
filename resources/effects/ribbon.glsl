// @name Ribbon
// @description The live waveform as a glowing ribbon with soft echoes.
// @param thickness 0.5 4.0 1.5 "Thickness"
// @param echo      0.0 0.95 0.75 "Echoes"
// @param amplitude 0.2 1.5 0.8 "Height"
// @color tint #ff4fd8 "Colour"
// @toggle accent 0 "Use desktop accent"

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  float wave = texture(iChannel0, vec2(uv.x, 0.75)).r - 0.5;
  float y = 0.5 + wave * amplitude;
  float px = 1.0 / iResolution.y;
  float d = abs(uv.y - y) / px;  // distance in pixels
  float core = smoothstep(thickness * cfxScale, 0.0, d);
  float glow = exp(-d / (4.0 * thickness * cfxScale)) * 0.5;
  vec3 c = accent ? cfxAccent : tint;
  vec3 color = c * (core + glow) * (0.6 + 0.6 * cfxLevel) + vec3(0.6) * core * cfxBeat;
  vec3 previous = cfxLightOf(texture(iChannel1, uv));
  fragColor = cfxLight(max(color, previous * echo), vec3(0.0));
}
