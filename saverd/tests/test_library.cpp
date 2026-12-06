#include <catch2/catch_test_macros.hpp>

#include <unistd.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>

#include "library.hpp"

namespace fs = std::filesystem;

namespace {

struct TempDir {
  fs::path root;

  TempDir() {
    static std::atomic<int> counter{0};
    root = fs::temp_directory_path() /
           ("saverd-library-" + std::to_string(::getpid()) + "-" + std::to_string(counter++));
    fs::remove_all(root);
    fs::create_directories(root);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;

  fs::path write(const std::string& content) const {
    const fs::path p = root / "library.json";
    std::ofstream(p, std::ios::binary) << content;
    return p;
  }
};

} // namespace

TEST_CASE("missing library is empty without error", "[library]") {
  TempDir d;
  auto r = loadLibrary(d.root / "nope.json");
  CHECK_FALSE(r.error);
  CHECK(r.library.favorites.empty());
  CHECK(r.library.hidden.empty());
}

TEST_CASE("valid library loads", "[library]") {
  TempDir d;
  auto r = loadLibrary(d.write(
      R"({"version":1,"favorites":["milkdrop:a.milk"],"hidden":["shader:bundled/plasma.glsl"]})"));
  CHECK_FALSE(r.error);
  CHECK(r.library.favorites == std::unordered_set<std::string>{"milkdrop:a.milk"});
  CHECK(r.library.hidden == std::unordered_set<std::string>{"shader:bundled/plasma.glsl"});
}

TEST_CASE("library tolerates duplicates and extra fields", "[library]") {
  TempDir d;
  auto r = loadLibrary(d.write(R"({"version":1,"note":"hand edited","extra":{"a":[1,2]},
    "favorites":["milkdrop:a.milk","milkdrop:a.milk","milkdrop:b.milk"],
    "hidden":["shader:user/x.glsl","shader:user/x.glsl"]})"));
  CHECK_FALSE(r.error);
  CHECK(r.library.favorites == std::unordered_set<std::string>{"milkdrop:a.milk", "milkdrop:b.milk"});
  CHECK(r.library.hidden == std::unordered_set<std::string>{"shader:user/x.glsl"});
}

TEST_CASE("library keeps unusual characters in keys", "[library]") {
  TempDir d;
  auto r = loadLibrary(d.write("{\"version\":1,\"favorites\":[\"milkdrop:a b \xc3\xbc's.milk\"]}"));
  CHECK_FALSE(r.error);
  CHECK(r.library.favorites.count("milkdrop:a b \xc3\xbc's.milk") == 1);
}

TEST_CASE("invalid json is an error", "[library]") {
  TempDir d;
  SECTION("garbage") {
    auto r = loadLibrary(d.write(R"({"version":1,"favorites":[)"));
    REQUIRE(r.error);
    CHECK(r.error->rfind("invalid JSON at byte ", 0) == 0);
    CHECK(r.library.favorites.empty());
    CHECK(r.library.hidden.empty());
  }
  SECTION("empty file") {
    auto r = loadLibrary(d.write(""));
    CHECK(r.error);
  }
  SECTION("not an object") {
    auto r = loadLibrary(d.write("[1,2]"));
    CHECK(r.error);
  }
}

TEST_CASE("wrong version is an error", "[library]") {
  TempDir d;
  SECTION("version 2") {
    auto r = loadLibrary(d.write(R"({"version":2,"favorites":["milkdrop:a.milk"]})"));
    REQUIRE(r.error);
    CHECK(*r.error == "version must be 1");
    CHECK(r.library.favorites.empty());
  }
  SECTION("missing version") {
    auto r = loadLibrary(d.write(R"({"favorites":[]})"));
    CHECK(r.error);
  }
  SECTION("version not a number") {
    auto r = loadLibrary(d.write(R"({"version":"1"})"));
    CHECK(r.error);
  }
}

TEST_CASE("non-string entry is an error", "[library]") {
  TempDir d;
  SECTION("favorites") {
    auto r = loadLibrary(d.write(R"({"version":1,"favorites":[1]})"));
    REQUIRE(r.error);
    CHECK(*r.error == "favorites[0] is not a string");
    CHECK(r.library.favorites.empty());
  }
  SECTION("hidden, valid favorites are dropped too") {
    auto r = loadLibrary(d.write(R"({"version":1,"favorites":["milkdrop:a.milk"],"hidden":["x",null]})"));
    REQUIRE(r.error);
    CHECK(*r.error == "hidden[1] is not a string");
    CHECK(r.library.favorites.empty());
    CHECK(r.library.hidden.empty());
  }
  SECTION("list is not an array") {
    auto r = loadLibrary(d.write(R"({"version":1,"favorites":"milkdrop:a.milk"})"));
    REQUIRE(r.error);
    CHECK(*r.error == "favorites is not an array");
  }
}

TEST_CASE("missing lists are empty", "[library]") {
  TempDir d;
  auto r = loadLibrary(d.write(R"({"version":1})"));
  CHECK_FALSE(r.error);
  CHECK(r.library.favorites.empty());
  CHECK(r.library.hidden.empty());
}
