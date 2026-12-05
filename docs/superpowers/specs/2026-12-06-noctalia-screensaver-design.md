# Noctalia Screensaver — Design

Date: 2026-12-06
Status: Approved

## Goal

A Noctalia v5 plugin, "Noctalia Screensaver", that plays striking visuals —
MilkDrop presets (via projectM) and custom GLSL shaders — **on Noctalia's lock
screen**, behind the login box, after the session goes idle. It should feel
like classic xscreensaver: walk away, the screen locks with visuals playing;
press a key and the login box appears over them.

Target environment (the author's machine, also the reference for testing):
SwayFX 0.6.1 (sway 1.12), Noctalia 5.6.0, AMD Radeon 880M/890M (Mesa 26.3),
PipeWire 1.6, primary display ASUS PG32UCDM (3840×2160 QD-OLED, scale 1).

Success criteria:

1. After the configured idle time the session locks and visuals play full
   screen behind Noctalia's login box.
2. Fingerprint/password unlock, lock transitions, and the login box keep
   working unchanged.
3. Visuals react to system audio when something is playing and keep moving
   (synthetic signal) when it is silent.
4. After a configurable time locked, the screen turns off and rendering stops.
5. A missing renderer, missing presets, or a crash never prevents locking or
   unlocking; at worst the plain lock screen is shown.

## Constraints discovered during research

- Noctalia v5 plugins are Luau scripts in isolated VMs; they cannot do GPU
  rendering themselves. `ui.pixelStream` (plugin_api 40, `fit` at 50) displays
  RGBA frames from a companion process over a `SOCK_SEQPACKET` socket with
  memfd-backed shared buffers.
- pixelStream frames are capped at 4096 px per side and 4,194,304 pixels in
  total, so native 4K (8.3 MP) is impossible; we render at ≤ 2560×1440 and the
  control scales with `fit = "cover"`.
- While the session is locked the compositor shows only lock surfaces, so a
  plugin `[[layer]]` overlay cannot appear over the lock screen. Lock screen
  widgets use the same widget types as desktop widgets, and community plugins
  already ship desktop widgets that appear on the lock screen.
- Plugins can read config (`noctalia.getSetting`) but cannot write it; idle
  timing stays in the user's Noctalia `[idle]` config.
- Arch ships libprojectM 4 as `extra/libprojectm` (4.1.8); the separate
  `projectm` package is the old 3.x app. No MilkDrop presets are installed by
  default.

## Approach

**Primary (Approach 1):** a plugin `[[desktop_widget]]` that is a single
full-size `ui.pixelStream`, placed in `[lockscreen_widgets]`, fed by a C++
companion renderer `noctalia-saverd`.

**Fallback (Approach 2):** if the feasibility spike shows pixelStream cannot
work on the lock surface, the same renderer feeds a pre-lock full-screen
`[[layer]]` overlay instead, and Noctalia's normal lock takes over later.

Rejected: replacing Noctalia's locker with `swaylock-plugin` (loses the
Noctalia lock screen, the point of the integration).

### Phase 0 — feasibility spike (throwaway)

Before any real implementation, verify with throwaway code:

1. A plugin desktop widget can be placed in `[lockscreen_widgets]` and sized
   to the full output.
2. `ui.pixelStream` inside it connects and keeps sending `REQUEST`s while the
   session is locked (test with a trivial companion that streams a moving
   gradient).
3. The login box remains usable on top of the widget.
4. A 1920×1080 stream upscaled to 3840×2160 looks acceptable and holds frame
   rate.

Outcome decides Approach 1 vs. 2. Spike code is deleted afterwards.

## Repository layout

```
noctalia-screensaver/
├── plugin/                      # installed as ~/.local/share/noctalia/plugins/noctalia-screensaver/
│   ├── plugin.toml
│   ├── service.luau             # supervises noctalia-saverd
│   ├── canvas.luau              # lock screen pixelStream widget
│   ├── preview.luau             # on-demand overlay layer
│   ├── lib/                     # shared Luau modules (settings → args, etc.)
│   ├── translations/en.json
│   └── README.md
├── saverd/                      # C++20, CMake → `noctalia-saverd`
│   ├── src/
│   ├── shaders/                 # bundled GLSL hacks (permissive licenses only)
│   └── tests/
├── scripts/fetch-presets.sh
└── docs/
```

Plugin id: `gammons/noctalia-screensaver` (directory `noctalia-screensaver`),
`plugin_api = 50` (needs pixelStream 40, `fit` 50, `[[layer]]` 36,
`getColor` 31, `require` 22, service lifecycle 17).

## Components

### `noctalia-saverd` (C++20, CMake)

One long-running process. Units, each with a narrow interface:

- **GpuContext** — headless EGL (GBM device or `EGL_MESA_platform_surfaceless`),
  OpenGL 3.3 core context, an FBO at render resolution, readback into a
  shared-memory buffer (PBO-based async readback where it helps).
- **Source** interface — `render(timeSeconds, const AudioFrame&)`,
  `name()`, `load(path) -> bool`.
  - **ProjectMSource** — libprojectM 4; feeds PCM, handles preset loading and
    projectM's native soft cuts. Compiled in only when libprojectM 4 is found
    (`SAVERD_WITH_PROJECTM`).
  - **ShaderSource** — Shadertoy-style fragment shaders. Uniforms: `iTime`,
    `iResolution`, `iFrame`, `uAudio` (bass/mid/treble/level), `uPalette[4]`
    (vec3 colors). A small prelude adapts `mainImage(out vec4, in vec2)`.
- **Rotation** — builds the item pool from `mode`, `preset_dir`, the bundled
  shaders and `shader_dir`; cycles every `preset_duration` (shuffled or
  ordered); fades through black between items except MilkDrop→MilkDrop (soft
  cut); keeps a per-run skip list of items that failed to load/compile.
- **AudioInput** — PipeWire capture stream on the default sink's monitor;
  ring buffer of recent samples; silence detector (RMS below threshold for
  ≥ 2 s); synthetic generator (slow pink noise + soft ~100 bpm pulse);
  crossfades between real and synthetic. `audio = synthetic` skips capture,
  `audio = off` feeds silence.
- **PostProcess** — final pass that multiplies by `max_brightness`.
- **StreamServer** — Noctalia pixelStream protocol v1 server on a Unix
  `SOCK_SEQPACKET` socket: handles `HELLO`/`REQUEST`, attaches two memfd
  buffers (`MFD_ALLOW_SEALING` + `F_SEAL_SHRINK`) via `BUFFER`, answers each
  `REQUEST` with `FRAME`, never writes a buffer between its `FRAME` and the
  next `REQUEST`, answers immediately on a new connection, closes on any
  protocol violation. Multiple simultaneous clients (e.g. canvases on two
  monitors, or canvas + preview) are supported: each connection gets its own
  buffer pair and is served copies of the same most recent rendered frame;
  rendering is paced by the fastest outstanding `REQUEST`, capped at
  `max_fps`.
- **Control** — rendering happens only on demand (an outstanding `REQUEST`),
  capped at `max_fps`. With no client, the process sleeps in `poll()`.
  `SIGUSR1` → next item; `SIGTERM` → clean exit. The current item name is
  written to `$PLUGIN_DATA/current` for the `info` IPC.
- **CLI** — all settings arrive as flags (`--mode`, `--preset-dir`,
  `--shader-dir`, `--duration`, `--shuffle`, `--size WxH`, `--max-fps`,
  `--max-brightness`, `--audio`, `--palette '#rrggbb,...'`, `--socket`),
  plus `--dump-frames N --out DIR` for offline review.

### Plugin (Luau)

- **`[[service]] daemon`** (`service.luau`)
  - On load: builds the `noctalia-saverd` argument list from settings and
    the palette (`noctalia.getColor`), starts it with `noctalia.runAsync`
    (argument-array form), socket at `noctalia.pluginDataDir() .. "/saver.sock"`.
  - Supervises: restarts on exit with backoff 1 s → 2 s → 4 s … ≤ 30 s; after
    5 crashes within 2 minutes stops and notifies once.
  - `onConfigChanged` (plugin settings or theme colors): restart with new args.
  - `onExit`: terminates the renderer.
  - Sanity check via `noctalia.getSetting("idle")`: warn once if the lock
    behavior is disabled, or the screen-off behavior would fire before the
    lock, or no `locked_timeout` is set on screen-off.
  - `onIpc`: `next` (signal `SIGUSR1`), `info` (notify with the current item),
    `preview show|hide` (show/hide the preview layer).
- **`[[desktop_widget]] canvas`** (`canvas.luau`) — renders one
  `ui.pixelStream({ key = "saver", path = <socket>, width = W, height = H, fit = "cover" })`
  filling the widget box. No input callbacks (the lock screen owns input).
- **`[[layer]] preview`** (`preview.luau`) — overlay layer, anchored to all
  edges, `keyboard = "exclusive"`, hidden by default; shows the same stream
  full screen; any key or click hides it. Used to audition visuals without
  locking.

## Data flow and timeline

| Idle time | Event | Owner |
|---|---|---|
| `idle.behavior.lock.timeout` (e.g. 300 s) | Session locks; lock surface shows the canvas widget behind the login box | Noctalia idle + lock |
| immediately | Noctalia connects to the socket; saverd answers with the current frame, then renders per `REQUEST` | pixelStream |
| `screen-off.locked_timeout` (e.g. 900 s) | Monitors off; Noctalia stops drawing → no `REQUEST`s → saverd idles | Noctalia idle |
| `lock-and-suspend` timeout | Suspend as today | Noctalia idle |
| user returns | Input wakes the screen; login box over running visuals; unlock removes the widget → connection closes → saverd idles | Noctalia |

Per frame in saverd: `REQUEST` → read latest 1024 audio samples (real or
synthetic per silence detector) → active source renders into FBO at render
resolution → brightness pass → readback into the free buffer → `FRAME`.

The README documents the required Noctalia config:

```toml
[idle.behavior.lock]
action = "lock"
timeout = 300

[idle.behavior.screen-off]
action = "screen_off"
timeout = 300          # while unlocked
locked_timeout = 900   # how long the saver plays on the lock screen

[lockscreen_widgets]
enabled = true

[lockscreen_widgets.widget.screensaver]
type = "gammons/noctalia-screensaver:canvas"
output = "DP-2"
cx = 1920.0
cy = 1080.0
box_width = 3840.0
box_height = 2160.0
```

(Exact widget keys are confirmed by the Phase 0 spike.)

## Settings (plugin-level `[[setting]]`)

| Key | Type | Default | Meaning |
|---|---|---|---|
| `mode` | select `milkdrop`/`shaders`/`mixed` | `mixed` | Which sources rotate |
| `preset_dir` | string | `~/.local/share/noctalia-screensaver/presets` | MilkDrop presets (recursive) |
| `shader_dir` | string | `""` | Extra GLSL shaders, added to the bundled set |
| `preset_duration` | int (s) | 60 | Seconds per item |
| `shuffle` | bool | true | Random vs. alphabetical order |
| `render_resolution` | select `1280x720`/`1920x1080`/`2560x1440` | `1920x1080` | Render size; scaled up by the lock screen |
| `max_fps` | int | 60 | Frame-rate cap |
| `max_brightness` | float 0.2–1.0 | 0.8 | OLED-friendly brightness limit |
| `audio` | select `system`/`synthetic`/`off` | `system` | `system` = real audio with synthetic fallback |
| `use_theme_colors` | bool | true | Pass Noctalia palette to shaders |
| `saverd_path` | string | `noctalia-saverd` | Binary path if not on `PATH` |

Idle timing and widget placement deliberately stay in Noctalia's own config.

## Content

- **MilkDrop presets are user-supplied.** The README has a "MilkDrop presets"
  section: recommends the Cream of the Crop pack
  (`github.com/projectM-visualizer/presets-cream-of-the-crop`), explains any
  folder of `.milk` files works, and documents `preset_dir`.
  `scripts/fetch-presets.sh` shallow-clones the pack into the default
  `preset_dir`.
- **libprojectM 4 is a user-installed dependency** (`pacman -S libprojectm`
  on Arch, or a source build elsewhere),
  documented in the README. Without it saverd builds shaders-only.
- **Bundled shaders:** 6–8 shaders that look good without audio (e.g.
  plasma, aurora, flow field, Voronoi glass, starfield, tunnel). Only
  original or permissively licensed (MIT/CC0) code; each file carries a
  license header. No Shadertoy code under CC BY-NC-SA.

## Error handling

| Failure | Behavior |
|---|---|
| saverd binary missing | One notification with install hint; canvas stays empty; plain lock screen works |
| saverd crashes | Restart with backoff; Noctalia keeps last frame and reconnects every second; after 5 crashes / 2 min, stop and notify |
| No GPU / EGL init fails | saverd exits with a clear message and a distinct exit code; service notifies once, no retry loop |
| PipeWire unavailable | Fall back to synthetic audio; log a warning |
| No presets / no libprojectM | MilkDrop removed from the pool; one notification pointing to the README; `mode = milkdrop` falls back to shaders rather than black |
| Preset/shader fails to load or compile | Skip, log the name, add to the per-run skip list |
| Malformed protocol traffic | Connection closed per protocol; Noctalia reconnects; saverd resends the current frame |

Security: the socket lives in the plugin data dir with `0700` permissions;
Noctalia only accepts same-user peers. saverd never captures the screen, so
desktop contents never appear on the lock screen.

## Testing

- **saverd unit tests (Catch2):** protocol encode/decode and the
  HELLO → REQUEST → BUFFER/FRAME sequence over a `socketpair`; silence
  detection and real↔synthetic crossfade; rotation order and skip list;
  preset/shader discovery including empty and missing directories.
- **Headless render test:** render N frames of every bundled shader
  offscreen; assert frames are non-blank, not uniform, and mean luminance
  respects `max_brightness`.
- **`--dump-frames`** for manual visual review.
- **Plugin:** manual checks via IPC (`preview show`, `next`, `info`) and a
  scripted lock/unlock smoke test (`noctalia msg session lock`, verify the
  socket gets a client, unlock).
- **Phase 0 spike** runs first and gates the approach.

## Out of scope for v1

- xscreensaver hacks and other source types (the Source interface allows
  adding them later).
- Per-monitor different visuals; a second monitor gets its own canvas widget
  showing the same stream.
- A bar widget, panel UI, or preset browser.
- Writing Noctalia idle config on the user's behalf.
- Publishing to the community plugin repo (README/thumbnail can come later).
