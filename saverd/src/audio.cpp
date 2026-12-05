#include "audio.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace {

constexpr double kTwoPi = 2.0 * std::numbers::pi;
constexpr double kNoiseGain = 0.0365; // ~ -24 dBFS RMS
constexpr double kPulseAmp = 0.3;
constexpr double kPulseDecay = 0.12; // seconds
constexpr double kPulseHz = 55.0;
constexpr float kPeak = 0.5f;

double rmsOf(std::span<const float> v) {
  if (v.empty())
    return 0.0;
  double acc = 0;
  for (float s : v)
    acc += double(s) * s;
  return std::sqrt(acc / double(v.size()));
}

double onePoleCoeff(double hz) { return 1.0 - std::exp(-kTwoPi * hz / kSampleRate); }

uint32_t xorshift32(uint32_t& s) {
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return s;
}

} // namespace

SilenceDetector::SilenceDetector(float thresholdRms, double holdSeconds)
    : threshold_(thresholdRms), hold_(holdSeconds) {}

bool SilenceDetector::update(std::span<const float> stereo, double dtSeconds) {
  if (rmsOf(stereo) >= threshold_) {
    silentFor_ = 0;
    return false;
  }
  silentFor_ += dtSeconds;
  return silentFor_ >= hold_ - 1e-9;
}

SyntheticGenerator::SyntheticGenerator(uint32_t seed, float bpm) : beatPeriod_(60.0 / bpm) {
  uint32_t base = seed * 2654435761u + 0x9e3779b9u;
  for (size_t i = 0; i < ch_.size(); ++i) {
    uint32_t s = base ^ (uint32_t(i + 1) * 0x85ebca6bu);
    if (s == 0)
      s = 0x1234567u;
    for (int k = 0; k < 8; ++k)
      xorshift32(s);
    ch_[i].rng = s;
  }
}

// Paul Kellet's refined pink noise filter.
float SyntheticGenerator::pink(Channel& c) {
  double w = double(xorshift32(c.rng)) / 2147483648.0 - 1.0;
  c.b0 = 0.99886 * c.b0 + w * 0.0555179;
  c.b1 = 0.99332 * c.b1 + w * 0.0750759;
  c.b2 = 0.96900 * c.b2 + w * 0.1538520;
  c.b3 = 0.86650 * c.b3 + w * 0.3104856;
  c.b4 = 0.55000 * c.b4 + w * 0.5329522;
  c.b5 = -0.7616 * c.b5 - w * 0.0168980;
  double out = c.b0 + c.b1 + c.b2 + c.b3 + c.b4 + c.b5 + c.b6 + w * 0.5362;
  c.b6 = w * 0.115926;
  return float(out * kNoiseGain);
}

void SyntheticGenerator::fill(std::span<float> stereo, double tSeconds) {
  const size_t frames = stereo.size() / 2;
  for (size_t i = 0; i < frames; ++i) {
    double ts = tSeconds + double(i) / kSampleRate;
    double phase = std::fmod(ts, beatPeriod_);
    if (phase < 0)
      phase += beatPeriod_;
    float pulse = float(kPulseAmp * std::exp(-phase / kPulseDecay) * std::sin(kTwoPi * kPulseHz * phase));
    for (size_t c = 0; c < 2; ++c)
      stereo[2 * i + c] = std::clamp(pink(ch_[c]) + pulse, -kPeak, kPeak);
  }
}

AudioMixer::AudioMixer(uint32_t seed, AudioMode mode, double crossfadeSeconds)
    : mode_(mode), crossfade_(crossfadeSeconds), synth_(seed) {}

AudioFrame AudioMixer::next(std::span<const float> realStereo, double tSeconds, double dtSeconds) {
  AudioFrame f;
  if (mode_ == AudioMode::Off)
    return f;

  std::array<float, kAudioFrames * 2> synth{};
  synth_.fill(synth, tSeconds);

  if (mode_ == AudioMode::Synthetic) {
    weight_ = 1.0;
    f.stereo = synth;
  } else {
    // most recent kAudioFrames frames, right-aligned, zero-filled in front
    std::array<float, kAudioFrames * 2> real{};
    auto even = realStereo.first(realStereo.size() & ~size_t(1));
    size_t frames = std::min(even.size() / 2, kAudioFrames);
    std::copy(even.end() - std::ptrdiff_t(frames * 2), even.end(), real.end() - std::ptrdiff_t(frames * 2));

    bool silent = detector_.update(even, dtSeconds);
    double target = silent ? 1.0 : 0.0;
    double step = crossfade_ > 0 ? std::max(dtSeconds, 0.0) / crossfade_ : 1.0;
    if (weight_ < target)
      weight_ = std::min(target, weight_ + step);
    else if (weight_ > target)
      weight_ = std::max(target, weight_ - step);
    if (std::abs(weight_ - target) < 1e-6)
      weight_ = target;

    if (weight_ <= 0.0)
      f.stereo = real;
    else if (weight_ >= 1.0)
      f.stereo = synth;
    else
      for (size_t i = 0; i < f.stereo.size(); ++i)
        f.stereo[i] = float(real[i] * (1.0 - weight_) + synth[i] * weight_);
  }
  f.synthetic = weight_ >= 0.5;

  const double aBass = onePoleCoeff(150.0), aMid = onePoleCoeff(2000.0);
  double eBass = 0, eMid = 0, eTreble = 0;
  for (size_t i = 0; i < kAudioFrames; ++i) {
    double x = 0.5 * (double(f.stereo[2 * i]) + double(f.stereo[2 * i + 1]));
    lpBass_ += aBass * (x - lpBass_);
    lpMid_ += aMid * (x - lpMid_);
    double mid = lpMid_ - lpBass_;
    double treble = x - lpMid_;
    eBass += lpBass_ * lpBass_;
    eMid += mid * mid;
    eTreble += treble * treble;
  }
  f.bass = float(std::sqrt(eBass / kAudioFrames));
  f.mid = float(std::sqrt(eMid / kAudioFrames));
  f.treble = float(std::sqrt(eTreble / kAudioFrames));
  f.level = float(rmsOf(f.stereo));
  return f;
}
