#include <algorithm>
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
#include "post_process.hpp"
#include "projectm_source.hpp"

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

Item milk(const fs::path& p) { return Item{Item::Kind::Milkdrop, p}; }

fs::path fixture() { return fs::path(SAVERD_TEST_FIXTURE_DIR) / "presets" / "simple.milk"; }

} // namespace

TEST_CASE("projectM loads and renders fixture preset", "[projectm]") {
  Rig rig;
  REQUIRE_GPU(rig);
  ProjectMSource src(kW, kH);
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
  ProjectMSource src(kW, kH);
  std::string err;
  CHECK_FALSE(src.load(milk("/nonexistent/dir/nothing.milk"), err));
  CHECK(err.find("/nonexistent/dir/nothing.milk") != std::string::npos);
  CHECK(err.find("not found") != std::string::npos);
}

TEST_CASE("projectM unparsable preset fails load naming the path", "[projectm]") {
  Rig rig;
  REQUIRE_GPU(rig);
  ProjectMSource src(kW, kH);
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
  ProjectMSource src(kW, kH);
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

TEST_CASE("projectM soft cut only from MilkDrop items", "[projectm]") {
  ProjectMSource src(kW, kH);
  CHECK(src.softCutFrom(milk("a.milk")));
  CHECK_FALSE(src.softCutFrom(Item{Item::Kind::Shader, "a.glsl"}));
}
