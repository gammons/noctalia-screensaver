#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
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
  // Replaces the item set. The shuffle RNG is kept. Returns true when the current
  // item changed or vanished (including when the rotation was empty before).
  bool setItems(std::vector<Item> items);
  // Steps back to the most recent shown item that is still in the pool; nullptr
  // (current unchanged) when there is none. Does not add to the history.
  const Item* previous();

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
  void load(std::vector<Item> items);
  const Item* find(const std::string& key) const;

  static constexpr std::size_t kHistoryMax = 20;

  std::array<Pool, 2> pools_;
  bool shuffle_;
  uint64_t state_;
  std::optional<Item> cur_;
  std::deque<Item> history_;
};
