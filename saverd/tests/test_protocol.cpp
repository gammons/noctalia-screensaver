#include <catch2/catch_test_macros.hpp>

#include "protocol.hpp"

#include <vector>

using proto::ClientMsg;

namespace {
std::vector<uint8_t> words(std::initializer_list<uint32_t> ws) {
  std::vector<uint8_t> out;
  for (uint32_t w : ws)
    for (int i = 0; i < 4; ++i) out.push_back(uint8_t(w >> (8 * i)));
  return out;
}
} // namespace

TEST_CASE("decode accepts HELLO and REQUEST") {
  auto hello = proto::decode(words({1, 1}));
  REQUIRE(hello.has_value());
  CHECK(hello->type == ClientMsg::Hello);
  CHECK(hello->arg == 1);

  auto req = proto::decode(words({2, 0}));
  REQUIRE(req.has_value());
  CHECK(req->type == ClientMsg::Request);
  CHECK(req->arg == 0);
}

TEST_CASE("decode rejects malformed messages") {
  CHECK_FALSE(proto::decode(std::vector<uint8_t>(7, 0)));
  CHECK_FALSE(proto::decode(std::vector<uint8_t>(12, 0)));
  CHECK_FALSE(proto::decode({}));
  CHECK_FALSE(proto::decode(words({3, 0})));
  CHECK_FALSE(proto::decode(words({2, 5})));
}

TEST_CASE("encodeBuffer and encodeFrame are little-endian") {
  auto buf = proto::encodeBuffer(1, 1920, 1080);
  CHECK(std::vector<uint8_t>(buf.begin(), buf.end()) == words({1, 1, 1920, 1080}));
  const uint8_t expected[16] = {1, 0, 0, 0, 1, 0, 0, 0, 0x80, 0x07, 0, 0, 0x38, 0x04, 0, 0};
  CHECK(std::vector<uint8_t>(buf.begin(), buf.end()) ==
        std::vector<uint8_t>(expected, expected + 16));

  auto frame = proto::encodeFrame(0);
  CHECK(std::vector<uint8_t>(frame.begin(), frame.end()) == words({2, 0}));
}
