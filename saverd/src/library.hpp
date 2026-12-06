#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <unordered_set>

struct Library {
  std::unordered_set<std::string> favorites, hidden;
};

struct LibraryLoad {
  Library library;
  std::optional<std::string> error; // set => library is empty
};

// A missing file is an empty library without error.
LibraryLoad loadLibrary(const std::filesystem::path& path);
