#include <chrono>

#include <catch2/catch_test_macros.hpp>

#include "capture_gate.hpp"

using namespace std::chrono_literals;
using Clock = CaptureGate::Clock;

namespace {
const Clock::time_point t0{};
}

TEST_CASE("capture gate stays off until a REQUEST arrives", "[capture]") {
  CaptureGate gate(2s);
  CHECK_FALSE(gate.update(0, 0, t0));
  CHECK_FALSE(gate.update(1, 0, t0 + 1s)); // connected (HELLO only), nothing requested
  CHECK_FALSE(gate.timeUntilStop(t0 + 1s).has_value());
  CHECK(gate.update(1, 1, t0 + 2s));
}

TEST_CASE("capture gate stops two seconds after the last REQUEST", "[capture]") {
  CaptureGate gate(2s);
  REQUIRE(gate.update(1, 1, t0));
  CHECK(gate.update(1, 5, t0 + 1s)); // still streaming
  CHECK(gate.update(1, 5, t0 + 2900ms)); // 1.9 s since the last REQUEST
  CHECK(gate.timeUntilStop(t0 + 2900ms).value() == 100ms);
  CHECK_FALSE(gate.update(1, 5, t0 + 3s)); // screen off: connected, no REQUESTs
  CHECK_FALSE(gate.timeUntilStop(t0 + 3s).has_value()); // nothing left to wake up for
  CHECK_FALSE(gate.update(1, 5, t0 + 60s));
}

TEST_CASE("capture gate restarts on the first REQUEST after a stop", "[capture]") {
  CaptureGate gate(2s);
  REQUIRE(gate.update(1, 1, t0));
  REQUIRE_FALSE(gate.update(1, 1, t0 + 10s));
  CHECK(gate.update(1, 2, t0 + 3600s)); // screen back on
  CHECK(gate.update(1, 40, t0 + 3601s));
}

TEST_CASE("capture gate never runs without clients", "[capture]") {
  CaptureGate gate(2s);
  REQUIRE(gate.update(1, 1, t0));
  CHECK_FALSE(gate.update(0, 1, t0 + 100ms)); // client left right after a REQUEST
  CHECK_FALSE(gate.timeUntilStop(t0 + 100ms).has_value());
  // A client that reconnects must send a new REQUEST before capture resumes.
  CHECK_FALSE(gate.update(1, 1, t0 + 200ms));
  CHECK(gate.update(1, 2, t0 + 300ms));
}

TEST_CASE("capture gate reports the time left while running", "[capture]") {
  CaptureGate gate(2s);
  REQUIRE(gate.update(2, 3, t0));
  CHECK(gate.timeUntilStop(t0).value() == 2s);
  CHECK(gate.timeUntilStop(t0 + 500ms).value() == 1500ms);
}
