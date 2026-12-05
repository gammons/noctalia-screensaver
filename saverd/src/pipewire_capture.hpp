#pragma once

#include <cstddef>
#include <memory>
#include <span>
#include <string>

// Captures the default sink's monitor (what the speakers play). The PipeWire
// stream exists only between start() and stop(); nothing is captured otherwise.
class PipeWireCapture {
public:
  // Initializes PipeWire and its loop thread but creates no stream.
  // Returns nullptr and sets err on failure.
  static std::unique_ptr<PipeWireCapture> create(std::string& err);
  ~PipeWireCapture();

  PipeWireCapture(const PipeWireCapture&) = delete;
  PipeWireCapture& operator=(const PipeWireCapture&) = delete;

  // Both idempotent; call from one controlling thread.
  void start();
  void stop(); // also discards buffered audio

  // Copies the most recent min(available, stereoOut.size() / 2) interleaved
  // stereo frames, oldest first, into the front of stereoOut. Returns the frame count.
  size_t latest(std::span<float> stereoOut);

private:
  struct Impl;
  explicit PipeWireCapture(std::unique_ptr<Impl> impl);

  std::unique_ptr<Impl> impl_;
};
