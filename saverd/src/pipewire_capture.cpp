#include "pipewire_capture.hpp"

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

#include <algorithm>
#include <cstdio>
#include <mutex>
#include <vector>

#include "audio.hpp"

namespace {

constexpr size_t kRingFrames = kSampleRate; // 1 s
constexpr size_t kChannels = 2;

} // namespace

struct PipeWireCapture::Impl {
  pw_thread_loop* loop = nullptr;
  pw_stream* stream = nullptr;
  spa_hook streamListener{};

  std::mutex ringMutex;
  std::vector<float> ring = std::vector<float>(kRingFrames * kChannels, 0.f);
  size_t writeFrame = 0; // next frame slot to write
  size_t filled = 0;     // valid frames, <= kRingFrames

  void push(const float* data, size_t frames) {
    std::lock_guard lock(ringMutex);
    if (frames > kRingFrames) {
      data += (frames - kRingFrames) * kChannels;
      frames = kRingFrames;
    }
    const size_t first = std::min(frames, kRingFrames - writeFrame);
    std::copy_n(data, first * kChannels, ring.begin() + writeFrame * kChannels);
    std::copy_n(data + first * kChannels, (frames - first) * kChannels, ring.begin());
    writeFrame = (writeFrame + frames) % kRingFrames;
    filled = std::min(kRingFrames, filled + frames);
  }

  void clear() {
    std::lock_guard lock(ringMutex);
    writeFrame = 0;
    filled = 0;
  }

  static void onProcess(void* userdata) {
    auto* self = static_cast<Impl*>(userdata);
    pw_buffer* b = pw_stream_dequeue_buffer(self->stream);
    if (!b)
      return;
    const spa_data& d = b->buffer->datas[0];
    if (d.data && d.chunk && d.chunk->size > 0) {
      const auto* base = static_cast<const std::byte*>(d.data) + d.chunk->offset;
      const size_t frames = d.chunk->size / (sizeof(float) * kChannels);
      self->push(reinterpret_cast<const float*>(base), frames);
    }
    pw_stream_queue_buffer(self->stream, b);
  }

  static void onStateChanged(void*, pw_stream_state, pw_stream_state state, const char* error) {
    if (state == PW_STREAM_STATE_ERROR)
      std::fprintf(stderr, "pipewire: capture stream error: %s\n", error ? error : "unknown");
  }
};

PipeWireCapture::PipeWireCapture(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

std::unique_ptr<PipeWireCapture> PipeWireCapture::create(std::string& err) {
  static std::once_flag initOnce;
  std::call_once(initOnce, [] { pw_init(nullptr, nullptr); });

  auto impl = std::make_unique<Impl>();
  impl->loop = pw_thread_loop_new("noctalia-saverd-pw", nullptr);
  if (!impl->loop) {
    err = "pw_thread_loop_new failed";
    return nullptr;
  }
  if (pw_thread_loop_start(impl->loop) < 0) {
    err = "pw_thread_loop_start failed";
    pw_thread_loop_destroy(impl->loop);
    return nullptr;
  }
  return std::unique_ptr<PipeWireCapture>(new PipeWireCapture(std::move(impl)));
}

PipeWireCapture::~PipeWireCapture() {
  stop();
  pw_thread_loop_stop(impl_->loop);
  pw_thread_loop_destroy(impl_->loop);
}

void PipeWireCapture::start() {
  Impl& im = *impl_;
  pw_thread_loop_lock(im.loop);
  if (!im.stream) {
    static const pw_stream_events events = [] {
      pw_stream_events e{};
      e.version = PW_VERSION_STREAM_EVENTS;
      e.process = Impl::onProcess;
      e.state_changed = Impl::onStateChanged;
      return e;
    }();

    pw_properties* props = pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio",
                                             PW_KEY_MEDIA_CATEGORY, "Capture",
                                             PW_KEY_STREAM_CAPTURE_SINK, "true",
                                             PW_KEY_NODE_NAME, "noctalia-saverd", nullptr);
    im.stream = pw_stream_new_simple(pw_thread_loop_get_loop(im.loop), "noctalia-saverd", props,
                                     &events, &im);
    if (!im.stream) {
      std::fprintf(stderr, "pipewire: pw_stream_new_simple failed\n");
    } else {
      uint8_t buf[256];
      spa_pod_builder builder = SPA_POD_BUILDER_INIT(buf, sizeof(buf));
      spa_audio_info_raw info{};
      info.format = SPA_AUDIO_FORMAT_F32;
      info.rate = kSampleRate;
      info.channels = kChannels;
      info.position[0] = SPA_AUDIO_CHANNEL_FL;
      info.position[1] = SPA_AUDIO_CHANNEL_FR;
      const spa_pod* params[1];
      params[0] = spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info);

      const auto flags = static_cast<pw_stream_flags>(
          PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS);
      if (pw_stream_connect(im.stream, PW_DIRECTION_INPUT, PW_ID_ANY, flags, params, 1) < 0) {
        std::fprintf(stderr, "pipewire: pw_stream_connect failed\n");
        pw_stream_destroy(im.stream);
        im.stream = nullptr;
      }
    }
  }
  pw_thread_loop_unlock(im.loop);
}

void PipeWireCapture::stop() {
  Impl& im = *impl_;
  pw_thread_loop_lock(im.loop);
  if (im.stream) {
    pw_stream_destroy(im.stream);
    im.stream = nullptr;
  }
  pw_thread_loop_unlock(im.loop);
  // After destroy, so no process callback can refill the ring behind us.
  im.clear();
}

size_t PipeWireCapture::latest(std::span<float> stereoOut) {
  Impl& im = *impl_;
  std::lock_guard lock(im.ringMutex);
  const size_t n = std::min(im.filled, stereoOut.size() / kChannels);
  const size_t start = (im.writeFrame + kRingFrames - n) % kRingFrames;
  const size_t first = std::min(n, kRingFrames - start);
  std::copy_n(im.ring.begin() + start * kChannels, first * kChannels, stereoOut.begin());
  std::copy_n(im.ring.begin(), (n - first) * kChannels, stereoOut.begin() + first * kChannels);
  return n;
}
