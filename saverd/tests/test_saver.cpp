#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <unistd.h>

#include <catch2/catch_test_macros.hpp>

#include "audio.hpp"
#include "content.hpp"
#include "gpu.hpp"
#include "options.hpp"
#include "saver.hpp"
#include "shader_source.hpp"
#include "status.hpp"

namespace fs = std::filesystem;

namespace {

constexpr int kW = 320;
constexpr int kH = 180;

#define REQUIRE_GPU(gpu, err)                                                               \
  do {                                                                                      \
    if (!(gpu)) {                                                                           \
      std::cerr << "SKIP: GPU unavailable: " << (err) << "\n";                              \
      SKIP("GPU unavailable: " + (err));                                                    \
    }                                                                                       \
  } while (0)

// Captures status lines for the lifetime of the object.
struct StatusCapture {
  std::vector<std::string> lines;
  StatusCapture() {
    status::setSinkForTesting([this](std::string_view l) { lines.emplace_back(l); });
  }
  ~StatusCapture() { status::setSinkForTesting({}); }

  bool has(const std::string& prefix) const {
    return std::any_of(lines.begin(), lines.end(),
                       [&](const std::string& l) { return l.rfind(prefix, 0) == 0; });
  }
};

struct TempDir {
  fs::path path;
  TempDir() {
    path = fs::temp_directory_path() / ("saverd-test-saver-" + std::to_string(::getpid()));
    fs::remove_all(path);
    fs::create_directories(path);
  }
  ~TempDir() { fs::remove_all(path); }
};

double meanLuma(const uint8_t* px) {
  double sum = 0;
  const size_t n = size_t(kW) * kH;
  for (size_t i = 0; i < n; ++i)
    sum += 0.2126 * px[i * 4] + 0.7152 * px[i * 4 + 1] + 0.0722 * px[i * 4 + 2];
  return sum / n / 255.0;
}

Options testOptions(const fs::path& socketDir) {
  Options o;
  o.width = kW;
  o.height = kH;
  o.durationSec = 5;
  o.maxBrightness = 1.0f;
  o.shuffle = false;
  if (!socketDir.empty()) o.socketPath = (socketDir / "s.sock").string();
  return o;
}

Item shaderItem(const fs::path& p) { return Item{Item::Kind::Shader, p}; }

fs::path bundled(const char* name) { return fs::path(SAVERD_SOURCE_SHADER_DIR) / name; }

std::unique_ptr<ShaderSource> makeShaders(const Options& o) {
  return std::make_unique<ShaderSource>(o.palette);
}

} // namespace

TEST_CASE("saver switches item after duration with fade", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  TempDir dir;
  StatusCapture status;
  Options o = testOptions(dir.path);
  Rotation rotation({shaderItem(bundled("aurora.glsl")), shaderItem(bundled("plasma.glsl"))}, false, 1);
  const AudioFrame audio;
  {
    Saver saver(o, *gpu, rotation, makeShaders(o), nullptr);

    saver.renderFrame(0.0, audio);
    REQUIRE(saver.currentItem() != nullptr);
    CHECK(saver.currentItem()->name() == "aurora");

    const double before = meanLuma(saver.renderFrame(4.0, audio));
    CHECK(saver.currentItem()->name() == "aurora");
    CHECK(before > 0.005);

    const double during = meanLuma(saver.renderFrame(5.4, audio));
    CHECK(saver.currentItem()->name() == "aurora");
    CHECK(during < before * 0.8);

    const uint8_t* px = saver.renderFrame(7.0, audio);
    REQUIRE(saver.currentItem() != nullptr);
    CHECK(saver.currentItem()->name() == "plasma");
    CHECK(meanLuma(px) > 0.005);
  }

  REQUIRE(status.lines.size() >= 2);
  CHECK(status.lines[0] == "item shader aurora");
  CHECK(status.lines[1] == "item shader plasma");

  std::ifstream cur(dir.path / "current");
  std::string name;
  std::getline(cur, name);
  CHECK(name == "plasma");
  CHECK_FALSE(fs::exists(dir.path / "current.tmp"));
}

TEST_CASE("saver next() switches early", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  StatusCapture status;
  Options o = testOptions({});
  Rotation rotation({shaderItem(bundled("aurora.glsl")), shaderItem(bundled("plasma.glsl"))}, false, 1);
  const AudioFrame audio;
  Saver saver(o, *gpu, rotation, makeShaders(o), nullptr);

  saver.renderFrame(0.0, audio);
  REQUIRE(saver.currentItem() != nullptr);
  CHECK(saver.currentItem()->name() == "aurora");

  saver.next();
  saver.renderFrame(0.5, audio);
  CHECK(saver.currentItem()->name() == "aurora"); // still fading out
  saver.renderFrame(1.0, audio);
  CHECK(saver.currentItem()->name() == "aurora");
  saver.renderFrame(1.4, audio);
  CHECK(saver.currentItem()->name() == "plasma");
  CHECK(status.has("item shader plasma"));
}

TEST_CASE("saver skips a failing item", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  TempDir dir;
  StatusCapture status;
  fs::path broken = dir.path / "broken.glsl";
  std::ofstream(broken) << "void mainImage(";

  Options o = testOptions({});
  Rotation rotation({shaderItem(broken), shaderItem(bundled("plasma.glsl"))}, false, 1);
  const AudioFrame audio;
  Saver saver(o, *gpu, rotation, makeShaders(o), nullptr);

  for (double t = 0; t < 12.0; t += 0.5) {
    if (t == 3.0) saver.next();
    const uint8_t* px = saver.renderFrame(t, audio);
    REQUIRE(px != nullptr);
    REQUIRE(saver.currentItem() != nullptr);
    CHECK(saver.currentItem()->name() == "plasma");
  }
  CHECK(status.has("warn item-failed broken"));
  CHECK_FALSE(status.has("item shader broken"));
  CHECK_FALSE(status.has("warn item-failed all"));
}

TEST_CASE("saver renders black and warns once when every item fails", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  TempDir dir;
  StatusCapture status;
  fs::path broken = dir.path / "broken.glsl";
  std::ofstream(broken) << "void mainImage(";

  Options o = testOptions({});
  Rotation rotation({shaderItem(broken)}, false, 1);
  const AudioFrame audio;
  Saver saver(o, *gpu, rotation, makeShaders(o), nullptr);

  for (double t : {0.0, 1.0, 6.0, 12.0}) {
    const uint8_t* px = saver.renderFrame(t, audio);
    REQUIRE(px != nullptr);
    CHECK(saver.currentItem() == nullptr);
    CHECK(meanLuma(px) == 0.0);
    CHECK(px[3] == 255);
  }
  saver.next();
  saver.renderFrame(13.0, audio);

  CHECK(std::count(status.lines.begin(), status.lines.end(), "warn item-failed all") == 1);
  CHECK(std::count(status.lines.begin(), status.lines.end(), "warn item-failed broken") == 1);
}
