#include <catch2/catch_test_macros.hpp>

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "content.hpp"

namespace fs = std::filesystem;

namespace {

struct Fixture {
  fs::path root;

  Fixture() {
    static std::atomic<int> counter{0};
    root = fs::temp_directory_path() /
           ("saverd-content-" + std::to_string(::getpid()) + "-" + std::to_string(counter++));
    fs::remove_all(root);
    fs::create_directories(root);
  }
  ~Fixture() {
    std::error_code ec;
    restorePerms(root);
    fs::remove_all(root, ec);
  }
  Fixture(const Fixture&) = delete;
  Fixture& operator=(const Fixture&) = delete;

  static void restorePerms(const fs::path& p) {
    std::error_code ec;
    fs::permissions(p, fs::perms::owner_all, fs::perm_options::add, ec);
    fs::recursive_directory_iterator it(p, fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
      std::error_code e2;
      if (it->is_directory(e2) && !it->is_symlink(e2))
        fs::permissions(it->path(), fs::perms::owner_all, fs::perm_options::add, e2);
    }
  }

  fs::path touch(const std::string& rel) const {
    fs::path p = root / rel;
    fs::create_directories(p.parent_path());
    std::ofstream(p) << "x";
    return p;
  }
};

Options baseOptions(const Fixture& f, Mode mode) {
  Options o;
  o.mode = mode;
  o.presetDir = (f.root / "presets").string();
  o.shaderDir = (f.root / "user").string();
  o.bundledShaderDir = (f.root / "bundled").string();
  return o;
}

std::vector<std::string> names(const std::vector<Item>& items, Item::Kind kind) {
  std::vector<std::string> out;
  for (const auto& i : items)
    if (i.kind == kind) out.push_back(i.name());
  std::sort(out.begin(), out.end());
  return out;
}

bool has(const std::vector<std::string>& v, const std::string& s) {
  return std::find(v.begin(), v.end(), s) != v.end();
}

std::vector<Item> makeItems(Item::Kind kind, const std::string& prefix, int n) {
  std::vector<Item> v;
  for (int i = 0; i < n; ++i) {
    std::string ext = kind == Item::Kind::Milkdrop ? ".milk" : ".glsl";
    const std::string file = prefix + std::to_string(100 + i) + ext;
    v.push_back({kind, fs::path("/fake") / file,
                 (kind == Item::Kind::Milkdrop ? "milkdrop:" : "shader:only/") + file});
  }
  return v;
}

} // namespace

TEST_CASE("discovers milk and glsl by mode", "[content]") {
  Fixture f;
  f.touch("presets/a.milk");
  f.touch("presets/sub/B.MILK");
  f.touch("presets/notes.txt");
  f.touch("bundled/one.glsl");
  f.touch("user/deep/two.glsl");
  f.touch("user/skip.frag");

  SECTION("mixed") {
    auto d = discover(baseOptions(f, Mode::Mixed), true);
    CHECK(d.warnings.empty());
    CHECK(names(d.items, Item::Kind::Milkdrop) == std::vector<std::string>{"B", "a"});
    CHECK(names(d.items, Item::Kind::Shader) == std::vector<std::string>{"one", "two"});
  }
  SECTION("milkdrop") {
    auto d = discover(baseOptions(f, Mode::Milkdrop), true);
    CHECK(d.warnings.empty());
    CHECK(names(d.items, Item::Kind::Milkdrop).size() == 2);
    CHECK(names(d.items, Item::Kind::Shader).empty());
  }
  SECTION("shaders") {
    auto d = discover(baseOptions(f, Mode::Shaders), true);
    CHECK(d.warnings.empty());
    CHECK(names(d.items, Item::Kind::Milkdrop).empty());
    CHECK(names(d.items, Item::Kind::Shader).size() == 2);
  }
}

TEST_CASE("missing or empty directories are skipped", "[content]") {
  Fixture f;
  Options o = baseOptions(f, Mode::Shaders);
  o.shaderDir.clear();
  o.bundledShaderDir = (f.root / "nonexistent").string();
  auto d = discover(o, true);
  CHECK(d.items.empty());
  CHECK(d.warnings.empty());
}

TEST_CASE("milkdrop mode falls back to shaders when no presets", "[content]") {
  Fixture f;
  fs::create_directories(f.root / "presets");
  f.touch("bundled/one.glsl");
  auto d = discover(baseOptions(f, Mode::Milkdrop), true);
  CHECK(d.warnings == std::vector<std::string>{"no-presets"});
  REQUIRE(d.items.size() == 1);
  CHECK(d.items[0].kind == Item::Kind::Shader);
}

TEST_CASE("mixed mode with no presets warns and keeps shaders", "[content]") {
  Fixture f;
  f.touch("bundled/one.glsl");
  auto d = discover(baseOptions(f, Mode::Mixed), true);
  CHECK(d.warnings == std::vector<std::string>{"no-presets"});
  REQUIRE(d.items.size() == 1);
  CHECK(d.items[0].kind == Item::Kind::Shader);
}

TEST_CASE("no projectM drops milkdrop with warning", "[content]") {
  Fixture f;
  f.touch("presets/a.milk");
  f.touch("bundled/one.glsl");

  SECTION("mixed") {
    auto d = discover(baseOptions(f, Mode::Mixed), false);
    CHECK(d.warnings == std::vector<std::string>{"no-projectm"});
    CHECK(names(d.items, Item::Kind::Milkdrop).empty());
    CHECK(names(d.items, Item::Kind::Shader).size() == 1);
  }
  SECTION("milkdrop falls back to shaders") {
    auto d = discover(baseOptions(f, Mode::Milkdrop), false);
    CHECK(d.warnings == std::vector<std::string>{"no-projectm"});
    REQUIRE(d.items.size() == 1);
    CHECK(d.items[0].kind == Item::Kind::Shader);
  }
  SECTION("shaders mode is silent") {
    auto d = discover(baseOptions(f, Mode::Shaders), false);
    CHECK(d.warnings.empty());
    CHECK(d.items.size() == 1);
  }
}

TEST_CASE("discovery survives symlink loop and permission errors", "[content]") {
  Fixture f;
  const fs::path dir = f.root / "presets";
  fs::create_directories(dir);
  fs::create_directory_symlink(".", dir / "loop");
  fs::create_directories(dir / "locked");
  f.touch("presets/locked/hidden.milk");
  fs::permissions(dir / "locked", fs::perms::none);
  f.touch("presets/a b \xc3\xbc.milk");
  f.touch("presets/readme.txt");

  auto d = discover(baseOptions(f, Mode::Milkdrop), true);
  fs::permissions(dir / "locked", fs::perms::owner_all);

  const bool isRoot = ::geteuid() == 0;
  std::vector<std::string> got = names(d.items, Item::Kind::Milkdrop);
  CHECK(has(got, "a b \xc3\xbc"));
  if (!isRoot) {
    REQUIRE(d.items.size() == 1);
    CHECK(d.items[0].path.filename().string() == "a b \xc3\xbc.milk");
  } else {
    CHECK(d.items.size() <= 2);
  }
  CHECK(d.warnings.empty());
}

TEST_CASE("only selects a single item", "[content]") {
  Fixture f;
  f.touch("presets/a.milk");
  f.touch("bundled/one.glsl");

  SECTION("milk, ignores mode and directories") {
    Options o = baseOptions(f, Mode::Shaders);
    o.only = (f.root / "elsewhere" / "Solo.MILK").string();
    auto d = discover(o, false);
    CHECK(d.warnings.empty());
    REQUIRE(d.items.size() == 1);
    CHECK(d.items[0].kind == Item::Kind::Milkdrop);
    CHECK(d.items[0].path == fs::path(o.only));
    CHECK(d.items[0].name() == "Solo");
  }
  SECTION("glsl") {
    Options o = baseOptions(f, Mode::Milkdrop);
    o.only = (f.root / "bundled" / "one.glsl").string();
    auto d = discover(o, true);
    CHECK(d.warnings.empty());
    REQUIRE(d.items.size() == 1);
    CHECK(d.items[0].kind == Item::Kind::Shader);
  }
}

namespace {

std::vector<std::string> keys(const std::vector<Item>& items) {
  std::vector<std::string> out;
  for (const auto& i : items) out.push_back(i.key);
  std::sort(out.begin(), out.end());
  return out;
}

} // namespace

TEST_CASE("discover assigns keys", "[content]") {
  Fixture f;
  f.touch("presets/A/x.milk");
  f.touch("presets/y.milk");
  f.touch("bundled/aurora.glsl");
  f.touch("user/mine/z.glsl");

  auto d = discover(baseOptions(f, Mode::Mixed), true);
  CHECK(keys(d.items) == std::vector<std::string>{"milkdrop:A/x.milk", "milkdrop:y.milk",
                                                  "shader:bundled/aurora.glsl",
                                                  "shader:user/mine/z.glsl"});
}

TEST_CASE("key is stable across preset_dir spellings", "[content]") {
  Fixture f;
  f.touch("presets/A/x.milk");
  f.touch("presets/y.milk");
  fs::create_directory_symlink(f.root / "presets", f.root / "link");

  const std::vector<std::string> expected{"milkdrop:A/x.milk", "milkdrop:y.milk"};
  for (const std::string& spelling :
       {(f.root / "presets").string(), (f.root / "presets").string() + "/",
        (f.root / "presets" / ".." / "presets").string(), (f.root / "link").string(),
        (f.root / "link").string() + "/"}) {
    CAPTURE(spelling);
    Options o = baseOptions(f, Mode::Milkdrop);
    o.presetDir = spelling;
    auto d = discover(o, true);
    CHECK(keys(d.items) == expected);
  }
}

TEST_CASE("shader keys are stable across shader_dir spellings", "[content]") {
  Fixture f;
  f.touch("user/mine/z.glsl");
  f.touch("bundled/aurora.glsl");
  fs::create_directory_symlink(f.root / "user", f.root / "ulink");

  for (const std::string& spelling : {(f.root / "user").string() + "/", (f.root / "ulink").string()}) {
    CAPTURE(spelling);
    Options o = baseOptions(f, Mode::Shaders);
    o.shaderDir = spelling;
    o.bundledShaderDir = (f.root / "bundled").string() + "/";
    auto d = discover(o, true);
    CHECK(keys(d.items) == std::vector<std::string>{"shader:bundled/aurora.glsl",
                                                    "shader:user/mine/z.glsl"});
  }
}

TEST_CASE("only items get only keys", "[content]") {
  Fixture f;
  Options o = baseOptions(f, Mode::Mixed);

  o.only = (f.root / "elsewhere" / "q.glsl").string();
  auto s = discover(o, true);
  REQUIRE(s.items.size() == 1);
  CHECK(s.items[0].key == "shader:only/q.glsl");

  o.only = (f.root / "elsewhere" / "q.milk").string();
  auto m = discover(o, true);
  REQUIRE(m.items.size() == 1);
  CHECK(m.items[0].key == "milkdrop:q.milk");
}

TEST_CASE("keys keep unusual characters", "[content]") {
  Fixture f;
  f.touch("presets/a b \xc3\xbc's.milk");
  auto d = discover(baseOptions(f, Mode::Milkdrop), true);
  REQUIRE(d.items.size() == 1);
  CHECK(d.items[0].key == "milkdrop:a b \xc3\xbc's.milk");
}

TEST_CASE("ordered rotation wraps alphabetically", "[content]") {
  std::vector<Item> items = {
      {Item::Kind::Milkdrop, "/p/c.milk", "milkdrop:c.milk"},
      {Item::Kind::Milkdrop, "/p/a.milk", "milkdrop:a.milk"},
      {Item::Kind::Milkdrop, "/p/b.milk", "milkdrop:b.milk"},
  };
  Rotation r(items, false, 1);
  REQUIRE_FALSE(r.empty());
  CHECK(r.current().name() == "a");
  CHECK(r.advance().name() == "b");
  CHECK(r.advance().name() == "c");
  CHECK(r.advance().name() == "a");
  CHECK(r.current().name() == "a");
}

TEST_CASE("shuffle bag shows every item before repeating", "[content]") {
  Rotation r(makeItems(Item::Kind::Milkdrop, "m", 5), true, 1);
  std::vector<std::string> seq{r.current().name()};
  for (int i = 0; i < 9; ++i) seq.push_back(r.advance().name());

  CHECK(std::set<std::string>(seq.begin(), seq.begin() + 5).size() == 5);
  CHECK(std::set<std::string>(seq.begin() + 5, seq.end()).size() == 5);
  CHECK(seq[4] != seq[5]);
}

TEST_CASE("shuffle bag boundary never repeats across many refills", "[content]") {
  for (uint32_t seed = 1; seed <= 50; ++seed) {
    Rotation r(makeItems(Item::Kind::Milkdrop, "m", 3), true, seed);
    std::string prev = r.current().name();
    for (int i = 0; i < 60; ++i) {
      std::string n = r.advance().name();
      REQUIRE(n != prev);
      prev = n;
    }
  }
}

TEST_CASE("rotation is reproducible for a given seed", "[content]") {
  auto run = [](uint32_t seed) {
    auto items = makeItems(Item::Kind::Milkdrop, "m", 20);
    auto sh = makeItems(Item::Kind::Shader, "s", 5);
    items.insert(items.end(), sh.begin(), sh.end());
    Rotation r(items, true, seed);
    std::vector<std::string> seq{r.current().name()};
    for (int i = 0; i < 40; ++i) seq.push_back(r.advance().name());
    return seq;
  };
  CHECK(run(7) == run(7));
  CHECK(run(7) != run(8));
}

TEST_CASE("mixed ratio", "[content]") {
  for (bool shuffle : {true, false}) {
    auto items = makeItems(Item::Kind::Shader, "s", 10);
    auto milk = makeItems(Item::Kind::Milkdrop, "m", 100);
    items.insert(items.end(), milk.begin(), milk.end());
    Rotation r(items, shuffle, 42);
    int shaders = 0;
    for (int i = 0; i < 3000; ++i)
      if (r.advance().kind == Item::Kind::Shader) ++shaders;
    const double share = shaders / 3000.0;
    CHECK(share >= 0.30);
    CHECK(share <= 0.37);
  }
}

TEST_CASE("single kind rotation ignores the mix", "[content]") {
  Rotation r(makeItems(Item::Kind::Shader, "s", 3), true, 5);
  for (int i = 0; i < 20; ++i) CHECK(r.advance().kind == Item::Kind::Shader);
}

TEST_CASE("markFailedAndAdvance removes item", "[content]") {
  SECTION("ordered") {
    Rotation r(makeItems(Item::Kind::Milkdrop, "m", 3), false, 1);
    CHECK(r.current().name() == "m100");
    CHECK(r.advance().name() == "m101");
    const Item* n = r.markFailedAndAdvance();
    REQUIRE(n != nullptr);
    CHECK(n->name() == "m102");
    CHECK(r.advance().name() == "m100");
    CHECK(r.advance().name() == "m102");
  }
  SECTION("shuffled never shows the failed item again") {
    Rotation r(makeItems(Item::Kind::Milkdrop, "m", 4), true, 3);
    const std::string bad = r.current().name();
    const Item* n = r.markFailedAndAdvance();
    REQUIRE(n != nullptr);
    CHECK(n->name() != bad);
    for (int i = 0; i < 30; ++i) CHECK(r.advance().name() != bad);
  }
  SECTION("failing every item empties the rotation") {
    Rotation r(makeItems(Item::Kind::Milkdrop, "m", 2), true, 1);
    auto more = makeItems(Item::Kind::Shader, "s", 2);
    Rotation mixed(more, true, 1);
    REQUIRE(r.markFailedAndAdvance() != nullptr);
    CHECK_FALSE(r.empty());
    CHECK(r.markFailedAndAdvance() == nullptr);
    CHECK(r.empty());
    CHECK_THROWS_AS(r.advance(), std::logic_error);
    CHECK_THROWS_AS(r.current(), std::logic_error);

    REQUIRE(mixed.markFailedAndAdvance() != nullptr);
    CHECK(mixed.markFailedAndAdvance() == nullptr);
    CHECK(mixed.empty());
  }
}

TEST_CASE("empty rotation", "[content]") {
  Rotation r({}, true, 1);
  CHECK(r.empty());
  CHECK_THROWS_AS(r.current(), std::logic_error);
  CHECK_THROWS_AS(r.advance(), std::logic_error);
  CHECK(r.markFailedAndAdvance() == nullptr);
}

namespace {

std::vector<Item> without(std::vector<Item> items, const std::string& name) {
  items.erase(std::remove_if(items.begin(), items.end(),
                             [&](const Item& i) { return i.name() == name; }),
              items.end());
  return items;
}

} // namespace

TEST_CASE("previous returns earlier items in order", "[content]") {
  Rotation r(makeItems(Item::Kind::Milkdrop, "m", 3), false, 1);
  CHECK(r.advance().name() == "m101");
  CHECK(r.advance().name() == "m102");
  const Item* p = r.previous();
  REQUIRE(p != nullptr);
  CHECK(p->name() == "m101");
  CHECK(r.current().name() == "m101");
  p = r.previous();
  REQUIRE(p != nullptr);
  CHECK(p->name() == "m100");
  CHECK(r.previous() == nullptr);
  CHECK(r.current().name() == "m100");
}

TEST_CASE("previous on a fresh or empty rotation returns nullptr", "[content]") {
  Rotation r(makeItems(Item::Kind::Milkdrop, "m", 3), true, 1);
  CHECK(r.previous() == nullptr);
  Rotation e({}, true, 1);
  CHECK(e.previous() == nullptr);
}

TEST_CASE("history is bounded at 20", "[content]") {
  Rotation r(makeItems(Item::Kind::Milkdrop, "m", 30), false, 1);
  for (int i = 0; i < 25; ++i) r.advance();
  for (int i = 0; i < 20; ++i) REQUIRE(r.previous() != nullptr);
  CHECK(r.previous() == nullptr);
  CHECK(r.current().name() == "m105");
}

TEST_CASE("previous skips hidden history entries", "[content]") {
  auto items = makeItems(Item::Kind::Milkdrop, "m", 3);
  Rotation r(items, false, 1);
  r.advance();
  r.advance();
  REQUIRE(r.current().name() == "m102");
  r.setItems(without(items, "m101"));
  const Item* p = r.previous();
  REQUIRE(p != nullptr);
  CHECK(p->name() == "m100");
  CHECK(r.previous() == nullptr);
}

TEST_CASE("markFailedAndAdvance does not enter history", "[content]") {
  Rotation r(makeItems(Item::Kind::Milkdrop, "m", 3), false, 1);
  CHECK(r.markFailedAndAdvance()->name() == "m101");
  CHECK(r.previous() == nullptr);
  CHECK(r.current().name() == "m101");
}

TEST_CASE("setItems reports removed current", "[content]") {
  auto items = makeItems(Item::Kind::Milkdrop, "m", 3);
  Rotation r(items, false, 1);
  r.advance();
  REQUIRE(r.current().name() == "m101");

  CHECK_FALSE(r.setItems(items));
  CHECK(r.current().name() == "m101");
  CHECK(r.advance().name() == "m102");

  r.previous();
  REQUIRE(r.current().name() == "m101");
  CHECK(r.setItems(without(items, "m101")));
  CHECK(r.current().name() == "m102");
}

TEST_CASE("setItems keeps the current item and ordering position", "[content]") {
  auto items = makeItems(Item::Kind::Milkdrop, "m", 4);
  Rotation r(items, false, 1);
  r.advance();
  CHECK_FALSE(r.setItems(without(items, "m103")));
  CHECK(r.current().name() == "m101");
  CHECK(r.advance().name() == "m102");
  CHECK(r.advance().name() == "m100");
}

TEST_CASE("setItems never shows a removed item", "[content]") {
  auto items = makeItems(Item::Kind::Milkdrop, "m", 5);
  auto sh = makeItems(Item::Kind::Shader, "s", 3);
  items.insert(items.end(), sh.begin(), sh.end());
  Rotation r(items, true, 9);
  r.setItems(without(without(items, "m102"), "s101"));
  for (int i = 0; i < 100; ++i) {
    const std::string n = r.advance().name();
    REQUIRE(n != "m102");
    REQUIRE(n != "s101");
  }
}

TEST_CASE("setItems does not repeat the current item first in a shuffle", "[content]") {
  for (uint32_t seed = 1; seed <= 30; ++seed) {
    auto items = makeItems(Item::Kind::Milkdrop, "m", 3);
    Rotation r(items, true, seed);
    const std::string cur = r.current().name();
    REQUIRE_FALSE(r.setItems(items));
    REQUIRE(r.advance().name() != cur);
  }
}

TEST_CASE("ordered setItems never replays the current item", "[content]") {
  auto items = makeItems(Item::Kind::Milkdrop, "m", 2);
  Rotation r(items, false, 1);
  r.advance();
  REQUIRE(r.current().name() == "m101");
  CHECK_FALSE(r.setItems({items[1]}));
  CHECK_FALSE(r.setItems(items));
  CHECK(r.current().name() == "m101");
  CHECK(r.advance().name() == "m100");
  CHECK(r.advance().name() == "m101");
}

TEST_CASE("setItems from and to empty", "[content]") {
  Rotation r({}, true, 1);
  CHECK(r.setItems(makeItems(Item::Kind::Milkdrop, "m", 2)));
  CHECK_FALSE(r.empty());
  CHECK_NOTHROW(r.current());

  CHECK(r.setItems({}));
  CHECK(r.empty());
  CHECK_THROWS_AS(r.current(), std::logic_error);
  CHECK_FALSE(r.setItems({}));
  CHECK(r.previous() == nullptr);
}

TEST_CASE("forward navigation is browser-style in ordered mode", "[content]") {
  Rotation r(makeItems(Item::Kind::Milkdrop, "m", 4), false, 1);
  CHECK(r.advance().name() == "m101");
  CHECK(r.advance().name() == "m102");
  REQUIRE(r.previous() != nullptr);
  CHECK(r.current().name() == "m101");
  CHECK(r.advance().name() == "m102");
  CHECK(r.advance().name() == "m103");
  CHECK(r.advance().name() == "m100");
}

TEST_CASE("a newly drawn item clears the forward stack", "[content]") {
  Rotation r(makeItems(Item::Kind::Milkdrop, "m", 5), false, 1);
  r.advance();
  r.advance();
  r.advance();
  REQUIRE(r.current().name() == "m103");
  r.previous();
  r.previous();
  CHECK(r.current().name() == "m101");
  CHECK(r.advance().name() == "m102");
  CHECK(r.advance().name() == "m103");
  CHECK(r.advance().name() == "m104");
  r.previous();
  CHECK(r.current().name() == "m103");
  CHECK(r.advance().name() == "m104");
}

TEST_CASE("advanceFresh ignores the forward stack", "[content]") {
  SECTION("ordered") {
    Rotation r(makeItems(Item::Kind::Milkdrop, "m", 5), false, 1);
    r.advance();
    r.advance();
    REQUIRE(r.previous() != nullptr);
    REQUIRE(r.current().name() == "m101");
    CHECK(r.advanceFresh().name() == "m103"); // not m102, which previous() left
    REQUIRE(r.previous() != nullptr);
    CHECK(r.current().name() == "m101");      // history was pushed
    CHECK(r.advance().name() == "m103");      // the forward stack was cleared
  }
  SECTION("shuffled") {
    for (uint32_t seed = 1; seed <= 20; ++seed) {
      Rotation r(makeItems(Item::Kind::Milkdrop, "m", 6), true, seed);
      r.advance();
      const std::string left = r.advance().name();
      REQUIRE(r.previous() != nullptr);
      const std::string fresh = r.advanceFresh().name();
      REQUIRE(fresh != left);
      REQUIRE(r.previous() != nullptr);
      REQUIRE(r.advance().name() == fresh);
    }
  }
}

TEST_CASE("forward navigation returns to the exact item in shuffle mode", "[content]") {
  for (uint32_t seed = 1; seed <= 20; ++seed) {
    Rotation r(makeItems(Item::Kind::Milkdrop, "m", 6), true, seed);
    const std::string a = r.current().name();
    const std::string b = r.advance().name();
    const std::string c = r.advance().name();
    REQUIRE(r.previous() != nullptr);
    REQUIRE(r.current().name() == b);
    REQUIRE(r.advance().name() == c);
    REQUIRE(r.previous() != nullptr);
    REQUIRE(r.current().name() == b);
    REQUIRE(r.previous() != nullptr);
    REQUIRE(r.current().name() == a);
    REQUIRE(r.previous() == nullptr);
  }
}

TEST_CASE("forward navigation skips removed items", "[content]") {
  auto items = makeItems(Item::Kind::Milkdrop, "m", 5);
  Rotation r(items, false, 1);
  r.advance();
  r.advance();
  r.previous();
  REQUIRE(r.current().name() == "m101");
  r.setItems(without(items, "m102"));
  CHECK(r.advance().name() == "m103");
}

TEST_CASE("previous and forward skip the current key", "[content]") {
  Rotation one(makeItems(Item::Kind::Milkdrop, "m", 1), false, 1);
  one.advance();
  one.advance();
  CHECK(one.previous() == nullptr);
  CHECK(one.current().name() == "m100");
}

TEST_CASE("setItems does not resurrect failed items", "[content]") {
  auto items = makeItems(Item::Kind::Milkdrop, "m", 4);
  SECTION("failed items stay out of advance and previous") {
    Rotation r(items, false, 1);
    REQUIRE(r.markFailedAndAdvance()->name() == "m101");
    r.setItems(items);
    for (int i = 0; i < 8; ++i) REQUIRE(r.advance().name() != "m100");
    int back = 0;
    while (const Item* p = r.previous()) {
      REQUIRE(p->name() != "m100");
      ++back;
    }
    CHECK(back > 0);
  }
  SECTION("shuffled") {
    Rotation r(items, true, 4);
    const std::string bad = r.current().name();
    r.markFailedAndAdvance();
    r.setItems(items);
    for (int i = 0; i < 20; ++i) REQUIRE(r.advance().name() != bad);
  }
  SECTION("everything failed stays empty") {
    Rotation r(makeItems(Item::Kind::Milkdrop, "m", 2), false, 1);
    REQUIRE(r.markFailedAndAdvance() != nullptr);
    REQUIRE(r.markFailedAndAdvance() == nullptr);
    CHECK_FALSE(r.setItems(makeItems(Item::Kind::Milkdrop, "m", 2)));
    CHECK(r.empty());
  }
}

TEST_CASE("ordered setItems continues after a removed current", "[content]") {
  SECTION("middle") {
    auto items = makeItems(Item::Kind::Milkdrop, "m", 3);
    Rotation r(items, false, 1);
    r.advance();
    REQUIRE(r.current().name() == "m101");
    CHECK(r.setItems(without(items, "m101")));
    CHECK(r.current().name() == "m102");
    CHECK(r.advance().name() == "m100");
  }
  SECTION("last wraps") {
    auto items = makeItems(Item::Kind::Milkdrop, "m", 3);
    Rotation r(items, false, 1);
    r.advance();
    r.advance();
    CHECK(r.setItems(without(items, "m102")));
    CHECK(r.current().name() == "m100");
  }
}

TEST_CASE("ordered setItems does not rewind the other kind's cursor", "[content]") {
  auto items = makeItems(Item::Kind::Milkdrop, "m", 3);
  auto sh = makeItems(Item::Kind::Shader, "s", 3);
  items.insert(items.end(), sh.begin(), sh.end());
  for (int pre = 1; pre <= 12; ++pre) {
    Rotation r(items, false, 5);
    std::string last[2];
    auto note = [&](const Item& i) { last[i.kind == Item::Kind::Shader ? 1 : 0] = i.name(); };
    note(r.current());
    for (int i = 0; i < pre; ++i) note(r.advance());
    REQUIRE_FALSE(r.setItems(items));
    for (int i = 0; i < 20; ++i) {
      const Item& n = r.advance();
      std::string& prev = last[n.kind == Item::Kind::Shader ? 1 : 0];
      const int idx = prev.empty() ? -1 : (prev.back() - '0');
      const std::string expected = std::string(n.kind == Item::Kind::Shader ? "s" : "m") + "10" +
                                   std::to_string((idx + 1) % 3);
      REQUIRE(n.name() == expected);
      prev = n.name();
    }
  }
}
