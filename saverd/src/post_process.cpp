#include "post_process.hpp"

#include <epoxy/gl.h>

#include "gpu.hpp"

namespace {

const char* const kFragment =
    "#version 330 core\n"
    "uniform sampler2D uScene;\n"
    "uniform float uGain;\n"
    "out vec4 outColor;\n"
    "void main() {\n"
    "  vec3 c = texelFetch(uScene, ivec2(gl_FragCoord.xy), 0).rgb * uGain;\n"
    "  outColor = vec4(clamp(c, 0.0, 1.0), 1.0);\n"
    "}\n";

} // namespace

PostProcess::~PostProcess() {
  if (program_) glDeleteProgram(program_);
  if (vao_) glDeleteVertexArrays(1, &vao_);
}

bool PostProcess::init(std::string& err) {
  program_ = buildProgram(kFullscreenVertexShader, kFragment, err);
  if (!program_) return false;
  gainLoc_ = glGetUniformLocation(program_, "uGain");
  glUseProgram(program_);
  glUniform1i(glGetUniformLocation(program_, "uScene"), 0);
  glGenVertexArrays(1, &vao_);
  return true;
}

void PostProcess::apply(unsigned srcTexture, unsigned dstFbo, int w, int h, float brightness, float fade) {
  glBindFramebuffer(GL_FRAMEBUFFER, dstFbo);
  glViewport(0, 0, w, h);
  glDisable(GL_BLEND);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glDisable(GL_SCISSOR_TEST);
  glUseProgram(program_);
  glUniform1f(gainLoc_, brightness * fade);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, srcTexture);
  glBindVertexArray(vao_);
  glDrawArrays(GL_TRIANGLES, 0, 3);
}
