#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "options.hpp"

struct Item {
  enum class Kind { Milkdrop, Shader } kind;
  std::filesystem::path path;
  std::string key; // stable identity, see discover()
  std::string name() const; // filename without extension
};

struct Discovery {
  std::vector<Item> items;
  std::vector<std::string> warnings; // status codes: "no-presets", "no-projectm"
};

Discovery discover(const Options& o, bool projectMAvailable);

class Rotation {
public:
  Rotation(std::vector<Item> items, bool shuffle, uint32_t seed);

  bool empty() const;
  // Both throw std::logic_error when empty().
  const Item& current() const;
  const Item& advance();
  // Drops the current item for the rest of the run; returns the next item,
  // or nullptr when nothing is left.
  const Item* markFailedAndAdvance();

private:
  struct Pool {
    std::vector<Item> items;
    std::vector<Item> bag;
    std::size_t next = 0;
    std::optional<std::filesystem::path> last;
  };

  uint32_t nextRandom();
  Pool& poolFor(Item::Kind k) { return pools_[k == Item::Kind::Milkdrop ? 0 : 1]; }
  void select();
  Item takeFrom(Pool& p);

  std::array<Pool, 2> pools_;
  bool shuffle_;
  uint64_t state_;
  std::optional<Item> cur_;
};
