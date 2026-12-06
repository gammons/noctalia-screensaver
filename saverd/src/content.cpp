#include "content.hpp"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <utility>

namespace fs = std::filesystem;

namespace {

std::string lowerExt(const fs::path& p) {
  std::string e = p.extension().string();
  std::transform(e.begin(), e.end(), e.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return e;
}

// The last depth+1 components of an iterated path: its position below the scanned
// root, independent of how the root was spelled (trailing slash, "..", symlink).
std::string relativeKey(const fs::path& p, int depth) {
  std::vector<fs::path> parts(p.begin(), p.end());
  fs::path rel;
  for (std::size_t i = parts.size() - static_cast<std::size_t>(depth) - 1; i < parts.size(); ++i)
    rel /= parts[i];
  return rel.generic_string();
}

void scan(const std::string& dir, const std::string& ext, Item::Kind kind,
          const std::string& keyPrefix, std::vector<Item>& out) {
  if (dir.empty()) return;
  std::error_code ec;
  fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
  if (ec) return;
  const fs::recursive_directory_iterator end;
  while (it != end) {
    std::error_code entryEc;
    if (it->is_regular_file(entryEc) && !entryEc && lowerExt(it->path()) == ext)
      out.push_back({kind, it->path(), keyPrefix + relativeKey(it->path(), it.depth())});
    it.increment(ec);
    if (ec) break;
  }
}

void sortUnique(std::vector<Item>& v) {
  std::sort(v.begin(), v.end(), [](const Item& a, const Item& b) { return a.path < b.path; });
  v.erase(std::unique(v.begin(), v.end(),
                      [](const Item& a, const Item& b) { return a.path == b.path; }),
          v.end());
}

} // namespace

std::string Item::name() const { return path.stem().string(); }

Discovery discover(const Options& o, bool projectMAvailable) {
  Discovery d;

  if (!o.only.empty()) {
    fs::path p(o.only);
    const std::string ext = lowerExt(p);
    if (ext == ".milk")
      d.items.push_back({Item::Kind::Milkdrop, p, "milkdrop:" + p.filename().generic_string()});
    else if (ext == ".glsl")
      d.items.push_back({Item::Kind::Shader, p, "shader:only/" + p.filename().generic_string()});
    return d;
  }

  const bool wantMilk = o.mode != Mode::Shaders;
  bool wantShaders = o.mode != Mode::Milkdrop;

  std::vector<Item> milk;
  if (wantMilk) {
    if (!projectMAvailable) {
      d.warnings.push_back("no-projectm");
    } else {
      scan(o.presetDir, ".milk", Item::Kind::Milkdrop, "milkdrop:", milk);
      sortUnique(milk);
      if (milk.empty()) d.warnings.push_back("no-presets");
    }
  }
  if (milk.empty()) wantShaders = true;

  std::vector<Item> shaders;
  if (wantShaders) {
    scan(o.bundledShaderDir, ".glsl", Item::Kind::Shader, "shader:bundled/", shaders);
    scan(o.shaderDir, ".glsl", Item::Kind::Shader, "shader:user/", shaders);
    sortUnique(shaders);
  }

  d.items = std::move(milk);
  d.items.insert(d.items.end(), shaders.begin(), shaders.end());
  return d;
}

Rotation::Rotation(std::vector<Item> items, bool shuffle, uint32_t seed)
    : shuffle_(shuffle), state_(seed) {
  load(std::move(items));
  if (!empty()) select();
}

void Rotation::load(std::vector<Item> items) {
  for (auto& p : pools_) p = Pool{};
  for (auto& it : items) poolFor(it.kind).items.push_back(std::move(it));
  for (auto& p : pools_) {
    std::stable_sort(p.items.begin(), p.items.end(),
                     [](const Item& a, const Item& b) { return a.path < b.path; });
  }
}

const Item* Rotation::find(const std::string& key) const {
  for (const auto& p : pools_)
    for (const auto& i : p.items)
      if (i.key == key) return &i;
  return nullptr;
}

bool Rotation::setItems(std::vector<Item> items) {
  const bool hadCurrent = cur_.has_value();
  const std::string curKey = hadCurrent ? cur_->key : std::string();
  load(std::move(items));
  if (empty()) {
    cur_.reset();
    return hadCurrent;
  }
  if (hadCurrent) {
    if (const Item* still = find(curKey)) {
      cur_ = *still;
      Pool& p = poolFor(cur_->kind);
      p.last = cur_->path;
      auto it = std::find_if(p.items.begin(), p.items.end(),
                             [&](const Item& i) { return i.key == curKey; });
      p.next = (static_cast<std::size_t>(it - p.items.begin()) + 1) % p.items.size();
      return false;
    }
  }
  select();
  return true;
}

const Item* Rotation::previous() {
  while (!history_.empty()) {
    const Item* found = find(history_.back().key);
    history_.pop_back();
    if (found) {
      cur_ = *found;
      return &*cur_;
    }
  }
  return nullptr;
}

// splitmix64, truncated to 32 bits.
uint32_t Rotation::nextRandom() {
  state_ += 0x9E3779B97F4A7C15ULL;
  uint64_t z = state_;
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
  z ^= z >> 31;
  return static_cast<uint32_t>(z >> 32);
}

bool Rotation::empty() const { return pools_[0].items.empty() && pools_[1].items.empty(); }

const Item& Rotation::current() const {
  if (!cur_) throw std::logic_error("Rotation::current on empty rotation");
  return *cur_;
}

const Item& Rotation::advance() {
  if (empty()) throw std::logic_error("Rotation::advance on empty rotation");
  if (cur_) {
    history_.push_back(*cur_);
    if (history_.size() > kHistoryMax) history_.pop_front();
  }
  select();
  return *cur_;
}

const Item* Rotation::markFailedAndAdvance() {
  if (!cur_) return nullptr;
  Pool& p = poolFor(cur_->kind);
  const fs::path failed = cur_->path;
  auto it = std::find_if(p.items.begin(), p.items.end(),
                         [&](const Item& i) { return i.path == failed; });
  if (it != p.items.end()) {
    const std::size_t idx = static_cast<std::size_t>(it - p.items.begin());
    p.items.erase(it);
    p.next = p.items.empty() ? 0 : idx % p.items.size();
  }
  p.bag.erase(std::remove_if(p.bag.begin(), p.bag.end(),
                             [&](const Item& i) { return i.path == failed; }),
              p.bag.end());
  cur_.reset();
  if (empty()) return nullptr;
  select();
  return &*cur_;
}

void Rotation::select() {
  Pool& milk = pools_[0];
  Pool& shader = pools_[1];
  Pool* chosen;
  if (milk.items.empty())
    chosen = &shader;
  else if (shader.items.empty())
    chosen = &milk;
  else
    chosen = (static_cast<uint64_t>(nextRandom()) * 3 >> 32) == 0 ? &shader : &milk;
  cur_ = takeFrom(*chosen);
}

Item Rotation::takeFrom(Pool& p) {
  if (!shuffle_) {
    Item item = p.items[p.next];
    p.next = (p.next + 1) % p.items.size();
    return item;
  }
  if (p.bag.empty()) {
    p.bag = p.items;
    for (std::size_t i = p.bag.size(); i > 1; --i) {
      const std::size_t j = static_cast<std::size_t>((static_cast<uint64_t>(nextRandom()) * i) >> 32);
      std::swap(p.bag[i - 1], p.bag[j]);
    }
    // Items are taken from the back; never open a refilled bag with the last shown item.
    if (p.last && p.bag.size() > 1 && p.bag.back().path == *p.last) {
      for (std::size_t i = 0; i + 1 < p.bag.size(); ++i) {
        if (p.bag[i].path != *p.last) {
          std::swap(p.bag[i], p.bag.back());
          break;
        }
      }
    }
  }
  Item item = std::move(p.bag.back());
  p.bag.pop_back();
  p.last = item.path;
  return item;
}
