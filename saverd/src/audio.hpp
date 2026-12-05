#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "options.hpp"

constexpr int kSampleRate = 48000;
constexpr size_t kAudioFrames = 512; // stereo frames per render

struct AudioFrame {
  std::array<float, kAudioFrames * 2> stereo{};
  float bass = 0, mid = 0, treble = 0, level = 0;
  bool synthetic = false;
};

class SilenceDetector {
public:
  explicit SilenceDetector(float thresholdRms = 0.001f, double holdSeconds = 2.0);
  // true = silent for at least holdSeconds
  bool update(std::span<const float> stereo, double dtSeconds);

private:
  float threshold_;
  double hold_;
  double silentFor_ = 0;
};

// Pink noise plus a decaying 55 Hz pulse on every beat. Two generators with the
// same seed given the same sequence of fill() calls produce identical output.
class SyntheticGenerator {
public:
  explicit SyntheticGenerator(uint32_t seed, float bpm = 100.f);
  void fill(std::span<float> stereo, double tSeconds);

private:
  struct Channel {
    uint32_t rng;
    double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
  };
  float pink(Channel& c);

  std::array<Channel, 2> ch_;
  double beatPeriod_;
};

class AudioMixer {
public:
  AudioMixer(uint32_t seed, AudioMode mode, double crossfadeSeconds = 1.5);
  AudioFrame next(std::span<const float> realStereo, double tSeconds, double dtSeconds);

private:
  AudioMode mode_;
  double crossfade_;
  SilenceDetector detector_;
  SyntheticGenerator synth_;
  double weight_ = 0; // synthetic weight 0..1
  double lpBass_ = 0, lpMid_ = 0;
};
