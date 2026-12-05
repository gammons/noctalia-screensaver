#pragma once

#include <cstdint>
#include <memory>
#include <string>

// Headless OpenGL 3.3 core context (no window; current on a w×h pbuffer, which
// is its default framebuffer) with an offscreen scene target that sources render into and an output target for post-process.
// The context is made current on the creating thread.
class GpuContext {
public:
  // Surfaceless Mesa platform, falling back to GBM on /dev/dri/renderD128.
  // Returns nullptr and fills err on failure.
  static std::unique_ptr<GpuContext> create(int w, int h, std::string& err);
  ~GpuContext();
  GpuContext(const GpuContext&) = delete;
  GpuContext& operator=(const GpuContext&) = delete;

  int width() const { return w_; }
  int height() const { return h_; }
  unsigned sceneFbo() const { return sceneFbo_; }
  unsigned sceneTexture() const { return sceneTex_; }
  unsigned outputFbo() const { return outFbo_; }

  // Reads the output target into rgbaTopDown (width*height*4 bytes), rows
  // flipped so the first row is the top of the image; alpha forced to 255.
  void readOutput(uint8_t* rgbaTopDown);

private:
  GpuContext() = default;
  bool openDisplay(std::string& err);
  bool makeTarget(unsigned& fbo, unsigned& tex, std::string& err);

  void* display_ = nullptr; // EGLDisplay
  void* context_ = nullptr; // EGLContext
  void* surface_ = nullptr; // EGLSurface (pbuffer, the context's default framebuffer)
  int gbmFd_ = -1;
  void* gbmDevice_ = nullptr;
  int w_ = 0, h_ = 0;
  unsigned sceneFbo_ = 0, sceneTex_ = 0, outFbo_ = 0, outTex_ = 0;
};

// Vertex shader drawing one oversized triangle from gl_VertexID (needs a bound VAO).
extern const char* const kFullscreenVertexShader;

// Compiles and links a program; returns 0 and fills err (with the GL info log) on failure.
unsigned buildProgram(const std::string& vertexSrc, const std::string& fragmentSrc, std::string& err);
