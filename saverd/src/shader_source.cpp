#include "shader_source.hpp"

#include <epoxy/gl.h>

#include <fstream>
#include <iterator>
#include <utility>

#include "gpu.hpp"

namespace {

const char* const kPrelude =
    "#version 330 core\n"
    "uniform float iTime;\n"
    "uniform vec3 iResolution;\n"
    "uniform int iFrame;\n"
    "uniform vec4 uAudio;\n"
    "uniform vec3 uPalette[4];\n"
    "#line 1\n";

const char* const kEpilogue =
    "\nout vec4 saverd_FragColor;\n"
    "void main() { mainImage(saverd_FragColor, gl_FragCoord.xy); saverd_FragColor.a = 1.0; }\n";

} // namespace

ShaderSource::~ShaderSource() {
  if (program_) glDeleteProgram(program_);
  if (vao_) glDeleteVertexArrays(1, &vao_);
}

bool ShaderSource::load(const Item& item, std::string& err) {
  std::ifstream in(item.path, std::ios::binary);
  if (!in) {
    err = "cannot read " + item.path.string();
    return false;
  }
  std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

  unsigned prog = buildProgram(kFullscreenVertexShader, kPrelude + body + kEpilogue, err);
  if (!prog) return false;

  if (program_) glDeleteProgram(program_);
  program_ = prog;
  u_.time = glGetUniformLocation(prog, "iTime");
  u_.resolution = glGetUniformLocation(prog, "iResolution");
  u_.frame = glGetUniformLocation(prog, "iFrame");
  u_.audio = glGetUniformLocation(prog, "uAudio");
  u_.palette = glGetUniformLocation(prog, "uPalette");
  if (!vao_) glGenVertexArrays(1, &vao_);
  frame_ = 0;
  err.clear();
  return true;
}

void ShaderSource::render(double tSeconds, const AudioFrame& audio, unsigned fbo, int w, int h) {
  if (!program_) return;
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glViewport(0, 0, w, h);
  glDisable(GL_BLEND);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glDisable(GL_SCISSOR_TEST);
  glUseProgram(program_);
  glUniform1f(u_.time, float(tSeconds));
  glUniform3f(u_.resolution, float(w), float(h), 1.0f);
  glUniform1i(u_.frame, frame_);
  glUniform4f(u_.audio, audio.bass, audio.mid, audio.treble, audio.level);
  float pal[12];
  for (int i = 0; i < 4; ++i) {
    pal[i * 3 + 0] = palette_[i].r;
    pal[i * 3 + 1] = palette_[i].g;
    pal[i * 3 + 2] = palette_[i].b;
  }
  glUniform3fv(u_.palette, 4, pal);
  glBindVertexArray(vao_);
  glDrawArrays(GL_TRIANGLES, 0, 3);
  ++frame_;
}
