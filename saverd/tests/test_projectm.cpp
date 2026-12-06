#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <epoxy/gl.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "audio.hpp"
#include "content.hpp"
#include "gpu.hpp"
#include "options.hpp"
#include "post_process.hpp"
#include "projectm_source.hpp"
#include "shader_source.hpp"

namespace fs = std::filesystem;

namespace {

constexpr int kW = 320;
constexpr int kH = 180;

struct Rig {
  std::unique_ptr<GpuContext> gpu;
  PostProcess post;
  std::string err;

  Rig() {
    gpu = GpuContext::create(kW, kH, err);
    if (!gpu) return;
    if (!post.init(err)) gpu.reset();
  }

  // Sources are destroyed before the context, on this thread.
  std::vector<uint8_t> frame(Source& src, double t, const AudioFrame& audio) {
    src.render(t, audio, gpu->sceneFbo(), kW, kH);
    post.apply(gpu->sceneTexture(), gpu->outputFbo(), kW, kH, 1.f, 1.f);
    std::vector<uint8_t> px(size_t(kW) * kH * 4);
    gpu->readOutput(px.data());
    return px;
  }
};

#define REQUIRE_GPU(rig)                                                                    \
  do {                                                                                      \
    if (!(rig).gpu) {                                                                       \
      std::cerr << "SKIP: GPU unavailable: " << (rig).err << "\n";                          \
      SKIP("GPU unavailable: " + (rig).err);                                                \
    }                                                                                       \
  } while (0)

double lumaStdDev(const std::vector<uint8_t>& px) {
  double sum = 0, sum2 = 0;
  size_t n = px.size() / 4;
  for (size_t i = 0; i < n; ++i) {
    double l = (0.2126 * px[i * 4] + 0.7152 * px[i * 4 + 1] + 0.0722 * px[i * 4 + 2]) / 255.0;
    sum += l;
    sum2 += l * l;
  }
  double mean = sum / n;
  return std::sqrt(std::max(0.0, sum2 / n - mean * mean));
}

double meanAbsDiff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
  double d = 0;
  size_t n = 0;
  for (size_t i = 0; i < a.size(); ++i) {
    if (i % 4 == 3) continue;
    d += std::abs(int(a[i]) - int(b[i])) / 255.0;
    ++n;
  }
  return d / n;
}

AudioFrame syntheticAudio(double t) {
  AudioFrame a;
  for (size_t i = 0; i < kAudioFrames; ++i) {
    double ph = t + double(i) / kSampleRate;
    float s = float(0.5 * std::sin(2 * M_PI * 220.0 * ph) + 0.3 * std::sin(2 * M_PI * 1330.0 * ph));
    a.stereo[i * 2] = s;
    a.stereo[i * 2 + 1] = -s;
  }
  return a;
}

Item milk(const fs::path& p) { return Item{Item::Kind::Milkdrop, p, "milkdrop:" + p.filename().string()}; }

fs::path fixture() { return fs::path(SAVERD_TEST_FIXTURE_DIR) / "presets" / "simple.milk"; }

} // namespace

TEST_CASE("projectM loads and renders fixture preset", "[projectm]") {
  Rig rig;
  REQUIRE_GPU(rig);
  ProjectMSource src(kW, kH, rig.gpu->hasDefaultFramebuffer());
  std::string err;
  REQUIRE(src.load(milk(fixture()), err));
  CHECK(err.empty());

  std::vector<uint8_t> px;
  for (int i = 0; i < 30; ++i) {
    px = rig.frame(src, i / 30.0, syntheticAudio(i * 0.01));
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  CHECK(lumaStdDev(px) > 0.01);
  CHECK(glGetError() == GL_NO_ERROR);
}

TEST_CASE("projectM missing preset fails load", "[projectm]") {
  Rig rig;
  REQUIRE_GPU(rig);
  ProjectMSource src(kW, kH, rig.gpu->hasDefaultFramebuffer());
  std::string err;
  CHECK_FALSE(src.load(milk("/nonexistent/dir/nothing.milk"), err));
  CHECK(err.find("/nonexistent/dir/nothing.milk") != std::string::npos);
  CHECK(err.find("not found") != std::string::npos);
}

TEST_CASE("projectM unparsable preset fails load naming the path", "[projectm]") {
  Rig rig;
  REQUIRE_GPU(rig);
  ProjectMSource src(kW, kH, rig.gpu->hasDefaultFramebuffer());
  fs::path p = fs::temp_directory_path() / "saverd-test-garbage.milk";
  std::ofstream(p) << "[preset00]\nper_frame_1=a = (;\n"; // equation syntax error
  std::string err;
  bool ok = src.load(milk(p), err);
  fs::remove(p);
  CHECK_FALSE(ok);
  CHECK(err.find(p.string()) != std::string::npos);
  CHECK(err.find("failed to load") != std::string::npos);
}

TEST_CASE("projectM failed load keeps the previous preset", "[projectm]") {
  Rig rig;
  REQUIRE_GPU(rig);
  ProjectMSource src(kW, kH, rig.gpu->hasDefaultFramebuffer());
  std::string err;
  REQUIRE(src.load(milk(fixture()), err));
  REQUIRE_FALSE(src.load(milk("/nonexistent/dir/nothing.milk"), err));
  std::vector<uint8_t> px;
  for (int i = 0; i < 30; ++i) {
    px = rig.frame(src, i / 30.0, syntheticAudio(i * 0.01));
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  CHECK(lumaStdDev(px) > 0.01);
}

// load() is a hard cut: the Saver fades through black around it, so projectM
// must not blend from whatever preset it held before (or its idle preset).
// projectM's own blend timing is wall-clock and varies run to run (loadSmooth()
// sometimes shows the old preset for the first frame, sometimes already the new
// one), so only the hard path is asserted, on the mean blue channel: the
// solid_blue fixture is ~175, the waveform fixture and the idle preset are ~4.
TEST_CASE("projectM hard load does not blend from the previous preset", "[projectm]") {
  Rig rig;
  REQUIRE_GPU(rig);
  const fs::path blue = fs::path(SAVERD_TEST_FIXTURE_DIR) / "presets" / "solid_blue.milk";
  std::string err;

  auto meanBlue = [](const std::vector<uint8_t>& px) {
    double sum = 0;
    const size_t n = px.size() / 4;
    for (size_t i = 0; i < n; ++i) sum += px[i * 4 + 2];
    return sum / double(n);
  };

  // First MilkDrop item: projectM holds only its idle preset.
  std::vector<uint8_t> reference;
  {
    ProjectMSource fresh(kW, kH, rig.gpu->hasDefaultFramebuffer());
    REQUIRE(fresh.load(milk(blue), err));
    reference = rig.frame(fresh, 0.0, syntheticAudio(0));
  }
  INFO("reference blue=" << meanBlue(reference));
  CHECK(meanBlue(reference) > 120);

  // A -> B: after A has been on screen for a while.
  ProjectMSource src(kW, kH, rig.gpu->hasDefaultFramebuffer());
  REQUIRE(src.load(milk(fixture()), err));
  std::vector<uint8_t> a;
  for (int i = 0; i < 30; ++i) {
    a = rig.frame(src, i / 30.0, syntheticAudio(i * 0.01));
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  REQUIRE(meanBlue(a) < 60); // A really looks different from B
  REQUIRE(src.load(milk(blue), err));
  const auto b = rig.frame(src, 0.0, syntheticAudio(0));
  INFO("hard-loaded blue=" << meanBlue(b) << " diff=" << meanAbsDiff(b, reference));
  CHECK(meanBlue(b) > 0.7 * meanBlue(reference));
  CHECK(meanAbsDiff(b, reference) < 0.2);
}

TEST_CASE("projectM loadSmooth loads and renders", "[projectm]") {
  Rig rig;
  REQUIRE_GPU(rig);
  ProjectMSource src(kW, kH, rig.gpu->hasDefaultFramebuffer());
  std::string err;
  REQUIRE(src.load(milk(fixture()), err));
  REQUIRE(src.loadSmooth(milk(fs::path(SAVERD_TEST_FIXTURE_DIR) / "presets" / "solid_blue.milk"), err));
  CHECK_FALSE(src.loadSmooth(milk("/nonexistent/dir/nothing.milk"), err));
  CHECK(err.find("not found") != std::string::npos);
  CHECK(rig.frame(src, 0.0, syntheticAudio(0)).size() == size_t(kW) * kH * 4);
}

TEST_CASE("projectM soft cut only from MilkDrop items", "[projectm]") {
  ProjectMSource src(kW, kH, true);
  CHECK(src.softCutFrom(milk("a.milk")));
  CHECK_FALSE(src.softCutFrom(Item{Item::Kind::Shader, "a.glsl", "shader:only/a.glsl"}));
}

TEST_CASE("projectM without a default framebuffer fails load clearly", "[projectm]") {
  ProjectMSource src(kW, kH, false);
  std::string err;
  CHECK_FALSE(src.load(milk(fixture()), err));
  CHECK(err.find("pbuffer-capable EGL config") != std::string::npos);
}

// ShaderSource and PostProcess must not depend on state projectM leaves behind,
// and the projectM blit must not depend on state the previous source left.
TEST_CASE("shader and projectM sources interleave cleanly", "[projectm]") {
  Rig rig;
  REQUIRE_GPU(rig);
  const Item plasma{Item::Kind::Shader, fs::path(SAVERD_SOURCE_SHADER_DIR) / "plasma.glsl", "shader:bundled/plasma.glsl"};
  const std::array<Rgb, 4> palette = Options{}.palette;
  std::string err;

  ShaderSource refSrc(palette);
  REQUIRE(refSrc.load(plasma, err));
  const auto reference = rig.frame(refSrc, 1.0, AudioFrame{});
  REQUIRE(lumaStdDev(reference) > 0.01);

  ProjectMSource pm(kW, kH, rig.gpu->hasDefaultFramebuffer());
  REQUIRE(pm.load(milk(fixture()), err));
  auto pmFrames = [&](int n) {
    std::vector<uint8_t> px;
    for (int i = 0; i < n; ++i) {
      px = rig.frame(pm, i / 30.0, syntheticAudio(i * 0.01));
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return px;
  };

  SECTION("shader -> projectM -> shader") {
    ShaderSource a(palette), b(palette);
    REQUIRE(a.load(plasma, err));
    REQUIRE(b.load(plasma, err));
    rig.frame(a, 0.5, AudioFrame{});
    CHECK(lumaStdDev(pmFrames(10)) > 0.01);
    auto px = rig.frame(b, 1.0, AudioFrame{});
    CHECK(glGetError() == GL_NO_ERROR);
    CHECK(lumaStdDev(px) > 0.01);
    CHECK(meanAbsDiff(px, reference) < 0.002);
  }

  SECTION("projectM -> shader") {
    ShaderSource b(palette);
    REQUIRE(b.load(plasma, err));
    pmFrames(10);
    auto px = rig.frame(b, 1.0, AudioFrame{});
    CHECK(glGetError() == GL_NO_ERROR);
    CHECK(lumaStdDev(px) > 0.01);
    CHECK(meanAbsDiff(px, reference) < 0.002);
  }

  SECTION("shader -> projectM with hostile blit state") {
    ShaderSource a(palette);
    REQUIRE(a.load(plasma, err));
    rig.frame(a, 0.5, AudioFrame{});
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, 4, 4);
    glColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_TRUE);
    glEnable(GL_FRAMEBUFFER_SRGB);
    CHECK(lumaStdDev(pmFrames(10)) > 0.01);
    CHECK(glGetError() == GL_NO_ERROR);
  }
}
