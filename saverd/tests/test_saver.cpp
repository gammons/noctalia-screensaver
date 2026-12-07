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

Item shaderItem(const fs::path& p) { return Item{Item::Kind::Shader, p, "shader:only/" + p.filename().string()}; }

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

  REQUIRE(status.lines.size() >= 4);
  CHECK(status.lines[0] == "item shader aurora");
  CHECK(status.lines[1] == "itemkey shader:only/aurora.glsl");
  CHECK(status.lines[2] == "item shader plasma");
  CHECK(status.lines[3] == "itemkey shader:only/plasma.glsl");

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

TEST_CASE("saver remembers a next() requested during a fade", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  StatusCapture status;
  Options o = testOptions({});
  Rotation rotation({shaderItem(bundled("aurora.glsl")), shaderItem(bundled("flow-field.glsl")),
                     shaderItem(bundled("plasma.glsl"))},
                    false, 1);
  const AudioFrame audio;
  Saver saver(o, *gpu, rotation, makeShaders(o), nullptr);

  saver.renderFrame(0.0, audio);
  REQUIRE(saver.currentItem() != nullptr);
  CHECK(saver.currentItem()->name() == "aurora");

  saver.next();
  saver.renderFrame(0.1, audio); // fading out
  saver.next();                  // arrives mid-fade: must be kept, not dropped
  saver.next();                  // one pending request at most
  saver.renderFrame(0.5, audio);
  CHECK(saver.currentItem()->name() == "aurora");
  saver.renderFrame(0.9, audio); // flow-field loaded, fading in
  CHECK(saver.currentItem()->name() == "flow-field");
  saver.renderFrame(1.5, audio);
  CHECK(saver.currentItem()->name() == "flow-field");
  saver.renderFrame(1.8, audio); // fade-in over: playing, so the pending request starts the next fade
  saver.renderFrame(2.0, audio);
  CHECK(saver.currentItem()->name() == "flow-field");
  saver.renderFrame(3.0, audio);
  CHECK(saver.currentItem()->name() == "plasma");

  // The request was consumed once: nothing further happens before the duration is up.
  saver.renderFrame(4.0, audio);
  saver.renderFrame(5.0, audio);
  CHECK(saver.currentItem()->name() == "plasma");
}

namespace {

// Records how the Saver loads items; draws nothing.
class RecordingSource : public Source {
public:
  std::vector<std::string> calls;
  bool load(const Item& item, std::string&) override {
    calls.push_back("load " + item.name());
    return true;
  }
  bool loadSmooth(const Item& item, std::string&) override {
    calls.push_back("smooth " + item.name());
    return true;
  }
  void render(double, const AudioFrame&, unsigned, int, int) override {}
};

} // namespace

TEST_CASE("saver soft-cuts only MilkDrop to MilkDrop", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  StatusCapture status;
  Options o = testOptions({});
  Rotation rotation({Item{Item::Kind::Milkdrop, "/x/m1.milk", "milkdrop:m1.milk"}, Item{Item::Kind::Milkdrop, "/x/m2.milk", "milkdrop:m2.milk"},
                     shaderItem(bundled("aurora.glsl")), shaderItem(bundled("plasma.glsl"))},
                    false, 7);
  auto fake = std::make_unique<RecordingSource>();
  RecordingSource* rec = fake.get();
  const AudioFrame audio;
  Saver saver(o, *gpu, rotation, makeShaders(o), std::move(fake));

  // Item kinds in play order, recovered from the status lines.
  auto played = [&] {
    std::vector<std::string> kinds;
    for (const auto& l : status.lines)
      if (l.rfind("item milkdrop ", 0) == 0) kinds.push_back("milkdrop");
      else if (l.rfind("item shader ", 0) == 0) kinds.push_back("shader");
    return kinds;
  };

  double t = 0;
  saver.renderFrame(t, audio);
  for (int i = 0; i < 24; ++i) {
    saver.next();
    for (int k = 0; k < 8; ++k) saver.renderFrame(t += 0.25, audio); // fade out, load, fade in
  }

  const auto kinds = played();
  REQUIRE(kinds.size() > 10);
  REQUIRE(rec->calls.size() == size_t(std::count(kinds.begin(), kinds.end(), "milkdrop")));
  int smooth = 0, hardAfterShader = 0;
  size_t milkIndex = 0;
  for (size_t i = 0; i < kinds.size(); ++i) {
    if (kinds[i] != "milkdrop") continue;
    const bool isSmooth = rec->calls[milkIndex].rfind("smooth ", 0) == 0;
    ++milkIndex;
    const bool prevMilk = i > 0 && kinds[i - 1] == "milkdrop";
    CHECK(isSmooth == prevMilk);
    if (isSmooth) ++smooth;
    else if (i > 0) ++hardAfterShader;
  }
  CHECK(smooth > 0);
  CHECK(hardAfterShader > 0);
}

namespace {

Item bundledItem(const char* file) {
  return Item{Item::Kind::Shader, bundled(file), std::string("shader:bundled/") + file};
}

} // namespace

TEST_CASE("saver previous returns to the prior item", "[saver]") {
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
  saver.renderFrame(0.1, audio);
  saver.renderFrame(1.0, audio);
  CHECK(saver.currentItem()->name() == "plasma");
  saver.renderFrame(2.0, audio);

  saver.previous();
  saver.renderFrame(2.1, audio);
  CHECK(saver.currentItem()->name() == "plasma"); // fading out
  saver.renderFrame(3.0, audio);
  CHECK(saver.currentItem()->name() == "aurora");
  CHECK(meanLuma(saver.renderFrame(4.0, audio)) > 0.005);
}

TEST_CASE("saver previous with no history changes nothing", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  StatusCapture status;
  Options o = testOptions({});
  Rotation rotation({shaderItem(bundled("aurora.glsl")), shaderItem(bundled("plasma.glsl"))}, false, 1);
  const AudioFrame audio;
  Saver saver(o, *gpu, rotation, makeShaders(o), nullptr);

  saver.renderFrame(0.0, audio);
  saver.previous();
  const double before = meanLuma(saver.renderFrame(0.5, audio));
  saver.renderFrame(1.5, audio);
  saver.renderFrame(2.5, audio);
  CHECK(saver.currentItem()->name() == "aurora");
  CHECK(meanLuma(saver.renderFrame(3.0, audio)) > before * 0.5); // never faded out
  CHECK(std::count_if(status.lines.begin(), status.lines.end(),
                      [](const std::string& l) { return l.rfind("item ", 0) == 0; }) == 1);
}

TEST_CASE("saver previous during fade is latched once", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  StatusCapture status;
  Options o = testOptions({});
  Rotation rotation({shaderItem(bundled("aurora.glsl")), shaderItem(bundled("flow-field.glsl")),
                     shaderItem(bundled("plasma.glsl"))},
                    false, 1);
  const AudioFrame audio;
  Saver saver(o, *gpu, rotation, makeShaders(o), nullptr);

  saver.renderFrame(0.0, audio);
  CHECK(saver.currentItem()->name() == "aurora");

  saver.next();
  saver.renderFrame(0.1, audio); // fading out towards flow-field
  saver.previous();              // latest request wins, one pending at most
  saver.previous();
  saver.renderFrame(1.0, audio);
  CHECK(saver.currentItem()->name() == "flow-field");
  saver.renderFrame(2.0, audio);
  saver.renderFrame(2.1, audio); // pending request starts its fade
  saver.renderFrame(3.0, audio);
  CHECK(saver.currentItem()->name() == "aurora");
  for (double t : {4.0, 5.0, 6.0, 7.0}) saver.renderFrame(t, audio);
  CHECK(saver.currentItem()->name() == "aurora");

  const auto items = std::count_if(status.lines.begin(), status.lines.end(),
                                   [](const std::string& l) { return l.rfind("item ", 0) == 0; });
  CHECK(items == 3);
}

TEST_CASE("saver new session starts the next item", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  StatusCapture status;
  Options o = testOptions({});
  Rotation rotation({shaderItem(bundled("aurora.glsl")), shaderItem(bundled("plasma.glsl"))}, false, 1);
  const AudioFrame audio;
  Saver saver(o, *gpu, rotation, makeShaders(o), nullptr);

  saver.renderFrame(0.0, audio);
  saver.renderFrame(4.0, audio);
  CHECK(saver.currentItem()->name() == "aurora");

  saver.beginNewSession(5.0);
  REQUIRE(saver.currentItem() != nullptr);
  CHECK(saver.currentItem()->name() == "plasma"); // no fade-out first
  const double atStart = meanLuma(saver.renderFrame(5.0, audio));
  const double later = meanLuma(saver.renderFrame(6.0, audio));
  CHECK(atStart < later);
  CHECK(later > 0.005);

  // The item clock restarted at 5: no switch before 5 + duration.
  saver.renderFrame(9.0, audio);
  saver.renderFrame(9.9, audio);
  CHECK(saver.currentItem()->name() == "plasma");
  saver.renderFrame(10.1, audio);
  saver.renderFrame(11.0, audio);
  CHECK(saver.currentItem()->name() == "aurora");
}

TEST_CASE("saver new session during a fade switches directly", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  StatusCapture status;
  Options o = testOptions({});
  Rotation rotation({shaderItem(bundled("aurora.glsl")), shaderItem(bundled("plasma.glsl")),
                     shaderItem(bundled("flow-field.glsl"))},
                    false, 1);
  const AudioFrame audio;
  Saver saver(o, *gpu, rotation, makeShaders(o), nullptr);

  saver.renderFrame(0.0, audio);
  saver.next();
  saver.renderFrame(1.0, audio); // fading out towards flow-field
  saver.next();                  // pending request is dropped by the new session
  saver.beginNewSession(1.2);
  REQUIRE(saver.currentItem() != nullptr);
  CHECK(saver.currentItem()->name() == "flow-field"); // the item the fade was heading to, not one further
  CHECK(meanLuma(saver.renderFrame(1.2, audio)) < 0.005);
  CHECK(meanLuma(saver.renderFrame(2.5, audio)) > 0.005);
  for (double t : {3.0, 4.0}) saver.renderFrame(t, audio);
  CHECK(saver.currentItem()->name() == "flow-field");
}

TEST_CASE("saver pool change removing current switches item", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  StatusCapture status;
  Options o = testOptions({});
  Rotation rotation({shaderItem(bundled("aurora.glsl")), shaderItem(bundled("plasma.glsl"))}, false, 1);
  const AudioFrame audio;
  Saver saver(o, *gpu, rotation, makeShaders(o), nullptr);

  saver.renderFrame(0.0, audio);
  CHECK(saver.currentItem()->name() == "aurora");

  const bool removed = rotation.setItems({shaderItem(bundled("plasma.glsl"))});
  REQUIRE(removed);
  saver.poolChanged(removed);
  saver.renderFrame(1.0, audio);
  CHECK(saver.currentItem()->name() == "aurora"); // fading out
  const double atSwitch = meanLuma(saver.renderFrame(2.0, audio));
  CHECK(saver.currentItem()->name() == "plasma");
  const double settled = meanLuma(saver.renderFrame(3.0, audio));
  CHECK(settled > 0.005);
  CHECK(atSwitch < settled * 0.8); // the new item is still fading in

  // Keeping the current item changes nothing.
  const bool kept = rotation.setItems({shaderItem(bundled("plasma.glsl")), shaderItem(bundled("aurora.glsl"))});
  CHECK_FALSE(kept);
  saver.poolChanged(kept);
  saver.renderFrame(3.5, audio);
  saver.renderFrame(4.0, audio);
  CHECK(saver.currentItem()->name() == "plasma");
  CHECK(meanLuma(saver.renderFrame(4.2, audio)) > 0.005);
}

TEST_CASE("saver previous does not cancel a pending hide-switch", "[saver]") {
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

  // Hide the current item, then press previous with an empty history.
  const bool removed = rotation.setItems({shaderItem(bundled("plasma.glsl"))});
  REQUIRE(removed);
  saver.poolChanged(removed);
  saver.previous();
  saver.renderFrame(1.0, audio); // fading out
  saver.renderFrame(2.0, audio);
  REQUIRE(saver.currentItem() != nullptr);
  CHECK(saver.currentItem()->name() == "plasma");
  saver.renderFrame(4.0, audio);
  CHECK(saver.currentItem()->name() == "plasma");
}

TEST_CASE("saver new session after previous picks a fresh item", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  StatusCapture status;
  Options o = testOptions({});
  Rotation rotation({shaderItem(bundled("aurora.glsl")), shaderItem(bundled("flow-field.glsl")),
                     shaderItem(bundled("plasma.glsl"))},
                    false, 1);
  const AudioFrame audio;
  Saver saver(o, *gpu, rotation, makeShaders(o), nullptr);

  saver.renderFrame(0.0, audio);
  saver.next();
  saver.renderFrame(0.1, audio);
  saver.renderFrame(1.0, audio);
  CHECK(saver.currentItem()->name() == "flow-field");
  saver.renderFrame(2.0, audio);
  saver.previous();
  saver.renderFrame(2.1, audio);
  saver.renderFrame(3.0, audio);
  CHECK(saver.currentItem()->name() == "aurora"); // flow-field now sits on the forward stack

  saver.renderFrame(3.5, audio);
  saver.beginNewSession(4.0);
  REQUIRE(saver.currentItem() != nullptr);
  CHECK(saver.currentItem()->name() == "plasma");
}

TEST_CASE("saver pool change to empty goes black and warns once", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  StatusCapture status;
  Options o = testOptions({});
  Rotation rotation({shaderItem(bundled("aurora.glsl")), shaderItem(bundled("plasma.glsl"))}, false, 1);
  const AudioFrame audio;
  Saver saver(o, *gpu, rotation, makeShaders(o), nullptr);

  saver.renderFrame(0.0, audio);
  saver.renderFrame(1.0, audio);

  const bool removed = rotation.setItems({});
  saver.poolChanged(removed);
  for (double t : {1.1, 2.0, 3.0}) {
    const uint8_t* px = saver.renderFrame(t, audio);
    CHECK(saver.currentItem() == nullptr);
    CHECK(meanLuma(px) == 0.0);
    CHECK(px[3] == 255);
  }
  saver.poolChanged(rotation.setItems({})); // still empty: no second warning
  saver.renderFrame(4.0, audio);
  CHECK(std::count(status.lines.begin(), status.lines.end(), "warn item-failed all") == 1);
}

TEST_CASE("saver pool restored after empty resumes", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  StatusCapture status;
  Options o = testOptions({});
  Rotation rotation({shaderItem(bundled("aurora.glsl")), shaderItem(bundled("plasma.glsl"))}, false, 1);
  const AudioFrame audio;
  Saver saver(o, *gpu, rotation, makeShaders(o), nullptr);

  saver.renderFrame(0.0, audio);
  saver.poolChanged(rotation.setItems({}));
  saver.renderFrame(1.0, audio);
  REQUIRE(saver.currentItem() == nullptr);
  saver.next(); // a request while black must not outlive the black period
  saver.renderFrame(1.5, audio);

  const bool changed = rotation.setItems({shaderItem(bundled("plasma.glsl")), shaderItem(bundled("flow-field.glsl"))});
  saver.poolChanged(changed);
  const double atStart = meanLuma(saver.renderFrame(2.0, audio));
  REQUIRE(saver.currentItem() != nullptr);
  const std::string name = saver.currentItem()->name();
  CHECK((name == "plasma" || name == "flow-field"));
  CHECK(atStart < 0.005); // fades in from black
  CHECK(meanLuma(saver.renderFrame(3.0, audio)) > 0.005);
  saver.renderFrame(4.0, audio);
  CHECK(saver.currentItem()->name() == name); // the stale next() did not fire

  // A second empty period warns again.
  saver.poolChanged(rotation.setItems({}));
  saver.renderFrame(5.0, audio);
  CHECK(std::count(status.lines.begin(), status.lines.end(), "warn item-failed all") == 2);
}

TEST_CASE("saver reload burst during fade", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  StatusCapture status;
  Options o = testOptions({});
  Rotation rotation({shaderItem(bundled("aurora.glsl")), shaderItem(bundled("flow-field.glsl")),
                     shaderItem(bundled("plasma.glsl"))},
                    false, 1);
  const AudioFrame audio;
  Saver saver(o, *gpu, rotation, makeShaders(o), nullptr);

  const std::vector<Item> poolA{shaderItem(bundled("plasma.glsl")), shaderItem(bundled("flow-field.glsl"))};
  const std::vector<Item> poolB{shaderItem(bundled("aurora.glsl")), shaderItem(bundled("plasma.glsl"))};
  auto inPool = [&](const std::vector<Item>& pool) {
    REQUIRE(saver.currentItem() != nullptr);
    return std::any_of(pool.begin(), pool.end(),
                       [&](const Item& i) { return i.key == saver.currentItem()->key; });
  };

  saver.renderFrame(0.0, audio);
  saver.next();
  saver.renderFrame(0.1, audio); // fading out
  for (int i = 0; i < 5; ++i) {
    const bool removed = rotation.setItems(i % 2 == 0 ? poolA : poolB);
    REQUIRE_NOTHROW(saver.poolChanged(removed));
  }
  REQUIRE_NOTHROW(saver.renderFrame(0.5, audio));
  REQUIRE_NOTHROW(saver.renderFrame(1.0, audio));
  REQUIRE_NOTHROW(saver.renderFrame(2.0, audio));
  CHECK(inPool(poolA));

  // The same burst while playing: at most one switch, ending inside the last pool.
  const auto itemsBefore = std::count_if(status.lines.begin(), status.lines.end(),
                                         [](const std::string& l) { return l.rfind("item ", 0) == 0; });
  for (int i = 0; i < 5; ++i) {
    const bool removed = rotation.setItems(i % 2 == 0 ? poolB : poolA);
    REQUIRE_NOTHROW(saver.poolChanged(removed));
  }
  for (double t : {2.5, 3.0, 4.0, 5.0}) REQUIRE_NOTHROW(saver.renderFrame(t, audio));
  CHECK(inPool(poolA));
  const auto itemsAfter = std::count_if(status.lines.begin(), status.lines.end(),
                                        [](const std::string& l) { return l.rfind("item ", 0) == 0; });
  CHECK(itemsAfter - itemsBefore <= 1);
}

TEST_CASE("saver announce prints itemkey after item", "[saver]") {
  std::string err;
  auto gpu = GpuContext::create(kW, kH, err);
  REQUIRE_GPU(gpu, err);

  TempDir dir;
  StatusCapture status;
  Options o = testOptions(dir.path);
  Rotation rotation({bundledItem("plasma.glsl")}, false, 1);
  const AudioFrame audio;
  {
    Saver saver(o, *gpu, rotation, makeShaders(o), nullptr);
    saver.renderFrame(0.0, audio);
  }

  REQUIRE(status.lines.size() >= 2);
  CHECK(status.lines[0] == "item shader plasma");
  CHECK(status.lines[1] == "itemkey shader:bundled/plasma.glsl");

  std::ifstream cur(dir.path / "current");
  std::string name, key, extra;
  std::getline(cur, name);
  std::getline(cur, key);
  CHECK(name == "plasma");
  CHECK(key == "shader:bundled/plasma.glsl");
  CHECK_FALSE(std::getline(cur, extra));
  CHECK_FALSE(fs::exists(dir.path / "current.tmp"));
}
