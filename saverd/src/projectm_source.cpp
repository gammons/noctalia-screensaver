#include "projectm_source.hpp"

#include <epoxy/gl.h>
#include <projectM-4/projectM.h>

#include <filesystem>

#include "gpu.hpp"

namespace {

constexpr double kSoftCutSeconds = 3.0;

void onSwitchFailed(const char* /*filename*/, const char* message, void* user) {
  auto* failure = static_cast<std::string*>(user);
  *failure = (message && *message) ? message : "preset failed to load";
}

} // namespace

ProjectMSource::~ProjectMSource() {
  if (pm_) projectm_destroy(pm_);
}

bool ProjectMSource::ensureInstance(std::string& err) {
  if (pm_) return true;
  pm_ = projectm_create();
  if (!pm_) {
    err = "projectm_create failed (no usable OpenGL context?)";
    return false;
  }
  projectm_set_window_size(pm_, size_t(w_), size_t(h_));
  projectm_set_preset_locked(pm_, true);
  projectm_set_hard_cut_enabled(pm_, false);
  projectm_set_soft_cut_duration(pm_, kSoftCutSeconds);
  projectm_set_preset_switch_failed_event_callback(pm_, onSwitchFailed, &failure_);
  return true;
}

bool ProjectMSource::load(const Item& item, std::string& err) { return loadPreset(item, false, err); }

bool ProjectMSource::loadSmooth(const Item& item, std::string& err) { return loadPreset(item, true, err); }

bool ProjectMSource::loadPreset(const Item& item, bool smooth, std::string& err) {
  if (!hasDefaultFramebuffer_) {
    err = "projectM requires a pbuffer-capable EGL config; MilkDrop unavailable on this GPU/driver";
    return false;
  }
  if (!ensureInstance(err)) return false;

  std::error_code ec;
  if (!std::filesystem::is_regular_file(item.path, ec)) {
    err = "preset not found: " + item.path.string();
    return false;
  }

  const std::string dir = item.path.parent_path().string();
  const char* searchPaths[] = {dir.c_str()};
  projectm_set_texture_search_paths(pm_, searchPaths, 1);

  failure_.clear();
  projectm_load_preset_file(pm_, item.path.c_str(), smooth);
  if (!failure_.empty()) {
    err = "projectM failed to load preset: " + item.path.string() + " (" + failure_ + ")";
    failure_.clear();
    return false;
  }
  err.clear();
  return true;
}

void ProjectMSource::render(double /*tSeconds*/, const AudioFrame& audio, unsigned fbo, int w, int h) {
  if (!pm_) return;
  if (w != w_ || h != h_) {
    w_ = w;
    h_ = h;
    projectm_set_window_size(pm_, size_t(w), size_t(h));
  }
  projectm_pcm_add_float(pm_, audio.stereo.data(), unsigned(kAudioFrames), PROJECTM_STEREO);
  // projectM 4.1 always draws its final pass into the default framebuffer
  // (the context's pbuffer), so render there and blit into the target. Both
  // have a bottom-left origin, so no flip is needed.
  resetDrawState();
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, w, h);
  projectm_opengl_render_frame(pm_);

  // Blits honour scissor, colour mask and sRGB state, which projectM may have changed.
  resetDrawState();
  glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
  glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
}
