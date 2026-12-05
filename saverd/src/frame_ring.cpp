#include "frame_ring.hpp"

#include <algorithm>
#include <cstring>

FrameRing::FrameRing(size_t capacityFrames, Clock::duration staleAfter)
    : capacity_(capacityFrames), staleAfter_(staleAfter), data_(capacityFrames * kChannels, 0.f) {}

void FrameRing::push(const void* data, size_t frames, Clock::time_point now) {
  if (frames == 0 || capacity_ == 0)
    return;
  auto src = static_cast<const std::byte*>(data);
  if (frames > capacity_) {
    src += (frames - capacity_) * kChannels * sizeof(float);
    frames = capacity_;
  }
  std::lock_guard lock(mutex_);
  const size_t first = std::min(frames, capacity_ - writeFrame_);
  std::memcpy(data_.data() + writeFrame_ * kChannels, src, first * kChannels * sizeof(float));
  std::memcpy(data_.data(), src + first * kChannels * sizeof(float),
              (frames - first) * kChannels * sizeof(float));
  writeFrame_ = (writeFrame_ + frames) % capacity_;
  filled_ = std::min(capacity_, filled_ + frames);
  lastPush_ = now;
}

size_t FrameRing::latest(std::span<float> out, Clock::time_point now) const {
  std::lock_guard lock(mutex_);
  if (filled_ == 0 || now - lastPush_ > staleAfter_)
    return 0;
  const size_t n = std::min(filled_, out.size() / kChannels);
  const size_t start = (writeFrame_ + capacity_ - n) % capacity_;
  const size_t first = std::min(n, capacity_ - start);
  std::copy_n(data_.begin() + start * kChannels, first * kChannels, out.begin());
  std::copy_n(data_.begin(), (n - first) * kChannels, out.begin() + first * kChannels);
  return n;
}

void FrameRing::clear() {
  std::lock_guard lock(mutex_);
  writeFrame_ = 0;
  filled_ = 0;
}
