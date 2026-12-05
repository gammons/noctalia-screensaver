// Manual probe (not run by ctest): captures the default sink monitor for 5 s
// and prints the RMS of the latest audio every 250 ms.
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

#include "audio.hpp"
#include "pipewire_capture.hpp"

int main() {
  std::string err;
  auto capture = PipeWireCapture::create(err);
  if (!capture) {
    std::fprintf(stderr, "create failed: %s\n", err.c_str());
    return 1;
  }
  if (!capture->start()) {
    std::fprintf(stderr, "PipeWire unavailable: could not start the capture stream\n");
    return 1;
  }

  std::array<float, kAudioFrames * 2> buf{};
  for (int i = 0; i < 20; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    const size_t frames = capture->latest(buf);
    double sum = 0;
    for (size_t j = 0; j < frames * 2; ++j)
      sum += double(buf[j]) * buf[j];
    const double rms = frames ? std::sqrt(sum / double(frames * 2)) : 0.0;
    std::printf("t=%4.2fs frames=%zu rms=%.5f\n", (i + 1) * 0.25, frames, rms);
    std::fflush(stdout);
  }
  capture->stop();
  return 0;
}
