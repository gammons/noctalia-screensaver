#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "audio.hpp"
#include "content.hpp"
#include "gpu.hpp"
#include "options.hpp"
#include "post_process.hpp"
#include "shader_source.hpp"
#include "source.hpp"

// Owns the sources and the post-process pass; rotates items on a timer with a
// fade through black (MilkDrop -> MilkDrop uses projectM's own soft cut).
// Must be destroyed before the GpuContext, on the thread that created it.
class Saver {
public:
  // Throws std::runtime_error when the post-process pass cannot be built.
  // `projectM` may be null (shader-only builds).
  Saver(const Options& options, GpuContext& gpu, Rotation& rotation,
        std::unique_ptr<ShaderSource> shaders, std::unique_ptr<Source> projectM);
  ~Saver();
  Saver(const Saver&) = delete;
  Saver& operator=(const Saver&) = delete;

  // Loads the first item (time origin 0). Called by renderFrame() if needed.
  void start();
  // Starts the transition to the next item at the next frame; a request made
  // during a fade is kept (one at most) and acted on when the fade is over.
  void next();
  // tSeconds: monotonic seconds since the saver started. Returns top-down RGBA,
  // width*height*4 bytes, valid until the next call.
  const uint8_t* renderFrame(double tSeconds, const AudioFrame& audio);
  // The item on screen (null before start() or once every item has failed).
  const Item* currentItem() const { return current_ ? &*current_ : nullptr; }

private:
  enum class Phase { Playing, FadeOut, FadeIn, Black };

  Source* sourceFor(const Item& item) const;
  bool loadCurrent(double switchT, bool fadeIn);
  void exhaust();
  void beginTransition(double transitionT);
  void announce(const Item& item) const;

  Options opts_;
  GpuContext& gpu_;
  Rotation& rotation_;
  std::unique_ptr<ShaderSource> shaders_;
  std::unique_ptr<Source> projectM_;
  PostProcess post_;

  std::vector<uint8_t> pixels_;
  std::optional<Item> current_;
  Phase phase_ = Phase::Playing;
  bool started_ = false;
  bool nextRequested_ = false;
  bool warnedAllFailed_ = false;
  double itemStart_ = 0;
  double phaseStart_ = 0; // start of the current fade
};
