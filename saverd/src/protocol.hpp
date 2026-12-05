#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace proto {

enum class ClientMsg : uint32_t { Hello = 1, Request = 2 };

struct Decoded {
  ClientMsg type;
  uint32_t arg; // version for Hello, 0 for Request
};

// nullopt on wrong length, unknown type, or Request with a non-zero argument.
std::optional<Decoded> decode(std::span<const uint8_t> bytes);

std::array<uint8_t, 16> encodeBuffer(uint32_t id, uint32_t w, uint32_t h);
std::array<uint8_t, 8> encodeFrame(uint32_t id);

} // namespace proto
