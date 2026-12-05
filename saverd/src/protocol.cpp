#include "protocol.hpp"

namespace proto {
namespace {

uint32_t readLe(const uint8_t* p) {
  return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

void writeLe(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v);
  p[1] = uint8_t(v >> 8);
  p[2] = uint8_t(v >> 16);
  p[3] = uint8_t(v >> 24);
}

} // namespace

std::optional<Decoded> decode(std::span<const uint8_t> bytes) {
  if (bytes.size() != 8) return std::nullopt;
  const uint32_t type = readLe(bytes.data());
  const uint32_t arg = readLe(bytes.data() + 4);
  if (type == uint32_t(ClientMsg::Hello)) return Decoded{ClientMsg::Hello, arg};
  if (type == uint32_t(ClientMsg::Request) && arg == 0) return Decoded{ClientMsg::Request, 0};
  return std::nullopt;
}

std::array<uint8_t, 16> encodeBuffer(uint32_t id, uint32_t w, uint32_t h) {
  std::array<uint8_t, 16> out{};
  writeLe(out.data(), 1);
  writeLe(out.data() + 4, id);
  writeLe(out.data() + 8, w);
  writeLe(out.data() + 12, h);
  return out;
}

std::array<uint8_t, 8> encodeFrame(uint32_t id) {
  std::array<uint8_t, 8> out{};
  writeLe(out.data(), 2);
  writeLe(out.data() + 4, id);
  return out;
}

} // namespace proto
