#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>

// Decides when the PipeWire monitor stream may exist: only while at least one
// client is connected AND a REQUEST arrived within the last `idle`. Noctalia keeps
// its connection open while the screen is off but stops sending REQUESTs, so the
// stream (and its CPU wakeups) goes away then and returns with the first REQUEST.
class CaptureGate {
public:
  using Clock = std::chrono::steady_clock;

  explicit CaptureGate(Clock::duration idle) : idle_(idle) {}

  // `requests` is StreamServer::requestCount(). Returns whether capture should run.
  bool update(size_t clients, uint64_t requests, Clock::time_point now) {
    const bool fresh = requests != seenRequests_;
    seenRequests_ = requests;
    if (clients == 0) {
      active_ = false;
    } else if (fresh) {
      active_ = true;
      lastRequest_ = now;
    } else if (active_ && now - lastRequest_ >= idle_) {
      active_ = false;
    }
    return active_;
  }

  // How long until update() would stop capture; nullopt when it is already stopped.
  std::optional<Clock::duration> timeUntilStop(Clock::time_point now) const {
    if (!active_) return std::nullopt;
    return std::max(Clock::duration::zero(), lastRequest_ + idle_ - now);
  }

private:
  Clock::duration idle_;
  uint64_t seenRequests_ = 0;
  bool active_ = false;
  Clock::time_point lastRequest_{};
};
