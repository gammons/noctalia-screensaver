#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

#include "audio.hpp"

namespace {

constexpr double kFrameDt = double(kAudioFrames) / kSampleRate;

std::vector<float> sine(double freq, float amp, size_t frames, size_t startFrame = 0) {
  std::vector<float> v(frames * 2);
  for (size_t i = 0; i < frames; ++i) {
    double ph = 2.0 * std::numbers::pi * freq * double(startFrame + i) / kSampleRate;
    float s = amp * float(std::sin(ph));
    v[2 * i] = s;
    v[2 * i + 1] = s;
  }
  return v;
}

double rms(const std::vector<float>& v) {
  double acc = 0;
  for (float s : v)
    acc += double(s) * s;
  return std::sqrt(acc / double(v.size()));
}

bool allZero(std::span<const float> v) {
  return std::all_of(v.begin(), v.end(), [](float s) { return s == 0.0f; });
}

} // namespace

TEST_CASE("silence detector waits 2 seconds") {
  SilenceDetector d;
  std::vector<float> zeros(2048, 0.0f);
  CHECK_FALSE(d.update(zeros, 0.5));
  CHECK_FALSE(d.update(zeros, 0.5));
  CHECK_FALSE(d.update(zeros, 0.5));
  CHECK(d.update(zeros, 0.5));
  CHECK(d.update(zeros, 0.5));

  auto loud = sine(440, 0.3f, 1024);
  CHECK_FALSE(d.update(loud, 0.5));
  CHECK_FALSE(d.update(zeros, 0.5));
  CHECK_FALSE(d.update(zeros, 0.5));
  CHECK_FALSE(d.update(zeros, 0.5));
  CHECK(d.update(zeros, 0.5));
}

TEST_CASE("synthetic is deterministic and bounded") {
  std::vector<float> a(kSampleRate * 2), b(kSampleRate * 2), c(kSampleRate * 2);
  SyntheticGenerator ga(7), gb(7), gc(8);
  ga.fill(a, 0.0);
  gb.fill(b, 0.0);
  gc.fill(c, 0.0);
  CHECK(a == b);
  CHECK(a != c);
  for (float s : a)
    REQUIRE(std::abs(s) <= 1.0f);
  double r = rms(a);
  CHECK(r >= 0.02);
  CHECK(r <= 0.3);

  SyntheticGenerator g1(11), g2(11);
  std::vector<float> x(1024), y(1024);
  for (int i = 0; i < 5; ++i) {
    double t = 3.0 + i * 1024.0 / 2 / kSampleRate;
    g1.fill(x, t);
    g2.fill(y, t);
    CHECK(x == y);
  }
}

TEST_CASE("synthetic pulses at 100 bpm") {
  const size_t frames = size_t(kSampleRate * 4.2);
  std::vector<float> s(frames * 2);
  SyntheticGenerator(3).fill(s, 0.0);

  // one-pole low-pass at 150 Hz, running energy over a 60 ms window (long enough
  // that the pink noise floor doesn't jitter the peak position)
  const double a = 1.0 - std::exp(-2.0 * std::numbers::pi * 150.0 / kSampleRate);
  const size_t win = kSampleRate * 6 / 100;
  std::vector<double> cum(frames + 1, 0.0);
  double y = 0;
  for (size_t i = 0; i < frames; ++i) {
    y += a * (double(s[2 * i]) - y);
    cum[i + 1] = cum[i] + y * y;
  }
  std::vector<double> peaks;
  const size_t beat = size_t(0.6 * kSampleRate);
  for (size_t k = 0; k < 6; ++k) {
    size_t best = 0;
    double bestE = -1;
    for (size_t i = k * beat + win; i < (k + 1) * beat; ++i) {
      double e = cum[i] - cum[i - win];
      if (e > bestE) {
        bestE = e;
        best = i;
      }
    }
    peaks.push_back(double(best) / kSampleRate);
  }
  for (size_t k = 1; k < peaks.size(); ++k)
    CHECK(std::abs((peaks[k] - peaks[k - 1]) - 0.6) <= 0.01);
}

TEST_CASE("mixer uses real audio when loud") {
  AudioMixer m(1, AudioMode::System);
  auto in = sine(440, 0.3f, kAudioFrames);
  for (int i = 0; i < 5; ++i) {
    AudioFrame f = m.next(in, i * kFrameDt, kFrameDt);
    CHECK_FALSE(f.synthetic);
    CHECK(std::equal(in.begin(), in.end(), f.stereo.begin()));
    CHECK(f.level == Catch::Approx(0.3 / std::sqrt(2.0)).margin(0.01));
  }
}

TEST_CASE("mixer crossfades to synthetic after silence") {
  AudioMixer m(5, AudioMode::System);
  std::vector<float> zeros(kAudioFrames * 2, 0.0f);
  const double dt = 0.01;
  SyntheticGenerator refGen(5);
  std::vector<float> ref(kAudioFrames * 2);
  for (int i = 0; i <= 360; ++i) {
    double t = i * dt;
    AudioFrame f = m.next(zeros, t, dt);
    refGen.fill(ref, t);
    if (i == 150) {
      CHECK_FALSE(f.synthetic);
      CHECK(allZero(f.stereo));
    }
    if (i == 275) {
      double dot = 0, nn = 0;
      for (size_t k = 0; k < ref.size(); ++k) {
        dot += double(f.stereo[k]) * ref[k];
        nn += double(ref[k]) * ref[k];
      }
      double ratio = dot / nn;
      CHECK(ratio > 0.4);
      CHECK(ratio < 0.6);
      CHECK_FALSE(allZero(f.stereo));
      CHECK_FALSE(std::equal(ref.begin(), ref.end(), f.stereo.begin()));
    }
    if (i == 360) {
      CHECK(f.synthetic);
      CHECK(std::equal(ref.begin(), ref.end(), f.stereo.begin()));
    }
  }
}

TEST_CASE("mixer crossfades back to real when audio returns") {
  AudioMixer m(5, AudioMode::System);
  std::vector<float> zeros(kAudioFrames * 2, 0.0f);
  auto loud = sine(440, 0.3f, kAudioFrames);
  const double dt = 0.01;
  int i = 0;
  for (; i <= 400; ++i)
    m.next(zeros, i * dt, dt);
  CHECK(m.next(zeros, i * dt, dt).synthetic);
  for (int k = 0; k < 160; ++k, ++i)
    m.next(loud, i * dt, dt);
  AudioFrame f = m.next(loud, i * dt, dt);
  CHECK_FALSE(f.synthetic);
  CHECK(std::equal(loud.begin(), loud.end(), f.stereo.begin()));
}

TEST_CASE("mixer handles short and long input") {
  AudioMixer m(1, AudioMode::System);
  auto shortIn = sine(440, 0.3f, 100);
  AudioFrame f = m.next(shortIn, 0.0, kFrameDt);
  const size_t pad = (kAudioFrames - 100) * 2;
  CHECK(allZero(std::span<const float>(f.stereo.data(), pad)));
  CHECK(std::equal(shortIn.begin(), shortIn.end(), f.stereo.begin() + pad));

  auto longIn = sine(440, 0.3f, kAudioFrames * 3);
  AudioFrame g = m.next(longIn, 0.0, kFrameDt);
  CHECK(std::equal(longIn.end() - kAudioFrames * 2, longIn.end(), g.stereo.begin()));

  AudioFrame e = m.next({}, 0.0, kFrameDt);
  CHECK(allZero(e.stereo));
  CHECK_FALSE(e.synthetic);
}

TEST_CASE("mode Synthetic ignores input") {
  AudioMixer m(9, AudioMode::Synthetic);
  auto in = sine(440, 0.3f, kAudioFrames);
  AudioFrame f = m.next(in, 1.5, kFrameDt);
  std::vector<float> ref(kAudioFrames * 2);
  SyntheticGenerator(9).fill(ref, 1.5);
  CHECK(f.synthetic);
  CHECK(std::equal(ref.begin(), ref.end(), f.stereo.begin()));
}

TEST_CASE("mode Off yields zeros") {
  AudioMixer m(9, AudioMode::Off);
  auto in = sine(440, 0.3f, kAudioFrames);
  AudioFrame f = m.next(in, 0.0, kFrameDt);
  CHECK(allZero(f.stereo));
  CHECK(f.level == 0.0f);
  CHECK(f.bass == 0.0f);
  CHECK(f.mid == 0.0f);
  CHECK(f.treble == 0.0f);
  CHECK_FALSE(f.synthetic);
}

TEST_CASE("bands") {
  auto run = [](double freq) {
    AudioMixer m(1, AudioMode::System);
    AudioFrame f;
    for (size_t i = 0; i < 30; ++i) {
      auto in = sine(freq, 0.5f, kAudioFrames, i * kAudioFrames);
      f = m.next(in, double(i) * kFrameDt, kFrameDt);
    }
    return f;
  };
  AudioFrame lo = run(60);
  CHECK(lo.bass > lo.mid);
  CHECK(lo.bass > lo.treble);
  CHECK(lo.level == Catch::Approx(0.5 / std::sqrt(2.0)).margin(0.01));

  AudioFrame hi = run(5000);
  CHECK(hi.treble > hi.bass);
  CHECK(hi.treble > hi.mid);
}
