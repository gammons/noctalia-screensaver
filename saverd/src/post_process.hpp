#pragma once

#include <string>

// Final pass: dst = clamp(src * brightness * fade, 0, 1), alpha 1.
class PostProcess {
public:
  PostProcess() = default;
  ~PostProcess();
  PostProcess(const PostProcess&) = delete;
  PostProcess& operator=(const PostProcess&) = delete;

  bool init(std::string& err);
  void apply(unsigned srcTexture, unsigned dstFbo, int w, int h, float brightness, float fade);

private:
  unsigned program_ = 0, vao_ = 0;
  int gainLoc_ = -1;
};
