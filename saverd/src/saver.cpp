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
  status::line("itemkey " + item.key);

  if (opts_.socketPath.empty()) return;
  const fs::path dir = fs::path(opts_.socketPath).parent_path();
  const fs::path file = dir / "current";
  const fs::path tmp = dir / "current.tmp";
  std::error_code ec;
  {
    std::ofstream out(tmp, std::ios::trunc);
    out << name << '\n' << item.key << '\n';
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
  pending_ = Pending::None;
  resume_ = false;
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

// One pending request at most (the latest wins); during a fade it waits until the
// phase is Playing again. A pool change that already moved the rotation on (Adopt)
// is a next() in itself.
void Saver::next() {
  if (pending_ != Pending::Adopt) pending_ = Pending::Next;
}

// An Adopt (the current item was hidden) must not be dropped: previous() could
// find nothing to go back to and leave the hidden item playing.
void Saver::previous() {
  if (pending_ != Pending::Adopt) pending_ = Pending::Previous;
}

void Saver::beginNewSession(double tSeconds) {
  start();
  if (!current_ || rotation_.empty()) return;
  // A fade-out in progress (or an adopted pool change) has already advanced the
  // rotation: its current item is the next one to show.
  const bool advanced = phase_ == Phase::FadeOut || pending_ == Pending::Adopt;
  pending_ = Pending::None;
  if (!advanced) rotation_.advanceFresh();
  loadCurrent(tSeconds, true);
}

void Saver::poolChanged(bool currentRemoved) {
  if (!started_) return; // start() loads whatever the rotation holds
  if (rotation_.empty()) {
    exhaust();
    return;
  }
  if (!current_) {
    resume_ = true;
    return;
  }
  // During a fade-out the rotation's current item is the one about to load, so
  // whatever setItems() chose is picked up when the fade ends.
  if (currentRemoved && phase_ != Phase::FadeOut) pending_ = Pending::Adopt;
}

// Picks the next item. MilkDrop -> MilkDrop is loaded right away (projectM blends
// the two); anything else fades the current item out first and loads at its end,
// as a hard cut (loadCurrent), so projectM never blends from a stale preset.
void Saver::beginTransition(double transitionT, Pending action) {
  if (action == Pending::Previous) {
    if (!rotation_.previous()) return;
  } else if (action != Pending::Adopt) {
    rotation_.advance();
  }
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
  if (resume_) {
    resume_ = false;
    pending_ = Pending::None;
    warnedAllFailed_ = false;
    loadCurrent(t, true);
  }
  if (phase_ == Phase::Black) return pixels_.data();

  if (phase_ == Phase::Playing) {
    if (pending_ != Pending::None) {
      const Pending action = pending_;
      pending_ = Pending::None;
      beginTransition(t, action);
    } else if (t - itemStart_ >= opts_.durationSec) {
      beginTransition(std::min(t, itemStart_ + opts_.durationSec), Pending::Next);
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
