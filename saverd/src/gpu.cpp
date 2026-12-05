#include "gpu.hpp"

#include <epoxy/egl.h>
#include <epoxy/gl.h>
#include <fcntl.h>
#include <gbm.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <vector>

const char* const kFullscreenVertexShader =
    "#version 330 core\n"
    "void main() {\n"
    "  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
    "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

namespace {

constexpr const char* kRenderNode = "/dev/dri/renderD128";

std::string eglErrorName() {
  switch (eglGetError()) {
  case EGL_SUCCESS: return "EGL_SUCCESS";
  case EGL_NOT_INITIALIZED: return "EGL_NOT_INITIALIZED";
  case EGL_BAD_ACCESS: return "EGL_BAD_ACCESS";
  case EGL_BAD_ALLOC: return "EGL_BAD_ALLOC";
  case EGL_BAD_ATTRIBUTE: return "EGL_BAD_ATTRIBUTE";
  case EGL_BAD_CONFIG: return "EGL_BAD_CONFIG";
  case EGL_BAD_CONTEXT: return "EGL_BAD_CONTEXT";
  case EGL_BAD_DISPLAY: return "EGL_BAD_DISPLAY";
  case EGL_BAD_MATCH: return "EGL_BAD_MATCH";
  case EGL_BAD_PARAMETER: return "EGL_BAD_PARAMETER";
  case EGL_BAD_NATIVE_WINDOW: return "EGL_BAD_NATIVE_WINDOW";
  default: return "EGL error";
  }
}

// Test hooks: SAVERD_FORCE_GBM=1 skips the surfaceless platform, SAVERD_NO_PBUFFER=1
// skips the pbuffer config (context stays surfaceless).
bool envFlag(const char* name) {
  const char* v = std::getenv(name);
  return v && *v && std::strcmp(v, "0") != 0;
}

bool hasExtension(const char* list, const char* name) {
  if (!list) return false;
  size_t n = std::strlen(name);
  for (const char* p = list; (p = std::strstr(p, name)); p += n)
    if ((p == list || p[-1] == ' ') && (p[n] == ' ' || p[n] == '\0')) return true;
  return false;
}

unsigned compile(unsigned type, const std::string& src, std::string& err) {
  unsigned sh = glCreateShader(type);
  const char* s = src.c_str();
  glShaderSource(sh, 1, &s, nullptr);
  glCompileShader(sh);
  int ok = 0;
  glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    int len = 0;
    glGetShaderiv(sh, GL_INFO_LOG_LENGTH, &len);
    std::string log(size_t(std::max(len, 1)), '\0');
    glGetShaderInfoLog(sh, len, nullptr, log.data());
    log.resize(std::strlen(log.c_str()));
    err = (type == GL_VERTEX_SHADER ? "vertex shader: " : "fragment shader: ") + log;
    if (log.empty()) err += "compile failed";
    glDeleteShader(sh);
    return 0;
  }
  return sh;
}

} // namespace

unsigned buildProgram(const std::string& vertexSrc, const std::string& fragmentSrc, std::string& err) {
  unsigned vs = compile(GL_VERTEX_SHADER, vertexSrc, err);
  if (!vs) return 0;
  unsigned fs = compile(GL_FRAGMENT_SHADER, fragmentSrc, err);
  if (!fs) {
    glDeleteShader(vs);
    return 0;
  }
  unsigned prog = glCreateProgram();
  glAttachShader(prog, vs);
  glAttachShader(prog, fs);
  glLinkProgram(prog);
  glDeleteShader(vs);
  glDeleteShader(fs);
  int ok = 0;
  glGetProgramiv(prog, GL_LINK_STATUS, &ok);
  if (!ok) {
    int len = 0;
    glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &len);
    std::string log(size_t(std::max(len, 1)), '\0');
    glGetProgramInfoLog(prog, len, nullptr, log.data());
    log.resize(std::strlen(log.c_str()));
    err = "link: " + (log.empty() ? std::string("failed") : log);
    glDeleteProgram(prog);
    return 0;
  }
  return prog;
}

void resetDrawState() {
  glDisable(GL_BLEND);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_STENCIL_TEST);
  glDisable(GL_CULL_FACE);
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_FRAMEBUFFER_SRGB);
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  glActiveTexture(GL_TEXTURE0);
  glBindSampler(0, 0);
}

bool GpuContext::openDisplay(std::string& err) {
  auto getPlatformDisplay =
      reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
  if (!getPlatformDisplay) {
    err = "eglGetPlatformDisplayEXT unavailable (EGL_EXT_platform_base missing)";
    return false;
  }
  const char* clientExts = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);

  std::string surfacelessErr = "EGL_MESA_platform_surfaceless not offered";
  if (envFlag("SAVERD_FORCE_GBM")) {
    surfacelessErr = "surfaceless platform skipped (SAVERD_FORCE_GBM)";
  } else if (hasExtension(clientExts, "EGL_MESA_platform_surfaceless")) {
    EGLDisplay d = getPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    EGLint major = 0, minor = 0;
    if (d != EGL_NO_DISPLAY && eglInitialize(d, &major, &minor)) {
      display_ = d;
      return true;
    }
    surfacelessErr = "surfaceless platform init failed: " + eglErrorName();
  }

  if (!hasExtension(clientExts, "EGL_KHR_platform_gbm") && !hasExtension(clientExts, "EGL_MESA_platform_gbm")) {
    err = surfacelessErr + "; EGL GBM platform not offered";
    return false;
  }
  gbmFd_ = open(kRenderNode, O_RDWR | O_CLOEXEC);
  if (gbmFd_ < 0) {
    err = surfacelessErr + "; cannot open " + kRenderNode + ": " + std::strerror(errno);
    return false;
  }
  gbmDevice_ = gbm_create_device(gbmFd_);
  if (!gbmDevice_) {
    err = surfacelessErr + "; gbm_create_device failed on " + kRenderNode;
    return false;
  }
  EGLDisplay d = getPlatformDisplay(EGL_PLATFORM_GBM_KHR, gbmDevice_, nullptr);
  EGLint major = 0, minor = 0;
  if (d == EGL_NO_DISPLAY || !eglInitialize(d, &major, &minor)) {
    err = surfacelessErr + "; GBM platform init failed: " + eglErrorName();
    return false;
  }
  display_ = d;
  return true;
}

bool GpuContext::makeTarget(unsigned& fbo, unsigned& tex, std::string& err) {
  glGenTextures(1, &tex);
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w_, h_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glGenFramebuffers(1, &fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
  GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
  if (st != GL_FRAMEBUFFER_COMPLETE) {
    err = "framebuffer incomplete (0x" + std::to_string(st) + ")";
    return false;
  }
  return true;
}

std::unique_ptr<GpuContext> GpuContext::create(int w, int h, std::string& err) {
  if (w < 1 || h < 1) {
    err = "invalid render size";
    return nullptr;
  }
  std::unique_ptr<GpuContext> g(new GpuContext());
  g->w_ = w;
  g->h_ = h;

  if (!g->openDisplay(err)) return nullptr;
  EGLDisplay dpy = g->display_;

  if (!eglBindAPI(EGL_OPENGL_API)) {
    err = "eglBindAPI(EGL_OPENGL_API) failed: " + eglErrorName();
    return nullptr;
  }
  const char* dpyExts = eglQueryString(dpy, EGL_EXTENSIONS);
  if (!hasExtension(dpyExts, "EGL_KHR_surfaceless_context")) {
    err = "EGL_KHR_surfaceless_context not supported";
    return nullptr;
  }

  // Preferably current on a pbuffer: it gives the context a default framebuffer
  // (FB 0), which libprojectM 4.1 always renders its final pass into. Some
  // platforms (e.g. Mesa GBM) offer no pbuffer configs; then the context is
  // current surfaceless, as before, and hasDefaultFramebuffer() is false.
  EGLConfig cfg = nullptr;
  EGLSurface pbuffer = EGL_NO_SURFACE;
  if (!envFlag("SAVERD_NO_PBUFFER")) {
    const EGLint pbCfgAttribs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                                   EGL_RED_SIZE,        8,              EGL_GREEN_SIZE,   8,
                                   EGL_BLUE_SIZE,       8,              EGL_ALPHA_SIZE,   8,
                                   EGL_NONE};
    EGLConfig pbCfg = nullptr;
    EGLint nCfg = 0;
    if (eglChooseConfig(dpy, pbCfgAttribs, &pbCfg, 1, &nCfg) && nCfg >= 1) {
      const EGLint pbAttribs[] = {EGL_WIDTH, w, EGL_HEIGHT, h, EGL_NONE};
      pbuffer = eglCreatePbufferSurface(dpy, pbCfg, pbAttribs);
      if (pbuffer != EGL_NO_SURFACE) cfg = pbCfg;
    }
  }
  if (pbuffer == EGL_NO_SURFACE) {
    const EGLint cfgAttribs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_SURFACE_TYPE, 0, EGL_NONE};
    EGLint nCfg = 0;
    if (!eglChooseConfig(dpy, cfgAttribs, &cfg, 1, &nCfg) || nCfg < 1) {
      // Some drivers refuse EGL_SURFACE_TYPE 0; a surfaceless context may use any config.
      const EGLint relaxed[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE};
      if (!eglChooseConfig(dpy, relaxed, &cfg, 1, &nCfg) || nCfg < 1) {
        err = "no usable EGL config: " + eglErrorName();
        return nullptr;
      }
    }
  }
  g->surface_ = pbuffer == EGL_NO_SURFACE ? nullptr : pbuffer;

  const EGLint ctxAttribs[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3,
                               EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
  EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctxAttribs);
  if (ctx == EGL_NO_CONTEXT) {
    err = "cannot create OpenGL 3.3 core context: " + eglErrorName();
    return nullptr;
  }
  g->context_ = ctx;
  if (!eglMakeCurrent(dpy, pbuffer, pbuffer, ctx)) {
    err = std::string("eglMakeCurrent (") + (pbuffer == EGL_NO_SURFACE ? "surfaceless" : "pbuffer") +
          ") failed: " + eglErrorName();
    return nullptr;
  }

  if (!g->makeTarget(g->sceneFbo_, g->sceneTex_, err)) return nullptr;
  if (!g->makeTarget(g->outFbo_, g->outTex_, err)) return nullptr;
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  return g;
}

GpuContext::~GpuContext() {
  if (display_) {
    auto dpy = static_cast<EGLDisplay>(display_);
    if (context_) {
      EGLSurface surf = surface_ ? static_cast<EGLSurface>(surface_) : EGL_NO_SURFACE;
      eglMakeCurrent(dpy, surf, surf, static_cast<EGLContext>(context_));
      if (outFbo_) glDeleteFramebuffers(1, &outFbo_);
      if (outTex_) glDeleteTextures(1, &outTex_);
      if (sceneFbo_) glDeleteFramebuffers(1, &sceneFbo_);
      if (sceneTex_) glDeleteTextures(1, &sceneTex_);
      eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
      eglDestroyContext(dpy, static_cast<EGLContext>(context_));
    }
    if (surface_) eglDestroySurface(dpy, static_cast<EGLSurface>(surface_));
    eglTerminate(dpy);
  }
  if (gbmDevice_) gbm_device_destroy(static_cast<gbm_device*>(gbmDevice_));
  if (gbmFd_ >= 0) close(gbmFd_);
}

void GpuContext::readOutput(uint8_t* rgbaTopDown) {
  glBindFramebuffer(GL_READ_FRAMEBUFFER, outFbo_);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, w_, h_, GL_RGBA, GL_UNSIGNED_BYTE, rgbaTopDown);

  const size_t stride = size_t(w_) * 4;
  std::vector<uint8_t> row(stride);
  for (int y = 0; y < h_ / 2; ++y) {
    uint8_t* top = rgbaTopDown + y * stride;
    uint8_t* bottom = rgbaTopDown + size_t(h_ - 1 - y) * stride;
    std::memcpy(row.data(), top, stride);
    std::memcpy(top, bottom, stride);
    std::memcpy(bottom, row.data(), stride);
  }
  for (size_t i = 3; i < stride * h_; i += 4) rgbaTopDown[i] = 255;
}
