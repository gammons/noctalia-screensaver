#include "saver.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include "status.hpp"

namespace fs = std::filesystem;

namespace {

constexpr double kFadeSeconds = 0.75;

float ramp(double elapsed) { return static_cast<float>(std::clamp(elapsed / kFadeSeconds, 0.0, 1.0)); }

} // namespace

Saver::Saver(const Options& options, GpuContext& gpu, Rotation& rotation,
             std::unique_ptr<ShaderSource> shaders, std::unique_ptr<Source> projectM)
    : opts_(options),
      gpu_(gpu),
      rotation_(rotation),
      shaders_(std::move(shaders)),
      projectM_(std::move(projectM)) {
  std::string err;
  if (!post_.init(err)) throw std::runtime_error("post-process init failed: " + err);
  pixels_.assign(static_cast<size_t>(gpu_.width()) * static_cast<size_t>(gpu_.height()) * 4, 0);
}

Saver::~Saver() = default;

Source* Saver::sourceFor(const Item& item) const {
  return item.kind == Item::Kind::Milkdrop ? projectM_.get() : shaders_.get();
}

void Saver::announce(const Item& item) const {
  const std::string name = item.name();
  status::line(std::string("item ") + (item.kind == Item::Kind::Milkdrop ? "milkdrop " : "shader ") + name);

  if (opts_.socketPath.empty()) return;
  const fs::path dir = fs::path(opts_.socketPath).parent_path();
  const fs::path file = dir / "current";
  const fs::path tmp = dir / "current.tmp";
  std::error_code ec;
  {
    std::ofstream out(tmp, std::ios::trunc);
    out << name << '\n';
    if (!out) {
      status::diag("saverd: cannot write " + tmp.string());
      return;
    }
  }
  fs::rename(tmp, file, ec);
  if (ec) status::diag("saverd: cannot update " + file.string() + ": " + ec.message());
}

void Saver::exhaust() {
  current_.reset();
  phase_ = Phase::Black;
  std::fill(pixels_.begin(), pixels_.end(), uint8_t{0});
  for (size_t i = 3; i < pixels_.size(); i += 4) pixels_[i] = 255;
  if (!warnedAllFailed_) {
    warnedAllFailed_ = true;
    status::line("warn item-failed all");
  }
}

// Loads rotation_.current(), skipping items that fail until one loads or none are left.
bool Saver::loadCurrent(double switchT, bool fadeIn) {
  for (;;) {
    const Item item = rotation_.current();
    Source* src = sourceFor(item);
    std::string err = "no renderer for this item kind";
    if (src && src->load(item, err)) {
      current_ = item;
      itemStart_ = switchT;
      phase_ = fadeIn ? Phase::FadeIn : Phase::Playing;
      phaseStart_ = switchT;
      announce(item);
      return true;
    }
    status::diag("saverd: " + item.path.string() + ": " + err);
    status::line("warn item-failed " + item.name());
    if (!rotation_.markFailedAndAdvance()) {
      exhaust();
      return false;
    }
  }
}

void Saver::start() {
  if (started_) return;
  started_ = true;
  if (rotation_.empty()) {
    exhaust();
    return;
  }
  loadCurrent(0.0, false);
}

// One pending request at most; during a fade it waits until the phase is Playing again.
void Saver::next() { nextRequested_ = true; }

// Picks the next item. MilkDrop -> MilkDrop is loaded right away (projectM blends
// the two); anything else fades the current item out first and loads at its end,
// as a hard cut (loadCurrent), so projectM never blends from a stale preset.
void Saver::beginTransition(double transitionT) {
  rotation_.advance();
  for (;;) {
    const Item pending = rotation_.current();
    const bool softCut = current_ && current_->kind == Item::Kind::Milkdrop &&
                         pending.kind == Item::Kind::Milkdrop && projectM_;
    if (!softCut) {
      phase_ = Phase::FadeOut;
      phaseStart_ = transitionT;
      return;
    }
    std::string err;
    if (projectM_->loadSmooth(pending, err)) {
      current_ = pending;
      itemStart_ = transitionT;
      phase_ = Phase::Playing;
      announce(pending);
      return;
    }
    status::diag("saverd: " + pending.path.string() + ": " + err);
    status::line("warn item-failed " + pending.name());
    if (!rotation_.markFailedAndAdvance()) {
      exhaust();
      return;
    }
  }
}

const uint8_t* Saver::renderFrame(double t, const AudioFrame& audio) {
  start();
  if (phase_ == Phase::Black) return pixels_.data();

  if (phase_ == Phase::Playing) {
    if (nextRequested_) {
      nextRequested_ = false;
      beginTransition(t);
    } else if (t - itemStart_ >= opts_.durationSec) {
      beginTransition(std::min(t, itemStart_ + opts_.durationSec));
    }
  }

  if (phase_ == Phase::FadeOut && t - phaseStart_ >= kFadeSeconds) {
    // Normally the fade-out's own end; after a long gap, no earlier than one fade ago.
    loadCurrent(std::max(phaseStart_ + kFadeSeconds, t - kFadeSeconds), true);
  }
  if (phase_ == Phase::Black) return pixels_.data();

  float fade = 1.f;
  if (phase_ == Phase::FadeOut) {
    fade = 1.f - ramp(t - phaseStart_);
  } else if (phase_ == Phase::FadeIn) {
    fade = ramp(t - phaseStart_);
    if (t - phaseStart_ >= kFadeSeconds) phase_ = Phase::Playing;
  }

  Source* src = sourceFor(*current_);
  src->render(std::max(0.0, t - itemStart_), audio, gpu_.sceneFbo(), gpu_.width(), gpu_.height());
  post_.apply(gpu_.sceneTexture(), gpu_.outputFbo(), gpu_.width(), gpu_.height(), opts_.maxBrightness, fade);
  gpu_.readOutput(pixels_.data());
  return pixels_.data();
}
