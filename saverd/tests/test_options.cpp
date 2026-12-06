#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "options.hpp"

namespace {

ParseResult parse(std::initializer_list<std::string_view> args) {
  std::vector<std::string_view> v(args);
  return parseArgs(v);
}

Options parseOk(std::initializer_list<std::string_view> args) {
  ParseResult r = parse(args);
  INFO("error: " << r.error);
  REQUIRE(r.options.has_value());
  return *r.options;
}

} // namespace

TEST_CASE("parseArgs defaults") {
  Options o = parseOk({"--socket", "/tmp/s"});
  CHECK(o.mode == Mode::Mixed);
  CHECK(o.width == 1920);
  CHECK(o.height == 1080);
  CHECK(o.maxFps == 60);
  CHECK(o.maxBrightness == 0.8f);
  CHECK(o.audio == AudioMode::System);
  CHECK(o.durationSec == 60);
  CHECK(o.shuffle);
  CHECK(o.socketPath == "/tmp/s");
  CHECK(o.bundledShaderDir == SAVERD_SHADER_DIR);
  CHECK(o.dumpFrames == 0);
  CHECK(o.seed == 0);
  CHECK(o.play == PlayMode::All);
  CHECK(o.libraryPath.empty());
}

TEST_CASE("parseArgs reads every flag") {
  SECTION("--mode") {
    CHECK(parseOk({"--socket", "s", "--mode", "milkdrop"}).mode == Mode::Milkdrop);
    CHECK(parseOk({"--socket", "s", "--mode", "shaders"}).mode == Mode::Shaders);
    CHECK(parseOk({"--socket", "s", "--mode", "mixed"}).mode == Mode::Mixed);
  }
  SECTION("--preset-dir") {
    CHECK(parseOk({"--socket", "s", "--preset-dir", "/p"}).presetDir == "/p");
  }
  SECTION("--shader-dir") {
    CHECK(parseOk({"--socket", "s", "--shader-dir", "/sh"}).shaderDir == "/sh");
  }
  SECTION("--bundled-shader-dir") {
    CHECK(parseOk({"--socket", "s", "--bundled-shader-dir", "/b"}).bundledShaderDir == "/b");
  }
  SECTION("--socket") {
    CHECK(parseOk({"--socket", "/run/x.sock"}).socketPath == "/run/x.sock");
  }
  SECTION("--only") {
    CHECK(parseOk({"--socket", "s", "--only", "/a/b.glsl"}).only == "/a/b.glsl");
  }
  SECTION("--duration") {
    CHECK(parseOk({"--socket", "s", "--duration", "120"}).durationSec == 120);
  }
  SECTION("--shuffle") {
    CHECK_FALSE(parseOk({"--socket", "s", "--shuffle", "0"}).shuffle);
    CHECK(parseOk({"--socket", "s", "--shuffle", "1"}).shuffle);
  }
  SECTION("--size") {
    Options o = parseOk({"--socket", "s", "--size", "2560x1440"});
    CHECK(o.width == 2560);
    CHECK(o.height == 1440);
  }
  SECTION("--max-fps") {
    CHECK(parseOk({"--socket", "s", "--max-fps", "30"}).maxFps == 30);
  }
  SECTION("--max-brightness") {
    CHECK(parseOk({"--socket", "s", "--max-brightness", "0.5"}).maxBrightness ==
          Catch::Approx(0.5f));
  }
  SECTION("--audio") {
    CHECK(parseOk({"--socket", "s", "--audio", "system"}).audio == AudioMode::System);
    CHECK(parseOk({"--socket", "s", "--audio", "synthetic"}).audio == AudioMode::Synthetic);
    CHECK(parseOk({"--socket", "s", "--audio", "off"}).audio == AudioMode::Off);
  }
  SECTION("--palette") {
    Options o = parseOk({"--socket", "s", "--palette", "#7aa2f7,#bb9af7,#7dcfff,#1a1b26"});
    CHECK(o.palette[0].r == Catch::Approx(0x7a / 255.0));
    CHECK(o.palette[0].g == Catch::Approx(0xa2 / 255.0));
    CHECK(o.palette[0].b == Catch::Approx(0xf7 / 255.0));
    CHECK(o.palette[3].r == Catch::Approx(0x1a / 255.0));
    CHECK(o.palette[3].b == Catch::Approx(0x26 / 255.0));
  }
  SECTION("--palette overrides defaults") {
    Options o = parseOk({"--socket", "s", "--palette", "#ff0000,#00ff00,#0000ff,#ffffff"});
    CHECK(o.palette[0].r == Catch::Approx(1.0));
    CHECK(o.palette[0].g == Catch::Approx(0.0));
    CHECK(o.palette[1].g == Catch::Approx(1.0));
    CHECK(o.palette[2].b == Catch::Approx(1.0));
  }
  SECTION("--dump-frames and --out") {
    Options o = parseOk({"--dump-frames", "3", "--out", "/tmp/frames"});
    CHECK(o.dumpFrames == 3);
    CHECK(o.dumpDir == "/tmp/frames");
    CHECK(o.socketPath.empty());
  }
  SECTION("--seed") {
    CHECK(parseOk({"--socket", "s", "--seed", "42"}).seed == 42u);
  }
  SECTION("--play") {
    CHECK(parseOk({"--socket", "s", "--play", "all"}).play == PlayMode::All);
    CHECK(parseOk({"--socket", "s", "--play", "favorites"}).play == PlayMode::Favorites);
  }
  SECTION("--library") {
    CHECK(parseOk({"--socket", "s", "--library", "/x/library.json"}).libraryPath == "/x/library.json");
  }
}

TEST_CASE("parseArgs rejects") {
  auto rejects = [](std::initializer_list<std::string_view> args) {
    ParseResult r = parse(args);
    CHECK_FALSE(r.options.has_value());
    CHECK_FALSE(r.error.empty());
  };

  SECTION("size over pixel budget") { rejects({"--socket", "s", "--size", "3840x2160"}); }
  SECTION("size zero dimension") { rejects({"--socket", "s", "--size", "0x10"}); }
  SECTION("size dimension too large") { rejects({"--socket", "s", "--size", "5000x100"}); }
  SECTION("size malformed") { rejects({"--socket", "s", "--size", "1920"}); }
  SECTION("brightness too high") { rejects({"--socket", "s", "--max-brightness", "1.5"}); }
  SECTION("brightness too low") { rejects({"--socket", "s", "--max-brightness", "0.1"}); }
  SECTION("fps zero") { rejects({"--socket", "s", "--max-fps", "0"}); }
  SECTION("fps too high") { rejects({"--socket", "s", "--max-fps", "241"}); }
  SECTION("duration too short") { rejects({"--socket", "s", "--duration", "4"}); }
  SECTION("duration not a number") { rejects({"--socket", "s", "--duration", "abc"}); }
  SECTION("bad mode") { rejects({"--socket", "s", "--mode", "foo"}); }
  SECTION("bad audio") { rejects({"--socket", "s", "--audio", "foo"}); }
  SECTION("bad shuffle") { rejects({"--socket", "s", "--shuffle", "2"}); }
  SECTION("bad play") { rejects({"--socket", "s", "--play", "bogus"}); }
  SECTION("palette bad hex") {
    rejects({"--socket", "s", "--palette", "#zzzzzz,#000000,#000000,#000000"});
  }
  SECTION("palette three colors") {
    rejects({"--socket", "s", "--palette", "#000000,#000000,#000000"});
  }
  SECTION("unknown flag") { rejects({"--socket", "s", "--nope"}); }
  SECTION("missing value at end") { rejects({"--socket", "s", "--duration"}); }
  SECTION("no socket and no dump-frames") { rejects({}); }
  SECTION("dump-frames without out") { rejects({"--dump-frames", "3"}); }
  SECTION("dump-frames with socket but without out") { rejects({"--socket", "s", "--dump-frames", "3"}); }
}

TEST_CASE("parseArgs expands home") {
  setenv("HOME", "/h", 1);
  Options o = parseOk({"--socket", "s", "--preset-dir", "~/p"});
  CHECK(o.presetDir == "/h/p");
  CHECK(parseOk({"--socket", "s", "--library", "~/l.json"}).libraryPath == "/h/l.json");
}
