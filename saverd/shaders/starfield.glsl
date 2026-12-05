// SPDX-License-Identifier: MIT
// Copyright (c) 2026 noctalia-screensaver contributors
// name: starfield — parallax stars drifting past a faint coloured nebula
// Contract: defines mainImage(); prelude provides iTime, iResolution, iFrame,
// uAudio (bass, mid, treble, level) and uPalette[4] (primary, secondary, tertiary, surface).

float hash21(vec2 p) {
  p = fract(p * vec2(0.1031, 0.1030));
  p += dot(p, p.yx + 33.33);
  return fract((p.x + p.y) * p.x);
}

vec2 hash22(vec2 p) {
  vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
  q += dot(q, q.yzx + 33.33);
  return fract((q.xx + q.yz) * q.zy);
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
    p = p * 2.02 + vec2(11.3, 4.7);
    a *= 0.5;
  }
  return s;
}

vec3 dither(vec3 c, vec2 fc) {
  float n = hash21(fc + fract(iTime) * 71.0) - 0.5;
  return c + n * (1.0 / 255.0) * smoothstep(0.0, 0.02, dot(c, vec3(0.333)));
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = (fragCoord - 0.5 * iResolution.xy) / iResolution.y;
  float t = iTime;
  vec3 bg = uPalette[3];

  // nebula: two faint fbm clouds, very slowly turning
  float ang = t * 0.006;
  vec2 q = mat2(cos(ang), -sin(ang), sin(ang), cos(ang)) * uv * 1.6;
  float n1 = fbm(q + vec2(t * 0.01, 0.0));
  float n2 = fbm(q * 1.3 + 9.0 - vec2(0.0, t * 0.012));
  vec3 col = bg * 0.35;
  col += uPalette[0] * smoothstep(0.45, 0.85, n1) * 0.16;
  col += uPalette[1] * smoothstep(0.50, 0.90, n2) * 0.13;

  // stars: layers fly outward from the centre; each layer fades in and out
  const int LAYERS = 6;
  for (int i = 0; i < LAYERS; i++) {
    float fi = float(i);
    float depth = fract(fi / float(LAYERS) + t * 0.018);   // 0 far .. 1 near
    float scale = mix(34.0, 5.0, depth);
    float fade = smoothstep(0.0, 0.15, depth) * smoothstep(1.0, 0.8, depth);

    vec2 g = uv * scale + 17.0 * fi;
    vec2 id = floor(g);
    vec2 f = fract(g) - 0.5;
    vec2 h = hash22(id + fi * 31.0);
    float present = step(0.82, h.x);                       // sparse
    vec2 pos = (h - 0.5) * 0.5;
    float d = length(f - pos);

    float size = mix(0.03, 0.065, depth) * (0.6 + 0.8 * hash21(id + 3.0));
    float core = exp(-pow(d / size, 2.0));
    float halo = exp(-pow(d / (size * 2.6), 2.0)) * 0.14 * smoothstep(0.5, 0.3, d);
    float tw = 0.75 + 0.25 * sin(t * (0.8 + 2.0 * h.y) + h.x * 40.0 + 2.0 * uAudio.z);

    vec3 tint = mix(vec3(1.0), h.y < 0.5 ? uPalette[2] : uPalette[0], 0.45);
    col += tint * (core + halo) * present * fade * tw * (0.35 + 0.65 * depth);
  }

  col *= 1.0 + 0.2 * uAudio.w;
  fragColor = vec4(dither(col, fragCoord), 1.0);
}
