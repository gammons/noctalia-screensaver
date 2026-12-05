# Noctalia Screensaver Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A Noctalia v5 plugin plus a C++ companion renderer that plays MilkDrop presets and GLSL shaders full screen on Noctalia's lock screen.

**Architecture:** `noctalia-saverd` renders headless with EGL/OpenGL 3.3 (projectM 4 or GLSL), mixes real PipeWire audio with a synthetic fallback, and serves frames over Noctalia's `ui.pixelStream` socket protocol. The Luau plugin supervises saverd (`[[service]]`), shows the stream on the lock screen (`[[desktop_widget]] canvas` placed in `[lockscreen_widgets]`), and offers an on-demand preview overlay (`[[layer]] preview`).

**Tech Stack:** C++20, CMake ≥ 3.25 + Ninja, libepoxy, EGL (Mesa surfaceless / GBM), libpipewire-0.3, libprojectM 4 (optional), Catch2 v3 and stb_image_write via FetchContent, Python 3 for the protocol integration test and the spike companion, Luau (Noctalia plugin API 50).

**Spec:** `docs/superpowers/specs/2026-12-06-noctalia-screensaver-design.md`

## Global Constraints

- Plugin id `gammons/noctalia-screensaver`, directory `plugin/` installed as `~/.local/share/noctalia/plugins/noctalia-screensaver`, `plugin_api = 50`.
- Entry ids: `daemon` (service), `canvas` (desktop widget), `preview` (layer). Canvas type string: `gammons/noctalia-screensaver:canvas`.
- Socket path: `noctalia.pluginDataDir() .. "/saver.sock"`.
- pixelStream protocol v1, little-endian u32 fields. Noctalia→companion: `HELLO = [1, version=1]`, `REQUEST = [2, 0]`. Companion→Noctalia: `BUFFER = [1, id(0..3), width, height]` + exactly one fd via `SCM_RIGHTS`; `FRAME = [2, id]` only in answer to a `REQUEST`. Buffers: memfd, `MFD_ALLOW_SEALING`, sealed `F_SEAL_SHRINK`, RGBA 4 B/px, rows top-to-bottom, no padding, alpha 255. Never write a buffer between its `FRAME` and the next `REQUEST`. Any malformed/out-of-order message → close the connection.
- Frame size limits: each side 1–4096, `w*h ≤ 4,194,304`. Allowed `render_resolution`: `1280x720`, `1920x1080` (default), `2560x1440`.
- Setting defaults: `mode=mixed`, `preset_dir=~/.local/share/noctalia-screensaver/presets`, `shader_dir=""`, `preset_duration=60`, `shuffle=true`, `max_fps=60`, `max_brightness=0.8` (range 0.2–1.0), `audio=system`, `use_theme_colors=true`, `saverd_path=noctalia-saverd`.
- Palette passed to shaders: roles `primary`, `secondary`, `tertiary`, `surface`, in that order, as `uPalette[4]` (vec3, 0–1).
- Silence: RMS below threshold for ≥ 2 s → crossfade to synthetic audio (slow pink noise + soft pulse at 100 bpm).
- Transitions: fade through black between items except MilkDrop→MilkDrop (projectM soft cut).
- Crash supervision: backoff 1 s → 2 s → 4 s … capped at 30 s; after 5 crashes within 120 s stop and notify once.
- saverd exit codes: `0` clean, `1` runtime error, `2` bad arguments, `3` GPU init failed (service must not retry), `4` another instance owns the socket.
- saverd stdout status lines (one per line, flushed): `ready <W>x<H>`, `item <milkdrop|shader> <name>`, `warn <code> <detail>` (codes `no-presets`, `no-projectm`, `pipewire-unavailable`, `item-failed`), `fatal <code> <detail>` (codes `gpu`, `socket`, `args`).
- Bundled shaders: original or MIT/CC0 only, license header in every file; no CC BY-NC-SA Shadertoy code.
- saverd never captures the screen. PipeWire capture runs only while at least one stream client is connected.

## Review Focus

1. **Two clients at once** (canvas on two outputs, or canvas + preview): each gets its own buffer pair; a client that never sends `REQUEST` must not stall the other. → Task 2 test `slow client does not block fast client`.
2. **Repeated lock/unlock** (connect/disconnect many times): no fd or memfd leaks, new connection gets a frame immediately. → Task 2 test `reconnect churn leaks no fds`.
3. **Two saverd instances** (service restart racing an old process): the second exits with code 4 and does not unlink or clobber the live socket. → Task 8 integration test `second instance exits 4`.
4. **Hostile preset folders** (symlink loops, unreadable subdirs, spaces/unicode in names, non-`.milk` files): discovery terminates and only returns matching files. → Task 4 test `discovery survives symlink loop and permission errors`.
5. **Out-of-range settings reaching the CLI** (e.g. `--size 3840x2160`, brightness 1.5, fps 0): rejected with exit 2 and a `fatal args` line, so the service shows an error instead of crash-looping. → Task 1 tests under `parseArgs rejects`.

---

## File Structure

```
.gitignore                         build/, spike/
CMakeLists.txt                     top-level, add_subdirectory(saverd)
saverd/CMakeLists.txt              targets: saverd_core (static lib), noctalia-saverd, saverd_tests
saverd/src/options.{hpp,cpp}       Options struct + parseArgs
saverd/src/protocol.{hpp,cpp}      pixelStream message encode/decode
saverd/src/stream_server.{hpp,cpp} socket server, per-client buffers, frame publishing
saverd/src/audio.{hpp,cpp}         SilenceDetector, SyntheticGenerator, AudioMixer, AudioFrame
saverd/src/pipewire_capture.{hpp,cpp} PipeWire monitor capture (thin, manual-tested)
saverd/src/content.{hpp,cpp}       Item, discover(), Rotation
saverd/src/gpu.{hpp,cpp}           GpuContext (EGL + FBO + readback)
saverd/src/source.hpp              Source interface
saverd/src/shader_source.{hpp,cpp} GLSL source
saverd/src/projectm_source.{hpp,cpp} projectM source (compiled only with SAVERD_WITH_PROJECTM)
saverd/src/post_process.{hpp,cpp}  brightness + fade pass
saverd/src/saver.{hpp,cpp}         orchestration: rotation timer, transitions, render → RGBA
saverd/src/status.{hpp,cpp}        stdout status lines
saverd/src/main.cpp                CLI, single-instance lock, signals, poll loop, --dump-frames
saverd/shaders/*.glsl              bundled shaders
saverd/tests/*.cpp                 Catch2 tests
saverd/tests/integration/stream_client.py
plugin/plugin.toml
plugin/translations/en.json
plugin/lib/config.luau             socket path, binary resolution, argv building, shell quoting
plugin/service.luau
plugin/canvas.luau
plugin/preview.luau
plugin/README.md
scripts/fetch-presets.sh
scripts/install.sh                 build + install saverd to ~/.local, symlink plugin
docs/superpowers/spikes/2026-12-06-lockscreen-pixelstream.md
```

---

### Task 0: Feasibility spike — pixelStream on the lock screen (throwaway, needs the human)

This gates everything. The agent prepares the spike; **the human** locks and unlocks the session (the agent cannot authenticate). Nothing under `spike/` is committed; only the findings doc is.

**Files:**
- Create (uncommitted): `spike/companion.py`, `spike/plugin/plugin.toml`, `spike/plugin/canvas.luau`, `spike/plugin/translations/en.json`
- Create (committed): `docs/superpowers/spikes/2026-12-06-lockscreen-pixelstream.md`

- [ ] **Step 1: Write `spike/companion.py`** — a pixelStream v1 server per Global Constraints using `socket.AF_UNIX, SOCK_SEQPACKET`, `os.memfd_create(..., os.MFD_ALLOW_SEALING)`, `fcntl` `F_ADD_SEALS|F_SEAL_SHRINK`, `socket.send_fds`. Serves a 1920×1080 moving gradient (shift hue by frame count), two buffers, answers each `REQUEST`, logs every message with timestamps, and prints achieved FPS every 5 s. Arg: socket path.

- [ ] **Step 2: Write the spike plugin** — `id = "gammons/noctalia-screensaver"`, `plugin_api = 50`, one `[[desktop_widget]] id = "canvas"`. `canvas.luau` renders `ui.pixelStream({ key = "s", path = noctalia.pluginDataDir() .. "/saver.sock", width = 3840, height = 2160, fit = "cover" })` and logs `noctalia.pluginDataDir()` once.

- [ ] **Step 3: Install and enable**

```bash
mkdir -p ~/.local/share/noctalia/plugins
ln -sfn "$PWD/spike/plugin" ~/.local/share/noctalia/plugins/noctalia-screensaver
noctalia msg plugins enable gammons/noctalia-screensaver
```
Find the data dir from the Noctalia log line, then run `python3 spike/companion.py <datadir>/saver.sock`.

- [ ] **Step 4: Desktop check** — add a `[desktop_widgets.widget.saverspike]` entry (`type = "gammons/noctalia-screensaver:canvas"`, `output = "DP-2"`, `cx = 1920.0`, `cy = 1080.0`, `box_width = 3840.0`, `box_height = 2160.0`) in a new file `~/.config/noctalia/screensaver-spike.toml`. Expected: gradient animates on the desktop; companion logs HELLO then a steady REQUEST stream.

- [ ] **Step 5: Lock screen check (human)** — move the same widget table to `[lockscreen_widgets]` (with `enabled = true`), remove the desktop one, ask the human to run `noctalia msg session lock`, watch for ~60 s, wake the screen, verify the login box works over the animation, then unlock with fingerprint/password. Record from the companion log: did it connect while locked, steady FPS while locked, disconnect on unlock, and did REQUESTs stop when the screen went off (`noctalia msg dpms-off`, then wake).

- [ ] **Step 6: Record answers** in `docs/superpowers/spikes/2026-12-06-lockscreen-pixelstream.md`:
  1. Plugin desktop widget usable in `[lockscreen_widgets]`? (yes/no)
  2. Does `box_width/box_height` scale the widget, or must `ui.pixelStream` width/height match the output? Which values gave exact full-screen coverage?
  3. Is the login box drawn above the widget and usable?
  4. Locked FPS at 1920×1080 → 4K cover; visual quality acceptable to the human?
  5. Do REQUESTs pause with the screen off?
  6. Any host-provided way for the widget to know its box size (log `desktopWidget` table keys)?

- [ ] **Step 7: Gate.** If 1, 3 or 5 is "no": stop and tell the human the plan switches to Approach 2 (pre-lock overlay); Tasks 9–10 must be revised before continuing (Tasks 1–8 are unchanged). Otherwise continue. Remove the spike config file and the symlink.

- [ ] **Step 8: Commit the findings doc**

```bash
git add docs/superpowers/spikes/2026-12-06-lockscreen-pixelstream.md
git commit -m "docs: record lock screen pixelStream spike findings"
```

---

### Task 1: saverd scaffold and CLI options

**Files:**
- Create: `.gitignore`, `CMakeLists.txt`, `saverd/CMakeLists.txt`, `saverd/src/options.hpp`, `saverd/src/options.cpp`, `saverd/src/main.cpp` (stub: parse, print `fatal args <msg>` and exit 2 on error, else exit 0), `saverd/tests/test_options.cpp`

**Interfaces:**
- Produces:
  ```cpp
  struct Rgb { float r, g, b; };
  enum class Mode { Milkdrop, Shaders, Mixed };
  enum class AudioMode { System, Synthetic, Off };
  struct Options {
    Mode mode = Mode::Mixed;
    std::string presetDir, shaderDir, bundledShaderDir = SAVERD_SHADER_DIR, socketPath, only;
    int durationSec = 60; bool shuffle = true;
    int width = 1920, height = 1080, maxFps = 60;
    float maxBrightness = 0.8f;
    AudioMode audio = AudioMode::System;
    std::array<Rgb, 4> palette;          // default: Tokyo-Night-ish fallback constants
    int dumpFrames = 0; std::string dumpDir;
    uint32_t seed = 0;                   // 0 → random
  };
  struct ParseResult { std::optional<Options> options; std::string error; };
  ParseResult parseArgs(std::span<const std::string_view> args); // args excludes argv[0]
  ```
  Flags: `--mode milkdrop|shaders|mixed`, `--preset-dir P`, `--shader-dir P`, `--bundled-shader-dir P`, `--socket P`, `--only PATH`, `--duration N`, `--shuffle 0|1`, `--size WxH`, `--max-fps N`, `--max-brightness F`, `--audio system|synthetic|off`, `--palette '#rrggbb,#rrggbb,#rrggbb,#rrggbb'`, `--dump-frames N`, `--out DIR`, `--seed N`. `~/` in paths is expanded with `$HOME`.
- Build: `saverd_core` static library holds everything except `main.cpp`; `noctalia-saverd` links it; `saverd_tests` links it + `Catch2::Catch2WithMain`. `SAVERD_SHADER_DIR` = `${CMAKE_INSTALL_FULL_DATADIR}/noctalia-saverd/shaders`. Catch2 v3.7.1 and stb (any pinned commit) via FetchContent. Warnings `-Wall -Wextra -Werror`.

- [ ] **Step 1: Write failing tests in `saverd/tests/test_options.cpp`**
  - `parseArgs defaults`: `{"--socket","/tmp/s"}` → mode Mixed, 1920×1080, maxFps 60, maxBrightness 0.8f, audio System, durationSec 60, shuffle true.
  - `parseArgs reads every flag`: one case per flag above, asserting the parsed value (`--size 2560x1440` → 2560/1440; `--palette` → `palette[0].r ≈ 0x7a/255.0`).
  - `parseArgs rejects` sections, each with non-empty `error`: `--size 3840x2160` (over 4,194,304 px), `--size 0x10`, `--size 5000x100`, `--max-brightness 1.5`, `--max-brightness 0.1`, `--max-fps 0`, `--max-fps 241`, `--duration 4`, `--mode foo`, `--audio foo`, `--palette '#zzzzzz,...'`, palette with 3 colors, unknown flag `--nope`, missing value at end, no `--socket` and no `--dump-frames`.
  - `parseArgs expands home`: `--preset-dir ~/p` with `HOME=/h` → `/h/p`.

- [ ] **Step 2: Configure, build, run — expect failure**

Run: `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure`
Expected: compile errors / failing `parseArgs` tests.

- [ ] **Step 3: Implement `parseArgs` in `saverd/src/options.cpp`** and the main stub.

- [ ] **Step 4: Run tests — expect PASS** (same command).

- [ ] **Step 5: Commit**

```bash
git add .gitignore CMakeLists.txt saverd
git commit -m "feat(saverd): scaffold build and CLI option parsing"
```

---

### Task 2: pixelStream protocol and StreamServer

**Files:**
- Create: `saverd/src/protocol.{hpp,cpp}`, `saverd/src/stream_server.{hpp,cpp}`, `saverd/tests/test_protocol.cpp`, `saverd/tests/test_stream_server.cpp`

**Interfaces:**
- Produces:
  ```cpp
  namespace proto {
  enum class ClientMsg : uint32_t { Hello = 1, Request = 2 };
  struct Decoded { ClientMsg type; uint32_t arg; };            // arg = version for Hello, 0 for Request
  std::optional<Decoded> decode(std::span<const uint8_t> bytes); // nullopt on wrong length/unknown type/Request arg≠0
  std::array<uint8_t,16> encodeBuffer(uint32_t id, uint32_t w, uint32_t h);
  std::array<uint8_t,8>  encodeFrame(uint32_t id);
  }
  class StreamServer {
  public:
    static std::unique_ptr<StreamServer> listen(const std::string& path, std::string& err); // bind, chmod 0600
    ~StreamServer();                          // closes clients, unlinks path
    void addClient(int fd);                   // takes ownership; used by accept and by tests
    std::vector<int> pollFds() const;         // listen fd (if any) + client fds
    void onReadable(int fd);                  // accept or read one message; protocol errors close that client
    bool wantsFrame() const;                  // any client has an outstanding REQUEST
    void publish(const uint8_t* rgba, uint32_t w, uint32_t h); // new frame; serves every outstanding REQUEST
    size_t clientCount() const;
    std::function<void(size_t)> onClientCountChanged;          // used to start/stop audio capture
  };
  ```
- Behavior: per client: two buffer slots (ids 0,1), each a memfd sized `w*h*4`, sealed `F_SEAL_SHRINK`, mmapped; `inflight` slot id or -1; `lastSentSeq`. On `REQUEST` before `HELLO` → close. `HELLO` with version ≠ 1 → close. On `REQUEST`: clear `inflight`; if the server holds a frame with `seq > lastSentSeq` → send now, else mark outstanding. Sending: pick a slot ≠ inflight; (re)create + send `BUFFER` if unattached or size changed; memcpy; send `FRAME`; set inflight. `publish` copies the frame into server-owned storage, bumps `seq`, then serves all outstanding clients. Use `MSG_NOSIGNAL`; send errors close the client.

- [ ] **Step 1: Write failing tests**
  - `test_protocol.cpp`: `decode` accepts `[1,1]` and `[2,0]`; rejects 7 bytes, 12 bytes, `[3,0]`, `[2,5]`. `encodeBuffer(1,1920,1080)` bytes equal `01000000 01000000 80070000 38040000`; `encodeFrame(0)` = `02000000 00000000`.
  - `test_stream_server.cpp` (use `socketpair(AF_UNIX, SOCK_SEQPACKET)`; test helper `recvWithFd` via `recvmsg`):
    - `handshake then frame`: send HELLO, REQUEST; `publish` a 4×2 frame of pattern bytes → client receives BUFFER(id, 4, 2) with an fd whose mmap equals the pattern, then FRAME(id).
    - `frame already available is sent immediately on REQUEST`.
    - `does not overwrite inflight buffer`: two publishes with REQUEST between → FRAME ids alternate 0,1 and the first buffer's content is unchanged when the second frame is sent before the next REQUEST.
    - `no REQUEST means no FRAME`: publish twice without REQUEST → nothing readable (non-blocking recv → EAGAIN).
    - `size change re-sends BUFFER`.
    - `REQUEST before HELLO closes`, `bad version closes`, `garbage closes` → peer reads EOF.
    - `slow client does not block fast client` (Review Focus 1): client A requests every publish, client B requests once; 10 publishes → A receives 10 FRAMEs, B 1.
    - `reconnect churn leaks no fds` (Review Focus 2): count entries in `/proc/self/fd`, then 200× (socketpair, handshake, receive a frame, close peer, `onReadable`) → fd count returns to baseline ±0 and `clientCount()==0`.
    - `onClientCountChanged fires 1 then 0`.

- [ ] **Step 2: Run — expect FAIL.** `cmake --build build && ctest --test-dir build --output-on-failure`

- [ ] **Step 3: Implement `protocol.cpp` and `stream_server.cpp`.**

- [ ] **Step 4: Run — expect PASS.**

- [ ] **Step 5: Commit** — `git add saverd && git commit -m "feat(saverd): pixelStream protocol server"`

---

### Task 3: Audio mixing (pure)

**Files:**
- Create: `saverd/src/audio.{hpp,cpp}`, `saverd/tests/test_audio.cpp`

**Interfaces:**
- Produces:
  ```cpp
  constexpr int kSampleRate = 48000;
  constexpr size_t kAudioFrames = 512;                 // stereo frames per render
  struct AudioFrame { std::array<float, kAudioFrames*2> stereo{}; float bass=0, mid=0, treble=0, level=0; bool synthetic=false; };
  class SilenceDetector { public: explicit SilenceDetector(float thresholdRms = 0.001f, double holdSeconds = 2.0);
                          bool update(std::span<const float> stereo, double dtSeconds); };  // true = silent
  class SyntheticGenerator { public: explicit SyntheticGenerator(uint32_t seed, float bpm = 100.f);
                             void fill(std::span<float> stereo, double tSeconds); };       // deterministic per seed
  class AudioMixer { public: AudioMixer(uint32_t seed, AudioMode mode, double crossfadeSeconds = 1.5);
                     AudioFrame next(std::span<const float> realStereo, double tSeconds, double dtSeconds); };
  ```
- Bands: RMS of one-pole low-pass at 150 Hz (bass), band 150–2000 Hz (mid), high-pass 2000 Hz (treble); `level` = overall RMS. Values unscaled (0–~1). Synthetic: pink noise (Paul Kellet filter) at ~-24 dBFS plus a decaying 55 Hz sine pulse on each beat at 100 bpm, peak ≤ 0.5.

- [ ] **Step 1: Write failing tests**
  - `silence detector waits 2 seconds`: zeros fed in 0.5 s steps → false, false, false, true (at 2.0 s); one loud chunk resets to false.
  - `synthetic is deterministic and bounded`: two generators with seed 7 produce identical buffers; all |s| ≤ 1; RMS over 1 s in [0.02, 0.3].
  - `synthetic pulses at 100 bpm`: bass-band energy peaks are 0.6 s apart ±10 ms.
  - `mixer uses real audio when loud`: 440 Hz sine at 0.3 → `synthetic==false`, `stereo` equals input.
  - `mixer crossfades to synthetic after silence`: zeros for 2 s → still real; at 2.75 s output is a blend (non-zero, ≠ pure synthetic); at ≥ 3.5 s equals synthetic and `synthetic==true`.
  - `mode Synthetic ignores input`; `mode Off yields zeros`.
  - `bands`: 60 Hz sine → bass > mid and bass > treble; 5 kHz sine → treble largest.

- [ ] **Step 2: Run — expect FAIL.**
- [ ] **Step 3: Implement `audio.cpp`.**
- [ ] **Step 4: Run — expect PASS.**
- [ ] **Step 5: Commit** — `git add saverd && git commit -m "feat(saverd): silence detection and synthetic audio fallback"`

---

### Task 4: Content discovery and rotation (pure)

**Files:**
- Create: `saverd/src/content.{hpp,cpp}`, `saverd/tests/test_content.cpp`

**Interfaces:**
- Produces:
  ```cpp
  struct Item { enum class Kind { Milkdrop, Shader } kind; std::filesystem::path path;
                std::string name() const; };              // filename without extension
  struct Discovery { std::vector<Item> items; std::vector<std::string> warnings; }; // warnings use status codes
  Discovery discover(const Options& o, bool projectMAvailable);
  class Rotation { public:
    Rotation(std::vector<Item> items, bool shuffle, uint32_t seed);
    bool empty() const; const Item& current() const;
    const Item& advance();              // next item
    const Item& markFailedAndAdvance(); // removes current from the pool for this run
  };
  ```
- Rules: recursive scan without following directory symlinks, `skip_permission_denied`, errors swallowed per entry. `.milk` files from `presetDir` (only if mode ≠ Shaders); `.glsl` from `bundledShaderDir` and `shaderDir` (only if mode ≠ Milkdrop). If MilkDrop is wanted but `projectMAvailable` is false → warning `no-projectm`; if wanted but zero `.milk` found → warning `no-presets`. If mode = Milkdrop and no MilkDrop items survive → fall back to shaders. `--only PATH` → exactly that one item (kind by extension). Ordered mode sorts by path. Shuffle: per-kind shuffle bags (no repeat until the bag empties; a refilled bag never starts with the item just shown). Mixed with both kinds present: each `advance` picks Shader with probability 1/3, else Milkdrop (seeded RNG).

- [ ] **Step 1: Write failing tests** (build fixture trees under a `std::filesystem::temp_directory_path()` subdir)
  - `discovers milk and glsl by mode` (three modes).
  - `milkdrop mode falls back to shaders when no presets` + warning `no-presets`.
  - `no projectM drops milkdrop with warning`.
  - `discovery survives symlink loop and permission errors` (Review Focus 4): dir with `loop -> .` symlink, a `chmod 000` subdir, `a b ü.milk`, `readme.txt` → terminates, returns exactly the `.milk` file with the unicode name.
  - `only selects a single item`.
  - `ordered rotation wraps alphabetically`.
  - `shuffle bag shows every item before repeating` (seed 1, 5 items, 10 advances: first 5 distinct, last 5 distinct, item 5 ≠ item 6).
  - `mixed ratio`: 3000 advances with 10 shaders + 100 presets → shader share in [0.30, 0.37].
  - `markFailedAndAdvance removes item`; failing every item → `empty()` true.

- [ ] **Step 2: Run — expect FAIL.**
- [ ] **Step 3: Implement `content.cpp`.**
- [ ] **Step 4: Run — expect PASS.**
- [ ] **Step 5: Commit** — `"feat(saverd): preset/shader discovery and rotation"`

---

### Task 5: GPU context, shader source, post-process, bundled shaders

**Files:**
- Create: `saverd/src/gpu.{hpp,cpp}`, `saverd/src/source.hpp`, `saverd/src/shader_source.{hpp,cpp}`, `saverd/src/post_process.{hpp,cpp}`, `saverd/shaders/{plasma,aurora,flow-field,voronoi-glass,starfield,tunnel}.glsl`, `saverd/tests/test_render.cpp`
- Modify: `saverd/CMakeLists.txt` (link `epoxy`, `EGL`, `gbm`; install `shaders/` to `SAVERD_SHADER_DIR`; test define `SAVERD_SOURCE_SHADER_DIR` pointing at `saverd/shaders`)

**Interfaces:**
- Consumes: `Item`, `AudioFrame`, `Options::palette`.
- Produces:
  ```cpp
  class GpuContext { public:
    static std::unique_ptr<GpuContext> create(int w, int h, std::string& err); // EGL_PLATFORM_SURFACELESS_MESA, fallback GBM on /dev/dri/renderD128; GL 3.3 core
    int width() const; int height() const;
    unsigned sceneFbo() const; unsigned sceneTexture() const;   // sources render here
    unsigned outputFbo() const;                                  // post-process target
    void readOutput(uint8_t* rgbaTopDown);                       // glReadPixels + vertical flip, alpha forced 255
  };
  class Source { public: virtual ~Source() = default;
    virtual bool load(const Item&, std::string& err) = 0;
    virtual void render(double tSeconds, const AudioFrame&, unsigned fbo, int w, int h) = 0; };
  class ShaderSource : public Source { public: explicit ShaderSource(std::array<Rgb,4> palette); /* load + render */ };
  class PostProcess { public: bool init(std::string& err);
    void apply(unsigned srcTexture, unsigned dstFbo, int w, int h, float brightness, float fade); }; // out = src * brightness * fade
  ```
- Shader contract (document at the top of each bundled file): the file defines `void mainImage(out vec4 fragColor, in vec2 fragCoord)`; the prelude provides `uniform float iTime; uniform vec3 iResolution; uniform int iFrame; uniform vec4 uAudio; /* bass, mid, treble, level */ uniform vec3 uPalette[4];`. Each bundled shader: original code, `// SPDX-License-Identifier: MIT` header, uses `uPalette` for its colors, stays in motion with `uAudio == vec4(0)`.

- [ ] **Step 1: Write failing tests in `test_render.cpp`** (each test `SKIP`s when `GpuContext::create` fails, printing the error)
  - `every bundled shader renders a living frame`: for each file in `SAVERD_SOURCE_SHADER_DIR`, 320×180, render t = 0, 1, 2 → each output frame has luminance std-dev > 0.01 and frames at t=0 and t=2 differ (mean abs diff > 0.002).
  - `brightness cap holds`: plasma at `brightness = 0.5` → max channel value ≤ 128 (+1 rounding).
  - `fade zero is black`: all RGB = 0, alpha = 255.
  - `bad shader fails load with message`: file `void mainImage(` → `load` false, `err` non-empty.
  - `readOutput is top-down`: a test shader outputting `fragCoord.y < iResolution.y/2 ? red : blue` → first row of output is blue (GL origin bottom-left → top row is high y).

- [ ] **Step 2: Run — expect FAIL.**
- [ ] **Step 3: Implement `gpu.cpp`, `shader_source.cpp`, `post_process.cpp`, write the six shaders.**
- [ ] **Step 4: Run — expect PASS** (and not SKIP on this machine: the Radeon is available via `/dev/dri/renderD128`).
- [ ] **Step 5: Commit** — `"feat(saverd): headless GL rendering, shader source, bundled shaders"`

---

### Task 6: projectM source

**Files:**
- Create: `saverd/src/projectm_source.{hpp,cpp}`, `saverd/tests/test_projectm.cpp`, `saverd/tests/fixtures/presets/simple.milk` (a tiny hand-written preset, MIT, e.g. a waveform with zoom/rotation per-frame equations)
- Modify: `saverd/CMakeLists.txt` — `find_package(projectM4 CONFIG)` (fallback `pkg_check_modules(projectM-4)`); if found define `SAVERD_WITH_PROJECTM=1` and compile the source + test; otherwise print a CMake status line.

**Interfaces:**
- Consumes: `Source`, `Item`, `AudioFrame`, `GpuContext` FBO handles.
- Produces: `class ProjectMSource : public Source { public: ProjectMSource(int w, int h); bool load(const Item&, std::string& err) override; void render(...) override; bool softCutFrom(const Item& previous) const; }` and `constexpr bool kHaveProjectM` in `source.hpp` (true iff `SAVERD_WITH_PROJECTM`).
- One persistent `projectm_handle` for the process. Preset locked (`projectm_set_preset_locked(true)`), auto-switching off; `load` uses `projectm_load_preset_file(path, smooth=true)` and reports failure via the preset-switch-failed callback (load returns false with that message). `render` feeds `AudioFrame::stereo` with `projectm_pcm_add_float(..., kAudioFrames, PROJECTM_STEREO)` then renders into the given FBO (`projectm_opengl_render_frame_fbo`).

- [ ] **Step 1: Write failing tests** (compiled only with projectM; also SKIP without GPU)
  - `loads and renders fixture preset`: 320×180, 30 frames with synthetic audio → final frame luminance std-dev > 0.01.
  - `missing preset fails load`: nonexistent path → false, message non-empty.
- [ ] **Step 2: Run — expect FAIL.** First `sudo pacman -S libprojectm` (ask the human to run it if not installed), reconfigure `cmake -S . -B build`; confirm the status line says projectM found.
- [ ] **Step 3: Implement `projectm_source.cpp`.**
- [ ] **Step 4: Run — expect PASS.** Also configure a second tree with `-DCMAKE_DISABLE_FIND_PACKAGE_projectM4=ON` into `build-noprojectm` and confirm it builds and its tests pass.
- [ ] **Step 5: Commit** — `"feat(saverd): optional projectM MilkDrop source"`

---

### Task 7: PipeWire capture

**Files:**
- Create: `saverd/src/pipewire_capture.{hpp,cpp}`
- Modify: `saverd/CMakeLists.txt` (link `libpipewire-0.3` via pkg-config)

**Interfaces:**
- Produces:
  ```cpp
  class PipeWireCapture { public:
    static std::unique_ptr<PipeWireCapture> create(std::string& err); // pw_thread_loop; nullptr on failure
    void start(); void stop();                       // idempotent; stream exists only while started
    size_t latest(std::span<float> stereoOut);       // copies the most recent frames (≤ span/2), returns frames copied
  };
  ```
- Stream: `pw_stream` capture, `PW_KEY_MEDIA_TYPE=Audio`, `PW_KEY_MEDIA_CATEGORY=Capture`, `PW_KEY_STREAM_CAPTURE_SINK=true` (default sink monitor, follows default changes), F32 interleaved stereo 48 kHz, `PW_KEY_NODE_NAME=noctalia-saverd`. Ring buffer of 1 s guarded by a mutex.

- [ ] **Step 1: Write a manual probe** `saverd/tests/pw_probe.cpp` (built as `pw_probe`, not run by ctest): starts capture, prints RMS of `latest()` every 250 ms for 5 s.
- [ ] **Step 2: Implement `pipewire_capture.cpp`.**
- [ ] **Step 3: Verify manually** — run `build/saverd/pw_probe` while playing audio (`pw-play` any file, or music): RMS clearly > 0.001; with nothing playing: ≈ 0. Also confirm in `pw-cli ls Node` that `noctalia-saverd` disappears after the probe exits.
- [ ] **Step 4: Commit** — `"feat(saverd): PipeWire monitor capture"`

---

### Task 8: Saver orchestration, main loop, integration test

**Files:**
- Create: `saverd/src/saver.{hpp,cpp}`, `saverd/src/status.{hpp,cpp}`, `saverd/tests/test_saver.cpp`, `saverd/tests/integration/stream_client.py`
- Modify: `saverd/src/main.cpp`, `saverd/CMakeLists.txt` (ctest `integration_stream` runs `python3 stream_client.py $<TARGET_FILE:noctalia-saverd> ${CMAKE_CURRENT_SOURCE_DIR}/shaders/plasma.glsl`)

**Interfaces:**
- Consumes: everything above.
- Produces:
  ```cpp
  namespace status { void line(std::string_view); }   // writes + flushes stdout
  class Saver { public:
    Saver(const Options&, GpuContext&, Rotation&, std::unique_ptr<ShaderSource>, std::unique_ptr<Source> projectM /*nullable*/);
    void next();                                       // SIGUSR1: start transition to next item now
    const uint8_t* renderFrame(double tSeconds, const AudioFrame&); // returns top-down RGBA of width*height*4
    const Item* currentItem() const;
  };
  ```
- Saver rules: items switch every `durationSec`; transition = fade out 0.75 s → load next → fade in 0.75 s, except MilkDrop→MilkDrop which calls projectM load with smooth cut and no fade. Load failure → `warn item-failed <name>`, `markFailedAndAdvance`, retry immediately; if rotation becomes empty → render black and print `warn item-failed all` once. On each switch print `item <milkdrop|shader> <name>` and write the name to `<dirname(socket)>/current`.
- main: parse (exit 2 + `fatal args`), `flock(LOCK_EX|LOCK_NB)` on `<socket>.lock` (held → exit 4 *before touching the socket*), unlink stale socket, GPU create (fail → `fatal gpu <err>`, exit 3), discover + print warnings, PipeWire create when `audio=system` (fail → `warn pipewire-unavailable` and AudioMixer acts as Synthetic), StreamServer listen (fail → `fatal socket`, exit 1), `onClientCountChanged` starts/stops capture, print `ready WxH`. Loop: `poll` over server fds + a `signalfd` for SIGUSR1/SIGTERM/SIGINT; timeout = infinite when `!wantsFrame()`, else time until next frame slot at `maxFps`; on slot: mix audio, `renderFrame`, `publish`. SIGTERM/SIGINT → clean exit 0 (socket unlinked, lock released). `--dump-frames N --out DIR`: no socket; render N frames at t = i/30 into `DIR/frame-0000.png`… (stb_image_write), then exit 0.

- [ ] **Step 1: Write failing unit tests `test_saver.cpp`** (SKIP without GPU; use 2 bundled shaders, `durationSec = 5`)
  - `switches item after duration with fade`: frames at t=4.0 (A), t≈5.4 (mid fade, mean luminance lower than at 4.0), t=7.0 (B, `currentItem()` changed).
  - `next() switches early`.
  - `failing item is skipped`: pool with a broken `.glsl` and plasma → never shows the broken one; stdout contains `warn item-failed`.
- [ ] **Step 2: Write failing integration test `stream_client.py`** (stdlib only; exits non-zero on failure) — runs saverd with `--only <plasma> --size 320x180 --socket <tmp>/s.sock --audio synthetic`, waits for `ready 320x180`:
  - handshake: HELLO, REQUEST → BUFFER with fd (mmap 320*180*4 bytes, non-uniform pixels) then FRAME.
  - second REQUEST → FRAME with the other buffer id.
  - `second instance exits 4` (Review Focus 3): start another saverd on the same socket → exit code 4 within 2 s; first client still receives a FRAME afterwards.
  - SIGUSR1 → stdout gets a new `item shader plasma` line.
  - SIGTERM → exit 0, socket file gone.
  - `--size 3840x2160` → exit 2 and stdout `fatal args …`.
- [ ] **Step 3: Run — expect FAIL.** `cmake --build build && ctest --test-dir build --output-on-failure`
- [ ] **Step 4: Implement `saver.cpp`, `status.cpp`, `main.cpp`.**
- [ ] **Step 5: Run — expect PASS.** Then `build/saverd/noctalia-saverd --only saverd/shaders/aurora.glsl --dump-frames 3 --out /tmp/opencode/frames --size 1920x1080` and view one PNG with the read tool to sanity-check it looks right.
- [ ] **Step 6: Commit** — `"feat(saverd): orchestration, main loop and stream integration test"`

---

### Task 9: Noctalia plugin

Before starting, re-read `docs/superpowers/spikes/2026-12-06-lockscreen-pixelstream.md`; its answer to question 2 decides how the canvas gets its size (below assumes widget-entry settings `width`/`height` are needed; drop them if the host provides the box size).

**Files:**
- Create: `plugin/plugin.toml`, `plugin/translations/en.json`, `plugin/lib/config.luau`, `plugin/service.luau`, `plugin/canvas.luau`, `plugin/preview.luau`

**Interfaces:**
- Consumes: saverd CLI flags, status lines and exit codes (Global Constraints).
- Produces (`lib/config.luau`):
  ```lua
  M.socketPath() -> string                       -- pluginDataDir() .. "/saver.sock"
  M.resolveBinary(saverdPath: string) -> string? -- commandExists, else ~/.local/bin/noctalia-saverd if fileExists, else nil
  M.paletteArg() -> string                       -- "#rrggbb,#rrggbb,#rrggbb,#rrggbb" from getColor(primary, secondary, tertiary, surface)
  M.buildArgv(binary: string, cfg: {[string]: any}, palette: string?) -> {string}
      -- maps settings to the saverd flags 1:1 (render_resolution → --size, preset_duration → --duration,
      -- shuffle → --shuffle 0|1, plus --socket); --palette only when palette ~= nil
      -- (the service passes nil when use_theme_colors is false, so saverd uses its built-in palette)
  M.shellQuote(s: string) -> string              -- single-quote with '\'' escaping
  M.parseStatus(line: string) -> {kind: string, code: string?, rest: string?}?
  ```
- Manifest: plugin-level `[[setting]]` entries with the keys/types/defaults in Global Constraints — `mode` select, `preset_dir` folder, `shader_dir` folder, `preset_duration` int (min 10, max 3600), `shuffle` bool, `render_resolution` select, `max_fps` int (min 15, max 240), `max_brightness` double (min 0.2, max 1.0, step 0.05), `audio` select, `use_theme_colors` bool, `saverd_path` file (advanced). Entries: `[[service]] id="daemon" entry="service.luau"`; `[[desktop_widget]] id="canvas" entry="canvas.luau"` (+ `width`/`height` int settings defaulting to 3840/2160 if the spike requires them); `[[layer]] id="preview" entry="preview.luau" layer="overlay" anchors=["top","bottom","left","right"] keyboard="exclusive" output="focused"`. `dependencies = ["noctalia-saverd", "libprojectm (optional)"]`.

Service behavior:
- On load: read config; resolve binary (missing → `notifyError` once with the README install hint, stop). Start with `noctalia.runStream("exec " .. quoted argv joined, onLine)`. `onLine` → `parseStatus`: `item` → `noctalia.state.set("saver.item", name)`; `warn no-presets|no-projectm|pipewire-unavailable` → `notify` once per load with a short pointer to the README; `fatal gpu|args|socket` → set `fatal = true`, `notifyError` once.
- `update()` every 2000 ms: `noctalia.processMatches(cb, "noctalia-saverd", socketPath)`; if not running, not `fatal`, and backoff elapsed → restart; record crash timestamps; delay sequence 1, 2, 4, 8, 16, 30 s; 5 crashes within 120 s → `notifyError` once and stop.
- Theme changes: read `noctalia.getSetting("theme")` at load so a theme change reloads the script (which restarts saverd with the new palette). No `onConfigChanged` handler — reload-on-change restarts saverd for plugin setting changes too.
- `onIpc(event, payload)`: `next` → `runAsync({"pkill","-USR1","-f","noctalia-saverd.*" .. socketPath})`; `info` → `notify("Screensaver", current item from state or the `current` file)`; `preview` with payload `show|hide` → `noctalia.layer.show/hide("gammons/noctalia-screensaver:preview")`.
- Idle sanity check at load via `noctalia.getSetting("idle.behavior")`: warn once if no enabled `lock` action, or if an enabled `screen_off` behavior has `locked_timeout` unset/0, or `screen_off.timeout < lock.timeout` while `locked_timeout` is 0.
- `onExit`: nothing extra (runStream is terminated by the runtime).

Canvas: renders `ui.pixelStream({ key = "saver", path = socketPath, width = W, height = H, fit = "cover" })`, no input callbacks.
Preview: `layer.render(ui.column({ fill = "#000000", flexGrow = 1, onClick = hide }, { ui.pixelStream({ key="saver", path=socketPath, width=<output width>, height=<output height>, fit="cover", onPointerDown=hide, onKeyEvent=hide, onTextInput=hide }) }))`, output size from `noctalia.outputs()` matching `layer.outputName()`.

- [ ] **Step 1: Write the manifest, translations (every `label_key`/`description_key` present), and `lib/config.luau`.**
- [ ] **Step 2: Verify the manifest loads** — symlink `plugin/` to `~/.local/share/noctalia/plugins/noctalia-screensaver`, `noctalia msg plugins enable gammons/noctalia-screensaver`; `noctalia msg plugins list` shows it enabled with no manifest error in the Noctalia log; Settings → Plugins shows every setting with readable labels.
- [ ] **Step 3: Write `service.luau`; verify** — with `build/saverd/noctalia-saverd` installed via `cmake --install build --prefix ~/.local`: `pgrep -af noctalia-saverd` shows exactly one process whose args match the settings (`--size 1920x1080 --max-brightness 0.8 --palette '#…'`). Change `max_brightness` in Settings → the process restarts with the new value. `kill -9` it → restarts within ~3 s; kill 5 times quickly → one error notification and no further restarts.
- [ ] **Step 4: Write `canvas.luau` and `preview.luau`; verify** — `noctalia msg plugin gammons/noctalia-screensaver:daemon all preview show` → full-screen visuals; click → hides. `… all next` → a new `item` within a second; `… all info` → notification names it.
- [ ] **Step 5: Lock screen verification (human)** — add the `[lockscreen_widgets]` snippet from the spec in `~/.config/noctalia/screensaver.toml`; human runs `noctalia msg session lock`, checks visuals behind the login box, unlocks. Confirm `pgrep` shows saverd idle afterward (CPU ≈ 0 in `top` within 5 s).
- [ ] **Step 6: Commit** — `git add plugin && git commit -m "feat(plugin): service, lock screen canvas and preview layer"`

---

### Task 10: Install script, presets helper, README, end-to-end check

**Files:**
- Create: `scripts/install.sh`, `scripts/fetch-presets.sh`, `plugin/README.md`, top-level `README.md` (short: what it is, link to `plugin/README.md`)

**Interfaces:**
- `scripts/install.sh`: `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build && cmake --install build --prefix ~/.local`, then symlink `plugin/` into `~/.local/share/noctalia/plugins/noctalia-screensaver` (replace an existing symlink, refuse to overwrite a real directory) and print the enable command.
- `scripts/fetch-presets.sh [DEST]`: default DEST `~/.local/share/noctalia-screensaver/presets`; `git clone --depth 1 https://github.com/projectM-visualizer/presets-cream-of-the-crop DEST`, or `git -C DEST pull --ff-only` if it exists; print the `.milk` count.

README (`plugin/README.md`) sections, in order: What it does · Requirements (Noctalia ≥ 5.5 / plugin API 50, a GPU with Mesa EGL, PipeWire, optional `libprojectm` 4 — `pacman -S libprojectm`) · Install (`scripts/install.sh`, enable command) · **MilkDrop presets** (presets are user-supplied and the visuals depend on what you install; Cream of the Crop recommendation and link; `scripts/fetch-presets.sh`; any folder of `.milk` files works via `preset_dir`; what happens without presets) · Lock screen setup (the `[lockscreen_widgets]` snippet with values confirmed by the spike, one widget per monitor) · Idle timeline (the `[idle]` snippet from the spec and what each value does) · Settings table · Keybinds/IPC (`preview show|hide`, `next`, `info`) · Writing shaders (the uniform contract from Task 5) · Troubleshooting (each `warn`/`fatal` code and its fix; how to read the Noctalia log) · License (MIT; bundled shaders' licenses).

- [ ] **Step 1: Write both scripts; run `shellcheck scripts/*.sh`** (install with pacman if missing) — expect no warnings.
- [ ] **Step 2: Run `scripts/fetch-presets.sh`** — expect a printed count in the thousands.
- [ ] **Step 3: Write the READMEs.**
- [ ] **Step 4: End-to-end check from a clean install** — `rm -rf build && scripts/install.sh`; enable plugin; `preview show` with `mode = milkdrop` shows MilkDrop presets reacting to music; with music stopped, visuals keep moving after ~2 s (synthetic fallback); set `idle.behavior.lock.timeout = 60` and `screen-off.locked_timeout = 120` temporarily, walk away (human): lock at 1 min with visuals, screen off ~2 min later, saverd CPU ≈ 0 while off; unlock works. Restore the human's real timings afterward.
- [ ] **Step 5: Commit** — `git add scripts plugin/README.md README.md && git commit -m "docs: install scripts, preset helper and README"`
