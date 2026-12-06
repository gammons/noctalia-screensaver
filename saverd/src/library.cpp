#include "library.hpp"

#include <fstream>
#include <iterator>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

namespace fs = std::filesystem;

namespace {

LibraryLoad failure(std::string msg) {
  LibraryLoad r;
  r.error = std::move(msg);
  return r;
}

// Returns an error message, or nullopt on success.
std::optional<std::string> readList(const nlohmann::json& root, const char* name,
                                    std::unordered_set<std::string>& out) {
  auto it = root.find(name);
  if (it == root.end()) return std::nullopt;
  if (!it->is_array()) return std::string(name) + " is not an array";
  std::size_t i = 0;
  for (const auto& v : *it) {
    if (!v.is_string()) return std::string(name) + "[" + std::to_string(i) + "] is not a string";
    out.insert(v.get<std::string>());
    ++i;
  }
  return std::nullopt;
}

} // namespace

LibraryLoad loadLibrary(const fs::path& path) {
  std::error_code ec;
  if (!fs::exists(path, ec)) return {};

  std::ifstream in(path, std::ios::binary);
  if (!in) return failure("cannot read library file");
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

  const nlohmann::json root = nlohmann::json::parse(text, nullptr, /*allow_exceptions=*/false);
  if (root.is_discarded()) {
    // Re-parse with exceptions on only to learn the byte position for the message.
    try {
      [[maybe_unused]] auto ignored = nlohmann::json::parse(text);
    } catch (const nlohmann::json::parse_error& e) {
      return failure("invalid JSON at byte " + std::to_string(e.byte));
    } catch (...) {
    }
    return failure("invalid JSON");
  }
  if (!root.is_object()) return failure("top level is not an object");

  auto ver = root.find("version");
  if (ver == root.end() || !ver->is_number_integer() || ver->get<long long>() != 1)
    return failure("version must be 1");

  LibraryLoad r;
  if (auto err = readList(root, "favorites", r.library.favorites)) return failure(*err);
  if (auto err = readList(root, "hidden", r.library.hidden)) return failure(*err);
  return r;
}

PlayPool buildPool(const std::vector<Item>& discovered, const Library& lib, PlayMode play) {
  PlayPool pool;
  for (const auto& item : discovered)
    if (!lib.hidden.contains(item.key)) pool.items.push_back(item);
  if (play != PlayMode::Favorites) return pool;

  std::vector<Item> favorites;
  for (const auto& item : pool.items)
    if (lib.favorites.contains(item.key)) favorites.push_back(item);
  if (favorites.empty()) {
    if (!pool.items.empty()) pool.warnings.push_back("no-favorites");
  } else
    pool.items = std::move(favorites);
  return pool;
}
