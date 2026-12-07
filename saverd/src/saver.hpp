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
  // Starts the transition to the next item at the next frame. next(), previous()
  // and a pool change that removed the current item share one pending slot: a
  // request made during a fade is kept (one at most, the latest wins) and acted
  // on when the fade is over.
  void next();
  // Like next(), towards the item shown before (Rotation::previous()). Does
  // nothing when there is no earlier item, and never replaces the switch away from
  // a hidden item (the pending pool-change request).
  void previous();
  // The first frame after a long gap: switches at once (no fade-out) to a freshly
  // drawn item, never one replayed from the forward stack; fades it in from black
  // from `tSeconds` and restarts the item clock.
  // A fade in progress is cancelled. Does nothing when there is nothing to show.
  void beginNewSession(double tSeconds);
  // Call after Rotation::setItems(); `currentRemoved` is its return value. An
  // empty pool goes black (warning once per empty period); a removed current item
  // is replaced like next(); a pool that is non-empty again resumes with a fade-in.
  void poolChanged(bool currentRemoved);
  // tSeconds: monotonic seconds since the saver started. Returns top-down RGBA,
  // width*height*4 bytes, valid until the next call.
  const uint8_t* renderFrame(double tSeconds, const AudioFrame& audio);
  // The item on screen (null before start() or once every item has failed).
  const Item* currentItem() const { return current_ ? &*current_ : nullptr; }

private:
  enum class Phase { Playing, FadeOut, FadeIn, Black };
  // Adopt: the rotation already moved on (pool change); fade to its current item.
  enum class Pending { None, Next, Previous, Adopt };

  Source* sourceFor(const Item& item) const;
  bool loadCurrent(double switchT, bool fadeIn);
  void exhaust();
  void beginTransition(double transitionT, Pending action);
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
  Pending pending_ = Pending::None;
  bool resume_ = false; // pool is playable again after an empty period
  bool warnedAllFailed_ = false;
  double itemStart_ = 0;
  double phaseStart_ = 0; // start of the current fade
};
