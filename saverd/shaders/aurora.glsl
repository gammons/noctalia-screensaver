// SPDX-License-Identifier: MIT
// Copyright (c) 2026 noctalia-screensaver contributors
// name: aurora — layered northern-light curtains swaying above a dark horizon
// Contract: defines mainImage(); prelude provides iTime, iResolution, iFrame,
// uAudio (bass, mid, treble, level) and uPalette[4] (primary, secondary, tertiary, surface).

float hash21(vec2 p) {
  p = fract(p * vec2(0.1031, 0.1030));
  p += dot(p, p.yx + 33.33);
  return fract((p.x + p.y) * p.x);
}

float vnoise(vec2 p) {
  vec2 i = floor(p), f = fract(p);
  f = f * f * (3.0 - 2.0 * f);
  return mix(mix(hash21(i), hash21(i + vec2(1, 0)), f.x),
             mix(hash21(i + vec2(0, 1)), hash21(i + vec2(1, 1)), f.x), f.y);
}

float fbm(vec2 p) {
  float s = 0.0, a = 0.5;
  for (int i = 0; i < 4; i++) {
    s += a * vnoise(p);
    p = p * 2.03 + vec2(17.1, 9.7);
    a *= 0.5;
  }
  return s;
}

vec3 dither(vec3 c, vec2 fc) {
  float n = hash21(fc + fract(iTime) * 71.0) - 0.5;
  return c + n * (1.0 / 255.0) * smoothstep(0.0, 0.02, dot(c, vec3(0.333)));
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  float aspect = iResolution.x / iResolution.y;
  float t = iTime;
  vec3 bg = uPalette[3];

  vec3 col = bg * 0.35 * mix(1.0, 0.5, uv.y); // sky, a touch lighter near the horizon

  float swell = 1.0 + 0.25 * uAudio.x + 0.15 * uAudio.w;

  for (int i = 0; i < 3; i++) {
    float fi = float(i);
    float x = uv.x * aspect;
    // the curtain's lower edge wanders slowly across the sky
    float edge = 0.40 + 0.10 * fi
               + 0.13 * sin(x * (1.1 + 0.4 * fi) + t * (0.06 + 0.02 * fi) + fi * 2.1)
               + 0.10 * (fbm(vec2(x * 0.9 + fi * 7.0, t * 0.03 + fi)) - 0.5);
    float d = uv.y - edge;

    // vertical rays: noise stretched along y so it reads as streaks
    float rays = fbm(vec2(x * 5.0 + fi * 13.0 + t * 0.05, t * 0.04 + fi * 3.0));
    rays = 0.15 + 1.5 * rays * rays;

    // bright foot, long soft fade upward
    float body = smoothstep(-0.03, 0.01, d) * exp(-max(d, 0.0) * (2.2 + fi * 0.6));
    float foot = exp(-pow(d / 0.035, 2.0));
    float k = (body * 0.55 + foot * 0.35) * rays;

    vec3 tint = fi < 0.5 ? uPalette[0] : (fi < 1.5 ? uPalette[2] : uPalette[1]);
    vec3 hot = mix(tint, uPalette[2], smoothstep(0.0, 0.35, d));
    col += mix(tint, hot, 0.5) * k * 0.55 * swell * (1.0 - 0.18 * fi);
  }

  // dark ground silhouette keeps the bottom of the frame truly black
  float ground = 0.07 + 0.03 * fbm(vec2(uv.x * aspect * 3.0, 1.0));
  col *= smoothstep(ground - 0.05, ground + 0.02, uv.y);

  fragColor = vec4(dither(col, fragCoord), 1.0);
}
