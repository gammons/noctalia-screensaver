#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

#include "content.hpp"
#include "options.hpp"

struct Library {
  std::unordered_set<std::string> favorites, hidden;
};

struct LibraryLoad {
  Library library;
  std::optional<std::string> error; // set => library is empty
};

// A missing file is an empty library without error.
LibraryLoad loadLibrary(const std::filesystem::path& path);

struct PlayPool {
  std::vector<Item> items;
  std::vector<std::string> warnings; // status codes: "no-favorites"
};

// Hidden items are always dropped (hidden wins over favorite). In favorites mode
// an empty favorites set falls back to everything not hidden, with a warning.
// Keeps the order of `discovered`.
PlayPool buildPool(const std::vector<Item>& discovered, const Library& lib, PlayMode play);
