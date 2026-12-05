#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstring>
#include <vector>

#include "frame_ring.hpp"

namespace {

using Clock = FrameRing::Clock;
using std::chrono::milliseconds;

// Stereo frames whose left channel is the frame index and right is its negative.
std::vector<float> ramp(int first, int count) {
  std::vector<float> v;
  for (int i = 0; i < count; ++i) {
    v.push_back(float(first + i));
    v.push_back(-float(first + i));
  }
  return v;
}

const Clock::time_point t0 = Clock::time_point{} + std::chrono::seconds(100);

} // namespace

TEST_CASE("frame ring returns nothing when empty", "[ring]") {
  FrameRing ring(8);
  std::vector<float> out(8, 7.f);
  CHECK(ring.latest(out, t0) == 0);
  CHECK(out[0] == 7.f);
}

TEST_CASE("frame ring returns fewer frames than requested when fewer are available", "[ring]") {
  FrameRing ring(8);
  auto in = ramp(1, 3);
  ring.push(in.data(), 3, t0);
  std::vector<float> out(10, 0.f);
  REQUIRE(ring.latest(out, t0) == 3);
  for (int i = 0; i < 3; ++i) {
    CHECK(out[2 * i] == float(1 + i));
    CHECK(out[2 * i + 1] == -float(1 + i));
  }
  CHECK(out[6] == 0.f); // untouched tail
}

TEST_CASE("frame ring returns only the most recent frames, oldest first", "[ring]") {
  FrameRing ring(8);
  auto in = ramp(0, 6);
  ring.push(in.data(), 6, t0);
  std::vector<float> out(4, 0.f); // two frames
  REQUIRE(ring.latest(out, t0) == 2);
  CHECK(out[0] == 4.f);
  CHECK(out[2] == 5.f);
}

TEST_CASE("frame ring wraps around", "[ring]") {
  FrameRing ring(8);
  auto a = ramp(0, 6);
  auto b = ramp(6, 5); // crosses the end of the storage
  ring.push(a.data(), 6, t0);
  ring.push(b.data(), 5, t0);
  std::vector<float> out(16, 0.f);
  REQUIRE(ring.latest(out, t0) == 8);
  for (int i = 0; i < 8; ++i) {
    CHECK(out[2 * i] == float(3 + i));
    CHECK(out[2 * i + 1] == -float(3 + i));
  }
}

TEST_CASE("frame ring push larger than capacity keeps the newest frames", "[ring]") {
  FrameRing ring(8);
  auto in = ramp(0, 20);
  ring.push(in.data(), 20, t0);
  std::vector<float> out(16, 0.f);
  REQUIRE(ring.latest(out, t0) == 8);
  CHECK(out[0] == 12.f);
  CHECK(out[14] == 19.f);

  auto more = ramp(20, 2);
  ring.push(more.data(), 2, t0);
  REQUIRE(ring.latest(out, t0) == 8);
  CHECK(out[0] == 14.f);
  CHECK(out[14] == 21.f);
}

TEST_CASE("frame ring accepts unaligned input", "[ring]") {
  FrameRing ring(8);
  auto in = ramp(1, 2);
  std::vector<unsigned char> raw(in.size() * sizeof(float) + 1);
  std::memcpy(raw.data() + 1, in.data(), in.size() * sizeof(float));
  ring.push(raw.data() + 1, 2, t0);
  std::vector<float> out(4, 0.f);
  REQUIRE(ring.latest(out, t0) == 2);
  CHECK(out[0] == 1.f);
  CHECK(out[2] == 2.f);
}

TEST_CASE("frame ring clear discards buffered audio", "[ring]") {
  FrameRing ring(8);
  auto in = ramp(0, 5);
  ring.push(in.data(), 5, t0);
  ring.clear();
  std::vector<float> out(16, 0.f);
  CHECK(ring.latest(out, t0) == 0);

  auto fresh = ramp(100, 1);
  ring.push(fresh.data(), 1, t0);
  REQUIRE(ring.latest(out, t0) == 1);
  CHECK(out[0] == 100.f);
}

TEST_CASE("frame ring reports nothing once audio is stale", "[ring]") {
  FrameRing ring(8, milliseconds(250));
  auto in = ramp(0, 4);
  ring.push(in.data(), 4, t0);
  std::vector<float> out(16, 0.f);
  CHECK(ring.latest(out, t0 + milliseconds(250)) == 4); // exactly at the limit is fresh
  CHECK(ring.latest(out, t0 + milliseconds(251)) == 0);

  ring.push(in.data(), 4, t0 + milliseconds(300)); // delivery resumes
  CHECK(ring.latest(out, t0 + milliseconds(310)) == 8);
}
