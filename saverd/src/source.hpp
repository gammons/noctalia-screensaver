#pragma once

#include <string>

#include "audio.hpp"
#include "content.hpp"

// True when saverd was built with libprojectM (MilkDrop presets).
#ifdef SAVERD_WITH_PROJECTM
constexpr bool kHaveProjectM = true;
#else
constexpr bool kHaveProjectM = false;
#endif

// Something that draws a visual into a framebuffer (GL state is the caller's).
class Source {
public:
  virtual ~Source() = default;
  virtual bool load(const Item& item, std::string& err) = 0;
  // Like load(), but a source that can blend from its previous item does so
  // (MilkDrop -> MilkDrop). Others just load.
  virtual bool loadSmooth(const Item& item, std::string& err) { return load(item, err); }
  // tSeconds is relative to the start of the current item.
  virtual void render(double tSeconds, const AudioFrame& audio, unsigned fbo, int w, int h) = 0;
};
