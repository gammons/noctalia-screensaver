#pragma once

#include <array>
#include <string>

#include "options.hpp"
#include "source.hpp"

// Shadertoy-style fragment shader. The file defines
//   void mainImage(out vec4 fragColor, in vec2 fragCoord)
// and gets a prelude (version, uniforms, output) prepended.
class ShaderSource : public Source {
public:
  explicit ShaderSource(std::array<Rgb, 4> palette) : palette_(palette) {}
  ~ShaderSource() override;
  ShaderSource(const ShaderSource&) = delete;
  ShaderSource& operator=(const ShaderSource&) = delete;

  // On failure err holds the GL info log (or I/O error) and the previously
  // loaded program, if any, stays in use.
  bool load(const Item& item, std::string& err) override;
  void render(double tSeconds, const AudioFrame& audio, unsigned fbo, int w, int h) override;

private:
  struct Uniforms {
    int time = -1, resolution = -1, frame = -1, audio = -1, palette = -1;
  };

  std::array<Rgb, 4> palette_;
  unsigned program_ = 0, vao_ = 0;
  Uniforms u_;
  int frame_ = 0;
};
