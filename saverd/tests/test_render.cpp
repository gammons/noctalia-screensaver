#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <epoxy/gl.h>

#include <catch2/catch_test_macros.hpp>

#include "audio.hpp"
#include "content.hpp"
#include "gpu.hpp"
#include "options.hpp"
#include "post_process.hpp"
#include "shader_source.hpp"

namespace fs = std::filesystem;

namespace {

constexpr int kW = 320;
constexpr int kH = 180;

std::array<Rgb, 4> testPalette() { return Options{}.palette; }

struct Rig {
  std::unique_ptr<GpuContext> gpu;
  PostProcess post;
  std::string err;

  Rig() {
    gpu = GpuContext::create(kW, kH, err);
    if (!gpu) return;
    if (!post.init(err)) gpu.reset();
  }

  std::vector<uint8_t> frame(Source& src, double t, float brightness = 1.f, float fade = 1.f,
                             const AudioFrame& audio = AudioFrame{}) {
    src.render(t, audio, gpu->sceneFbo(), kW, kH);
    post.apply(gpu->sceneTexture(), gpu->outputFbo(), kW, kH, brightness, fade);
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

fs::path writeTemp(const std::string& name, const std::string& body) {
  fs::path p = fs::temp_directory_path() / ("saverd-test-" + name);
  std::ofstream(p) << body;
  return p;
}

Item shaderItem(const fs::path& p) { return Item{Item::Kind::Shader, p, "shader:only/" + p.filename().string()}; }

} // namespace

TEST_CASE("every bundled shader renders a living frame", "[render]") {
  Rig rig;
  REQUIRE_GPU(rig);

  std::vector<fs::path> files;
  for (auto& e : fs::directory_iterator(SAVERD_SOURCE_SHADER_DIR))
    if (e.path().extension() == ".glsl") files.push_back(e.path());
  std::sort(files.begin(), files.end());
  REQUIRE(files.size() >= 6);

  for (auto& f : files) {
    DYNAMIC_SECTION(f.filename().string()) {
      ShaderSource src(testPalette());
      std::string err;
      REQUIRE(src.load(shaderItem(f), err));
      REQUIRE(err.empty());
      auto f0 = rig.frame(src, 0.0);
      rig.frame(src, 1.0);
      auto f2 = rig.frame(src, 2.0);
      CHECK(lumaStdDev(f0) > 0.01);
      CHECK(lumaStdDev(f2) > 0.01);
      CHECK(meanAbsDiff(f0, f2) > 0.002);
    }
  }
}

// Angle-based shaders (atan) can leave a hard seam along the negative-x ray if a
// term is not 2*pi-periodic; the tunnel once flipped between palette colours
// there. The ray starts at the shader's centre (which may sway a few pixels), so
// scan the row pairs around the horizontal centre line, left of centre. A seam
// shows up as a colour (chromaticity) step along the whole row pair, which smooth
// content, even with bright edges, does not produce.
TEST_CASE("no hard seam left of centre in any bundled shader", "[render]") {
  Rig rig;
  REQUIRE_GPU(rig);

  std::vector<fs::path> files;
  for (auto& e : fs::directory_iterator(SAVERD_SOURCE_SHADER_DIR))
    if (e.path().extension() == ".glsl") files.push_back(e.path());
  std::sort(files.begin(), files.end());
  REQUIRE(files.size() >= 6);

  constexpr int kBand = 16;
  constexpr double kMaxChromaStep = 0.022; // seamed tunnel: >= 0.028; all fixed shaders: <= 0.015
  auto chroma = [](const uint8_t* p) { return (double(p[0]) - p[2]) / (double(p[0]) + p[1] + p[2]); };
  auto bright = [](const uint8_t* p) { return int(p[0]) + p[1] + p[2] >= 30; };

  for (auto& f : files) {
    DYNAMIC_SECTION(f.filename().string()) {
      ShaderSource src(testPalette());
      std::string err;
      REQUIRE(src.load(shaderItem(f), err));
      for (double t : {3.0, 11.0, 22.4, 29.0}) { // 22.4 s: tunnel centre lies on the centre line
        auto px = rig.frame(src, t);
        double worst = 0;
        for (int y = kH / 2 - kBand; y < kH / 2 + kBand; ++y) {
          double sum = 0;
          int n = 0;
          for (int x = kW / 8; x < kW / 2 - kW / 16; ++x) {
            const uint8_t* a = &px[(size_t(y) * kW + x) * 4];
            const uint8_t* b = &px[(size_t(y + 1) * kW + x) * 4];
            if (!bright(a) || !bright(b)) continue;
            sum += std::abs(chroma(a) - chroma(b));
            ++n;
          }
          if (n > 0) worst = std::max(worst, sum / n);
        }
        INFO(f.filename().string() << " t=" << t);
        CHECK(worst < kMaxChromaStep);
      }
    }
  }
}

TEST_CASE("brightness cap holds", "[render]") {
  Rig rig;
  REQUIRE_GPU(rig);
  ShaderSource src(testPalette());
  std::string err;
  REQUIRE(src.load(shaderItem(fs::path(SAVERD_SOURCE_SHADER_DIR) / "plasma.glsl"), err));
  auto px = rig.frame(src, 1.0, 0.5f, 1.f);
  int maxv = 0;
  for (size_t i = 0; i < px.size(); ++i)
    if (i % 4 != 3) maxv = std::max<int>(maxv, px[i]);
  CHECK(maxv <= 129);
  CHECK(maxv > 10);
}

TEST_CASE("fade zero is black", "[render]") {
  Rig rig;
  REQUIRE_GPU(rig);
  ShaderSource src(testPalette());
  std::string err;
  REQUIRE(src.load(shaderItem(fs::path(SAVERD_SOURCE_SHADER_DIR) / "plasma.glsl"), err));
  auto px = rig.frame(src, 1.0, 1.f, 0.f);
  for (size_t i = 0; i < px.size(); i += 4) {
    REQUIRE(px[i] == 0);
    REQUIRE(px[i + 1] == 0);
    REQUIRE(px[i + 2] == 0);
    REQUIRE(px[i + 3] == 255);
  }
}

TEST_CASE("bad shader fails load with message", "[render]") {
  Rig rig;
  REQUIRE_GPU(rig);
  ShaderSource src(testPalette());
  std::string err;
  auto p = writeTemp("bad.glsl", "void mainImage(");
  CHECK_FALSE(src.load(shaderItem(p), err));
  CHECK_FALSE(err.empty());
  fs::remove(p);

  std::string err2;
  CHECK_FALSE(src.load(shaderItem("/nonexistent/shader.glsl"), err2));
  CHECK_FALSE(err2.empty());
}

TEST_CASE("failed load keeps the previous program", "[render]") {
  Rig rig;
  REQUIRE_GPU(rig);
  ShaderSource src(testPalette());
  std::string err;
  REQUIRE(src.load(shaderItem(fs::path(SAVERD_SOURCE_SHADER_DIR) / "plasma.glsl"), err));
  auto p = writeTemp("bad2.glsl", "void mainImage(");
  REQUIRE_FALSE(src.load(shaderItem(p), err));
  fs::remove(p);
  auto px = rig.frame(src, 1.0);
  CHECK(lumaStdDev(px) > 0.01);
}

TEST_CASE("readOutput is top-down", "[render]") {
  Rig rig;
  REQUIRE_GPU(rig);
  ShaderSource src(testPalette());
  std::string err;
  auto p = writeTemp("halves.glsl",
                     "void mainImage(out vec4 c, in vec2 f) {\n"
                     "  c = f.y < iResolution.y * 0.5 ? vec4(1,0,0,1) : vec4(0,0,1,1);\n"
                     "}\n");
  REQUIRE(src.load(shaderItem(p), err));
  fs::remove(p);
  auto px = rig.frame(src, 0.0);
  // first row = top of the image = high GL y = blue
  CHECK(px[0] == 0);
  CHECK(px[2] == 255);
  CHECK(px[3] == 255);
  size_t last = size_t(kH - 1) * kW * 4;
  CHECK(px[last] == 255);
  CHECK(px[last + 2] == 0);
}

TEST_CASE("iFrame counts frames since load and uniforms are fed", "[render]") {
  Rig rig;
  REQUIRE_GPU(rig);
  ShaderSource src(testPalette());
  std::string err;
  // red channel encodes iFrame/255, green = uAudio.x, blue = uPalette[3].b
  auto p = writeTemp("uniforms.glsl",
                     "void mainImage(out vec4 c, in vec2 f) {\n"
                     "  c = vec4(float(iFrame) / 255.0, uAudio.x, uPalette[3].b, 1.0);\n"
                     "}\n");
  REQUIRE(src.load(shaderItem(p), err));
  fs::remove(p);
  AudioFrame a;
  a.bass = 0.5f;
  rig.frame(src, 0.0, 1.f, 1.f, a);
  rig.frame(src, 0.1, 1.f, 1.f, a);
  auto px = rig.frame(src, 0.2, 1.f, 1.f, a);
  CHECK(px[0] == 2);
  CHECK(std::abs(int(px[1]) - 128) <= 1);
  CHECK(std::abs(int(px[2]) - int(std::lround(0x26 / 255.0 * 255))) <= 1);
}

namespace {

// Sets an environment variable for the lifetime of the object.
struct ScopedEnv {
  const char* name;
  ScopedEnv(const char* n, const char* v) : name(n) { setenv(n, v, 1); }
  ~ScopedEnv() { unsetenv(name); }
};

std::vector<uint8_t> plasmaFrame(Rig& rig, double t) {
  ShaderSource src(testPalette());
  std::string err;
  REQUIRE(src.load(shaderItem(fs::path(SAVERD_SOURCE_SHADER_DIR) / "plasma.glsl"), err));
  return rig.frame(src, t);
}

} // namespace

TEST_CASE("default context has a default framebuffer", "[render][gpu]") {
  Rig rig;
  REQUIRE_GPU(rig);
  CHECK(rig.gpu->hasDefaultFramebuffer());
}

TEST_CASE("context without pbuffer renders shaders surfaceless", "[render][gpu]") {
  Rig reference;
  REQUIRE_GPU(reference);
  auto ref = plasmaFrame(reference, 1.0);

  ScopedEnv env("SAVERD_NO_PBUFFER", "1");
  Rig rig;
  REQUIRE_GPU(rig);
  CHECK_FALSE(rig.gpu->hasDefaultFramebuffer());
  auto px = plasmaFrame(rig, 1.0);
  CHECK(lumaStdDev(px) > 0.01);
  CHECK(meanAbsDiff(px, ref) < 0.002);
  CHECK(glGetError() == GL_NO_ERROR);
}

TEST_CASE("GBM platform context renders shaders", "[render][gpu]") {
  ScopedEnv env("SAVERD_FORCE_GBM", "1");
  Rig rig;
  if (!rig.gpu) {
    std::cerr << "SKIP: GBM platform unavailable here: " << rig.err << "\n";
    SKIP("GBM platform unavailable: " + rig.err);
  }
  std::cerr << "GBM context up; hasDefaultFramebuffer=" << rig.gpu->hasDefaultFramebuffer() << "\n";
  auto px = plasmaFrame(rig, 1.0);
  CHECK(lumaStdDev(px) > 0.01);
  CHECK(glGetError() == GL_NO_ERROR);
}

TEST_CASE("shader and post-process ignore leftover GL state", "[render][gpu]") {
  Rig rig;
  REQUIRE_GPU(rig);
  auto ref = plasmaFrame(rig, 1.0);
  plasmaFrame(rig, 2.0); // targets now hold different content, so masked/clipped writes show up

  glEnable(GL_SCISSOR_TEST);
  glScissor(0, 0, 4, 4);
  glEnable(GL_STENCIL_TEST);
  glEnable(GL_FRAMEBUFFER_SRGB);
  glColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_FALSE);
  GLuint sampler = 0;
  glGenSamplers(1, &sampler);
  glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glBindSampler(0, sampler);

  auto px = plasmaFrame(rig, 1.0);
  CHECK(glGetError() == GL_NO_ERROR);
  CHECK(meanAbsDiff(px, ref) < 0.002);

  glBindSampler(0, 0);
  glDeleteSamplers(1, &sampler);
}
