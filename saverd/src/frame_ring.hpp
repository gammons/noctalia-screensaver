#pragma once

#include <chrono>
#include <cstddef>
#include <mutex>
#include <span>
#include <vector>

// Thread-safe ring of interleaved stereo float frames. Time is injected so the
// staleness rule is testable.
class FrameRing {
public:
  using Clock = std::chrono::steady_clock;

  explicit FrameRing(size_t capacityFrames,
                     Clock::duration staleAfter = std::chrono::milliseconds(250));

  // `data` points at `frames` interleaved stereo float frames (alignment not required).
  // Input beyond the capacity keeps only the newest frames.
  void push(const void* data, size_t frames, Clock::time_point now);

  // Copies the most recent min(available, out.size() / 2) frames, oldest first, into the
  // front of `out`. Returns 0 when empty or when nothing was pushed for more than staleAfter.
  size_t latest(std::span<float> out, Clock::time_point now) const;

  void clear();

private:
  static constexpr size_t kChannels = 2;

  size_t capacity_;
  Clock::duration staleAfter_;
  mutable std::mutex mutex_;
  std::vector<float> data_;
  size_t writeFrame_ = 0;
  size_t filled_ = 0;
  Clock::time_point lastPush_{};
};
