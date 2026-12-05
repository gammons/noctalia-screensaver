#pragma once

#include <string>

#include "audio.hpp"
#include "content.hpp"

// Something that draws a visual into a framebuffer (GL state is the caller's).
class Source {
public:
  virtual ~Source() = default;
  virtual bool load(const Item& item, std::string& err) = 0;
  // tSeconds is relative to the start of the current item.
  virtual void render(double tSeconds, const AudioFrame& audio, unsigned fbo, int w, int h) = 0;
};
