#include <chrono>

#include <catch2/catch_test_macros.hpp>

#include "session_gap.hpp"

using namespace std::chrono_literals;
using Clock = SessionGap::Clock;

namespace {
const Clock::time_point t0{};
SessionGap makeGap() { return SessionGap(10s); }
} // namespace

TEST_CASE("the first REQUEST is not a new session", "[session]") {
  auto gap = makeGap();
  CHECK_FALSE(gap.gapElapsed(t0 + 1h));
  CHECK_FALSE(gap.onRequest(t0 + 1h));
}

TEST_CASE("a REQUEST 9 s after the previous one is not a new session", "[session]") {
  auto gap = makeGap();
  gap.onRequest(t0);
  CHECK_FALSE(gap.onRequest(t0 + 9s));
}

TEST_CASE("a REQUEST 10 s after the previous one is a new session", "[session]") {
  auto gap = makeGap();
  gap.onRequest(t0);
  CHECK(gap.onRequest(t0 + 10s));
}

TEST_CASE("a REQUEST 11 s after the previous one is a new session", "[session]") {
  auto gap = makeGap();
  gap.onRequest(t0);
  CHECK(gap.onRequest(t0 + 11s));
}

TEST_CASE("REQUESTs a few ms apart are one session", "[session]") {
  auto gap = makeGap();
  gap.onRequest(t0);
  CHECK_FALSE(gap.onRequest(t0 + 16ms));
  CHECK_FALSE(gap.onRequest(t0 + 33ms));
}

TEST_CASE("the REQUEST right after a new-session REQUEST is not another one", "[session]") {
  auto gap = makeGap();
  gap.onRequest(t0);
  REQUIRE(gap.onRequest(t0 + 20s));
  CHECK_FALSE(gap.onRequest(t0 + 20s + 16ms));
}

TEST_CASE("gapElapsed looks ahead without consuming the gap", "[session]") {
  auto gap = makeGap();
  gap.onRequest(t0);
  CHECK_FALSE(gap.gapElapsed(t0 + 9s));
  CHECK(gap.gapElapsed(t0 + 10s));
  CHECK(gap.gapElapsed(t0 + 10s)); // unchanged until a REQUEST is recorded
  CHECK(gap.onRequest(t0 + 10s));
}
