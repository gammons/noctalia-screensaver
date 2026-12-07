#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_set>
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
  // current(), advance() and advanceFresh() throw std::logic_error when empty().
  const Item& current() const;
  const Item& advance();
  // Drops the current item for the rest of the run; returns the next item,
  // or nullptr when nothing is left.
  const Item* markFailedAndAdvance();
  // Replaces the item set; items that failed earlier in this run stay excluded.
  // The shuffle RNG is kept and each ordered pool keeps its position. When the
  // current item is still present it stays current; otherwise a new one is
  // selected (in ordered mode the item after the removed one). Returns true when
  // the current item changed or vanished (including when the rotation was empty).
  bool setItems(std::vector<Item> items);
  // Browser-style navigation. previous() steps back to the most recent history
  // entry (last 20 shown items) still in the pool, and parks the item it leaves on
  // a forward stack (also 20). advance() first replays that forward stack and only
  // draws a new item when it yields nothing; drawing a new item clears it.
  // Entries that are no longer in the pool, have failed, or equal the current
  // item are skipped. previous() returns nullptr, leaving the current item
  // unchanged, when no entry qualifies.
  const Item* previous();
  // Like advance(), but ignores the forward stack: always draws a new item (used
  // when a new session starts, so it never replays what previous() stepped over).
  const Item& advanceFresh();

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
  void drawNew();
  void pushHistory();
  Item takeFrom(Pool& p);
  void load(std::vector<Item> items);
  const Item* find(const std::string& key) const;

  static constexpr std::size_t kHistoryMax = 20;

  std::array<Pool, 2> pools_;
  bool shuffle_;
  uint64_t state_;
  std::optional<Item> cur_;
  std::deque<Item> history_, forward_;
  std::unordered_set<std::string> failedKeys_;
};
