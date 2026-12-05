// SPDX-License-Identifier: MIT
// Copyright (c) 2026 noctalia-screensaver contributors
// name: flow-field — silky streamlines following a slowly evolving vector field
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

// flow direction angle at p (two octaves, slowly morphing)
float fieldAngle(vec2 p, float t) {
  float n = vnoise(p * 0.9 + vec2(t * 0.035, -t * 0.02))
          + 0.5 * vnoise(p * 1.9 + vec2(-t * 0.03, t * 0.025) + 5.2);
  return n * 4.2;
}

vec3 dither(vec3 c, vec2 fc) {
  float n = hash21(fc + fract(iTime) * 71.0) - 0.5;
  return c + n * (1.0 / 255.0) * smoothstep(0.0, 0.02, dot(c, vec3(0.333)));
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = (fragCoord - 0.5 * iResolution.xy) / iResolution.y;
  float t = iTime;
  vec3 bg = uPalette[3];
  vec2 p0 = uv * 3.2;

  // line-integral convolution: average a fine noise texture along the streamline
  const int N = 9;
  const float STEP = 0.075;
  float acc = 0.0, wsum = 0.0;
  for (int dir = 0; dir < 2; dir++) {
    vec2 p = p0;
    float sgn = dir == 0 ? 1.0 : -1.0;
    for (int i = 0; i < N; i++) {
      float a = fieldAngle(p, t);
      p += sgn * STEP * vec2(cos(a), sin(a));
      float w = 1.0 - float(i) / float(N);
      // the noise texture itself drifts along time so streaks appear to flow
      vec2 q = p * 11.0 + vec2(t * 0.35, 0.0);
      acc += w * vnoise(q);
      wsum += w;
    }
  }
  float streak = acc / wsum;                       // ~0.5 mean, low variance
  streak = smoothstep(0.32, 0.72, streak);          // pull contrast back out

  // large scale colour and presence masks
  float zone = vnoise(uv * 1.3 + vec2(t * 0.02, 3.0));
  float presence = smoothstep(0.25, 0.75, vnoise(uv * 0.9 + vec2(-t * 0.015, 11.0)));
  vec3 tint = mix(uPalette[0], uPalette[1], smoothstep(0.3, 0.7, zone));
  tint = mix(tint, uPalette[2], smoothstep(0.65, 0.95, vnoise(uv * 1.7 + 20.0 + t * 0.02)) * 0.7);

  float boost = 1.0 + 0.3 * uAudio.y + 0.15 * uAudio.w;
  vec3 col = bg * 0.45 + tint * streak * (0.08 + 0.42 * presence) * boost;

  float vig = smoothstep(1.3, 0.25, length(uv));
  col *= 0.5 + 0.5 * vig;

  fragColor = vec4(dither(col, fragCoord), 1.0);
}
