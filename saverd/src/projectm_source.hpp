#pragma once

#include <string>

#include "source.hpp"

struct projectm;

// MilkDrop presets through libprojectM 4. One persistent projectM instance,
// created on the first load() (a GL context must be current then and for every
// later call, and the object must be destroyed on that same thread, before the
// context). projectM animates on wall-clock time, so render() ignores tSeconds.
class ProjectMSource : public Source {
public:
  // hasDefaultFramebuffer is GpuContext::hasDefaultFramebuffer(): projectM 4.1
  // renders into framebuffer 0, so without one load() fails with a clear message.
  ProjectMSource(int w, int h, bool hasDefaultFramebuffer)
      : w_(w), h_(h), hasDefaultFramebuffer_(hasDefaultFramebuffer) {}
  ~ProjectMSource() override;
  ProjectMSource(const ProjectMSource&) = delete;
  ProjectMSource& operator=(const ProjectMSource&) = delete;

  // Hard cut: the preset replaces the previous one (or projectM's idle preset)
  // at once. On failure err holds projectM's message and the previous preset
  // stays on screen.
  bool load(const Item& item, std::string& err) override;
  // Same, but projectM blends from the previous preset over its soft-cut duration.
  bool loadSmooth(const Item& item, std::string& err) override;
  void render(double tSeconds, const AudioFrame& audio, unsigned fbo, int w, int h) override;

  // True when switching from `previous` is a projectM soft cut, so the caller
  // can skip its fade through black.
  bool softCutFrom(const Item& previous) const { return previous.kind == Item::Kind::Milkdrop; }

private:
  bool ensureInstance(std::string& err);
  bool loadPreset(const Item& item, bool smooth, std::string& err);

  int w_, h_;
  bool hasDefaultFramebuffer_;
  projectm* pm_ = nullptr;
  std::string failure_; // set by the preset-switch-failed callback during load()
};
