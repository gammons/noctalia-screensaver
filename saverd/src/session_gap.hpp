#pragma once

#include <chrono>
#include <optional>

// Tells a REQUEST that starts a new viewing session (the lock screen or preview
// came back after `gap` without any REQUEST) from one that continues streaming.
// The very first REQUEST never starts a session: the first item was just loaded.
class SessionGap {
public:
  using Clock = std::chrono::steady_clock;

  explicit SessionGap(Clock::duration gap) : gap_(gap) {}

  // Whether a REQUEST arriving at `now` would start a new session.
  bool gapElapsed(Clock::time_point now) const { return last_ && now - *last_ >= gap_; }

  // Records a REQUEST; true when it starts a new session.
  bool onRequest(Clock::time_point now) {
    const bool fresh = gapElapsed(now);
    last_ = now;
    return fresh;
  }

private:
  Clock::duration gap_;
  std::optional<Clock::time_point> last_;
};
