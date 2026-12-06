#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/signalfd.h>
#include <sys/stat.h>
#include <unistd.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include "audio.hpp"
#include "capture_gate.hpp"
#include "content.hpp"
#include "gpu.hpp"
#include "library.hpp"
#include "options.hpp"
#include "pipewire_capture.hpp"
#include "saver.hpp"
#include "session_gap.hpp"
#include "shader_source.hpp"
#include "source.hpp"
#include "status.hpp"
#include "stream_server.hpp"
#ifdef SAVERD_WITH_PROJECTM
#include "projectm_source.hpp"
#endif

namespace fs = std::filesystem;

namespace {

constexpr int kExitRuntime = 1;
constexpr int kExitArgs = 2;
constexpr int kExitGpu = 3;
constexpr int kExitOtherInstance = 4;

using Clock = std::chrono::steady_clock;

// Without a REQUEST for this long (screen off) the audio capture stops.
constexpr auto kCaptureIdle = std::chrono::seconds(2);

// A REQUEST this long after the previous one starts a new item.
constexpr auto kNewSessionGap = std::chrono::seconds(10);

// Status lines are one line each: collapse any whitespace run (newlines in GL logs).
std::string oneLine(std::string_view s) {
  std::string out;
  bool space = false;
  for (char c : s) {
    if (c == '\n' || c == '\r' || c == '\t' || c == ' ') {
      space = !out.empty();
      continue;
    }
    if (space) out += ' ';
    space = false;
    out += c;
  }
  return out;
}

struct FdGuard {
  int fd = -1;
  ~FdGuard() {
    if (fd >= 0) ::close(fd);
  }
};

std::unique_ptr<Source> makeProjectM(const Options& o, const GpuContext& gpu) {
#ifdef SAVERD_WITH_PROJECTM
  return std::make_unique<ProjectMSource>(o.width, o.height, gpu.hasDefaultFramebuffer());
#else
  (void)o;
  (void)gpu;
  return nullptr;
#endif
}

void printWarnings(const Options& o, const Discovery& d) {
  for (const std::string& code : d.warnings) {
    if (code == "no-presets")
      status::line("warn no-presets no .milk files in " + oneLine(o.presetDir));
    else if (code == "no-projectm")
      status::line("warn no-projectm MilkDrop presets unavailable in this build or GPU context");
    else
      status::line("warn " + code);
  }
}

// The playable pool: the discovered items minus hidden ones (and, in favorites
// mode, only the favorites). Prints the library warnings, once per call. --only
// items bypass the library.
std::vector<Item> loadPool(const Options& o, const std::vector<Item>& discovered) {
  if (!o.only.empty()) return discovered;

  Library lib;
  if (!o.libraryPath.empty()) {
    LibraryLoad loaded = loadLibrary(o.libraryPath);
    if (loaded.error) status::line("warn library-invalid " + oneLine(*loaded.error));
    lib = std::move(loaded.library);
  }
  PlayPool pool = buildPool(discovered, lib, o.play);
  for (const std::string& code : pool.warnings) {
    if (code == "no-favorites")
      status::line("warn no-favorites no playable favorites, playing everything that is not hidden");
    else
      status::line("warn " + code);
  }
  return std::move(pool.items);
}

// Everything that owns GL objects lives in this scope's locals, declared after
// the GpuContext, so it is destroyed first on every exit path.
int dumpFrames(const Options& o) {
  std::string err;
  auto gpu = GpuContext::create(o.width, o.height, err);
  if (!gpu) {
    status::line("fatal gpu " + oneLine(err));
    return kExitGpu;
  }

  std::error_code ec;
  fs::create_directories(o.dumpDir, ec);
  if (ec) {
    std::fprintf(stderr, "saverd: cannot create %s: %s\n", o.dumpDir.c_str(), ec.message().c_str());
    return kExitRuntime;
  }

  Discovery disc = discover(o, kHaveProjectM && gpu->hasDefaultFramebuffer());
  printWarnings(o, disc);
  Rotation rotation(loadPool(o, disc.items), o.shuffle, o.seed);
  AudioMixer mixer(o.seed, o.audio == AudioMode::Off ? AudioMode::Off : AudioMode::Synthetic);
  const std::vector<float> noRealAudio;

  Saver saver(o, *gpu, rotation, std::make_unique<ShaderSource>(o.palette), makeProjectM(o, *gpu));
  saver.start();

  constexpr double kStep = 1.0 / 30.0;
  for (int i = 0; i < o.dumpFrames; ++i) {
    const double t = i * kStep;
    AudioFrame audio = mixer.next(noRealAudio, t, kStep);
    const uint8_t* px = saver.renderFrame(t, audio);

    char name[32];
    std::snprintf(name, sizeof name, "frame-%04d.png", i);
    const std::string path = (fs::path(o.dumpDir) / name).string();
    if (!stbi_write_png(path.c_str(), o.width, o.height, 4, px, o.width * 4)) {
      std::fprintf(stderr, "saverd: cannot write %s\n", path.c_str());
      return kExitRuntime;
    }
    const Item* cur = saver.currentItem();
    if (cur && cur->kind == Item::Kind::Milkdrop) std::this_thread::sleep_for(std::chrono::duration<double>(kStep));
  }
  return 0;
}

int serve(const Options& o, int signalFd) {
  std::string err;
  auto gpu = GpuContext::create(o.width, o.height, err);
  if (!gpu) {
    status::line("fatal gpu " + oneLine(err));
    return kExitGpu;
  }

  Discovery disc = discover(o, kHaveProjectM && gpu->hasDefaultFramebuffer());
  printWarnings(o, disc);
  // SIGHUP re-reads only the library; the discovery result stays as it was at startup.
  const std::vector<Item> discovered = std::move(disc.items);
  Rotation rotation(loadPool(o, discovered), o.shuffle, o.seed);

  std::unique_ptr<Saver> saver;
  try {
    saver = std::make_unique<Saver>(o, *gpu, rotation, std::make_unique<ShaderSource>(o.palette),
                                    makeProjectM(o, *gpu));
  } catch (const std::exception& e) {
    status::line("fatal gpu " + oneLine(e.what()));
    return kExitGpu;
  }

  AudioMode audioMode = o.audio;
  std::unique_ptr<PipeWireCapture> capture;
  if (audioMode == AudioMode::System) {
    capture = PipeWireCapture::create(err);
    if (!capture) {
      status::line("warn pipewire-unavailable " + oneLine(err));
      audioMode = AudioMode::Synthetic;
    }
  }
  auto mixer = std::make_unique<AudioMixer>(o.seed, audioMode);

  auto server = StreamServer::listen(o.socketPath, err);
  if (!server) {
    status::line("fatal socket " + oneLine(err));
    return kExitRuntime;
  }

  // Capture runs only while a client is connected and still requesting frames
  // (the lock screen stops requesting while the screen is off).
  bool capturing = false;
  CaptureGate gate(kCaptureIdle);
  auto updateCapture = [&] {
    if (!capture) return;
    const bool want = gate.update(server->clientCount(), server->requestCount(), Clock::now());
    if (want && !capturing) {
      if (capture->start()) {
        capturing = true;
      } else {
        status::line("warn pipewire-unavailable could not open the audio monitor stream");
        capture.reset();
        mixer = std::make_unique<AudioMixer>(o.seed, AudioMode::Synthetic);
      }
    } else if (!want && capturing) {
      capture->stop();
      capturing = false;
    }
  };

  status::line("ready " + std::to_string(o.width) + "x" + std::to_string(o.height));
  saver->start();

  const auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / o.maxFps));
  // Saver time advances only while frames are rendered, so a long idle (nobody
  // watching) never makes the current item look overdue.
  double activeT = 0;
  Clock::time_point lastRender{};
  bool haveLast = false;
  std::array<float, kAudioFrames * 2> realAudio{};

  // A REQUEST after a long pause (the lock screen was away) starts a new item.
  // Wall time between REQUEST arrivals, across all clients; the first REQUEST
  // after startup never counts (the first item was just loaded).
  SessionGap sessionGap(kNewSessionGap);
  uint64_t seenRequests = 0;
  bool newSession = false;

  for (;;) {
    updateCapture(); // a client dropped while publishing
    std::vector<pollfd> fds;
    fds.push_back({signalFd, POLLIN, 0});
    for (int fd : server->pollFds()) fds.push_back({fd, POLLIN, 0});

    // Wake for the next frame, and to stop an idle capture; block otherwise.
    std::optional<Clock::duration> wait;
    if (server->wantsFrame()) {
      wait = Clock::duration::zero();
      if (haveLast) wait = std::max(Clock::duration::zero(), lastRender + period - Clock::now());
    }
    if (capturing) {
      if (auto idle = gate.timeUntilStop(Clock::now()))
        wait = wait ? std::min(*wait, *idle) : *idle;
    }
    timespec ts{};
    timespec* timeout = nullptr;
    if (wait) {
      auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(*wait).count();
      ts.tv_sec = static_cast<time_t>(ns / 1000000000);
      ts.tv_nsec = static_cast<long>(ns % 1000000000);
      timeout = &ts;
    }

    int n = ::ppoll(fds.data(), fds.size(), timeout, nullptr);
    if (n < 0) {
      if (errno == EINTR) continue;
      std::fprintf(stderr, "saverd: poll: %s\n", std::strerror(errno));
      return kExitRuntime;
    }

    const auto woke = Clock::now();
    bool quit = false;
    if (fds[0].revents & POLLIN) {
      signalfd_siginfo si;
      while (::read(signalFd, &si, sizeof si) == static_cast<ssize_t>(sizeof si)) {
        if (si.ssi_signo == SIGUSR1) {
          saver->next();
        } else if (si.ssi_signo == SIGUSR2) {
          saver->previous();
        } else if (si.ssi_signo == SIGHUP) {
          if (o.only.empty()) saver->poolChanged(rotation.setItems(loadPool(o, discovered)));
        } else {
          quit = true;
        }
      }
    }
    if (quit) return 0;

    // A REQUEST that opens a new session must not be answered from the cached
    // frame (it still shows the previous item): make it wait for a fresh render.
    if (newSession || sessionGap.gapElapsed(woke)) server->invalidateFrame();
    for (size_t i = 1; i < fds.size(); ++i)
      if (fds[i].revents) server->onReadable(fds[i].fd);

    if (server->requestCount() != seenRequests) {
      seenRequests = server->requestCount();
      if (sessionGap.onRequest(woke)) newSession = true;
    }

    updateCapture();
    if (!server->wantsFrame()) continue;
    const auto now = Clock::now();
    if (haveLast && now < lastRender + period) continue;

    const double dt = haveLast ? std::min(std::chrono::duration<double>(now - lastRender).count(), 0.25) : 0.0;
    activeT += dt;
    lastRender = now;
    haveLast = true;

    if (newSession) {
      newSession = false;
      saver->beginNewSession(activeT);
    }

    size_t frames = capturing ? capture->latest(realAudio) : 0;
    AudioFrame audio = mixer->next(std::span<const float>(realAudio.data(), frames * 2), activeT, dt);
    const uint8_t* px = saver->renderFrame(activeT, audio);
    server->publish(px, static_cast<uint32_t>(o.width), static_cast<uint32_t>(o.height));
  }
}

} // namespace

int main(int argc, char** argv) {
  // Block the signals before anything else (and before any thread - PipeWire,
  // Mesa - exists), so a SIGHUP during startup cannot kill the daemon and every
  // thread inherits the mask: only the signalfd sees them.
  sigset_t mask, startupMask;
  sigemptyset(&mask);
  sigaddset(&mask, SIGUSR1);
  sigaddset(&mask, SIGUSR2);
  sigaddset(&mask, SIGHUP);
  sigaddset(&mask, SIGTERM);
  sigaddset(&mask, SIGINT);
  ::sigprocmask(SIG_BLOCK, &mask, &startupMask);

  ::umask(077);
  ::signal(SIGPIPE, SIG_IGN);

  std::vector<std::string_view> args(argv + 1, argv + argc);
  ParseResult parsed = parseArgs(args);
  if (!parsed.options) {
    status::line("fatal args " + oneLine(parsed.error));
    return kExitArgs;
  }
  Options o = std::move(*parsed.options);
  if (o.seed == 0) {
    std::random_device rd;
    do {
      o.seed = rd();
    } while (o.seed == 0);
  }

  try {
    if (o.dumpFrames > 0) {
      ::sigprocmask(SIG_SETMASK, &startupMask, nullptr); // no signalfd here: keep Ctrl-C working
      return dumpFrames(o);
    }

    FdGuard signalFd;
    signalFd.fd = ::signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    if (signalFd.fd < 0) {
      std::fprintf(stderr, "saverd: signalfd: %s\n", std::strerror(errno));
      return kExitRuntime;
    }

    // Single instance: the lock is taken before the socket path is touched, and
    // released (fd closed) only after the server has unlinked its socket.
    std::error_code ec;
    fs::create_directories(fs::path(o.socketPath).parent_path(), ec);
    FdGuard lock;
    lock.fd = ::open((o.socketPath + ".lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (lock.fd < 0) {
      status::line("fatal socket " + oneLine("cannot open " + o.socketPath + ".lock: " + std::strerror(errno)));
      return kExitRuntime;
    }
    if (::flock(lock.fd, LOCK_EX | LOCK_NB) < 0) {
      if (errno == EWOULDBLOCK) {
        std::fprintf(stderr, "saverd: another instance owns %s\n", o.socketPath.c_str());
        return kExitOtherInstance;
      }
      status::line("fatal socket " + oneLine(std::string("flock: ") + std::strerror(errno)));
      return kExitRuntime;
    }
    ::unlink(o.socketPath.c_str());

    return serve(o, signalFd.fd);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "saverd: %s\n", e.what());
    return kExitRuntime;
  }
}
