# Noctalia Screensaver

MilkDrop presets and GLSL shaders on the [Noctalia](https://noctalia.dev) lock screen,
playing behind the login box and reacting to system audio.

![MilkDrop preset "flexi - color strike aaa"](docs/images/hero-color-strike.webp)

<table>
  <tr>
    <td><img src="docs/images/milkdrop-kaleidoscope.webp" alt="MilkDrop: Shifter-yak (yetanotherkaleidoscope) 01"><br><sub>MilkDrop: Shifter-yak (yetanotherkaleidoscope) 01</sub></td>
    <td><img src="docs/images/milkdrop-dual-duel.webp" alt="MilkDrop: suksma - dual duel - bmw"><br><sub>MilkDrop: suksma - dual duel - bmw</sub></td>
    <td><img src="docs/images/milkdrop-fate-spindle.webp" alt="MilkDrop: suksma - fate spindle"><br><sub>MilkDrop: suksma - fate spindle</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/shader-flow-field.webp" alt="Shader: flow-field"><br><sub>Shader: flow-field</sub></td>
    <td><img src="docs/images/shader-tunnel.webp" alt="Shader: tunnel"><br><sub>Shader: tunnel</sub></td>
    <td><img src="docs/images/shader-voronoi-glass.webp" alt="Shader: voronoi-glass"><br><sub>Shader: voronoi-glass</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/shader-aurora.webp" alt="Shader: aurora"><br><sub>Shader: aurora</sub></td>
    <td><img src="docs/images/shader-starfield.webp" alt="Shader: starfield"><br><sub>Shader: starfield</sub></td>
    <td><img src="docs/images/shader-plasma.webp" alt="Shader: plasma"><br><sub>Shader: plasma</sub></td>
  </tr>
</table>

<sub>Screenshots are frames rendered by `noctalia-saverd` at 1280x720 with the synthetic audio
signal. MilkDrop presets are from projectM's
[Cream of the Crop](https://github.com/projectM-visualizer/presets-cream-of-the-crop) pack,
by many authors (names in the captions); they are not part of this repository. The shaders are
the six bundled, original ones.</sub>

## Features

- MilkDrop presets via libprojectM 4, plus six bundled GLSL shaders (Shadertoy-style, easy to extend)
- Reacts to system audio through PipeWire, with a synthetic signal when nothing is playing
- Runs only while the screen is on: no frame requests means no GPU work and no audio capture
- Never captures the screen; if the renderer is missing or crashes you get the plain lock screen
- Brightness cap for OLED panels, theme colors passed to shaders, configurable resolution and FPS
- Preview overlay, bar widget and Control Center tile to audition and skip visuals
- Favorite or hide visuals with a keypress while previewing, and optionally play favorites only
- Validates your `[idle]` config and tells you when the timings would hide the visuals

## Requirements

- Noctalia 5.5 or newer (plugin API 50)
- A GPU with Mesa EGL and OpenGL 3.3 (tested on AMD)
- PipeWire (optional; without it the visuals use a synthetic audio signal)
- libprojectM 4 for MilkDrop presets (optional; on Arch `pacman -S libprojectm`). Without it
  `noctalia-saverd` builds shaders-only
- To build: CMake 3.24+, Ninja, a C++20 compiler, EGL/GBM/epoxy/PipeWire development packages,
  and `git` with network access (the first configure fetches Catch2 and stb)

## Quick install

```sh
git clone https://github.com/gammons/noctalia-screensaver.git
cd noctalia-screensaver
scripts/install.sh                                   # build, install noctalia-saverd to ~/.local, link the plugin
scripts/fetch-presets.sh                             # download the Cream of the Crop MilkDrop presets
noctalia msg plugins enable gammons/screensaver
```

Alternatively, add this repository as a Noctalia plugin source and enable the plugin from it.
The renderer is not part of the plugin, so you still need to build and install it once with
`scripts/install.sh --renderer-only` (`~/.local/bin` is found even when it is not on
Noctalia's `PATH`). Use that flag rather than plain `scripts/install.sh`: the plain script
links the plugin into `~/.local/share/noctalia/plugins`, and Noctalia's local data dir
outranks every source, so the link would shadow the source copy and updates would never apply.
If you already ran the plain script, remove the link first:
`rm ~/.local/share/noctalia/plugins/screensaver`.

```sh
git clone https://github.com/gammons/noctalia-screensaver.git && cd noctalia-screensaver
scripts/install.sh --renderer-only
noctalia msg plugins source add gammons git https://github.com/gammons/noctalia-screensaver
noctalia msg plugins enable gammons/screensaver
```

**Upgrading from 0.3:** the plugin id changed from `gammons/noctalia-screensaver` to
`gammons/screensaver`. `scripts/install.sh` replaces the old plugin link, and the plugin copies
your favorites and hidden items over on first start. Plugin settings are **not** migrated:
set them again in Settings → Plugins. Replace the old id with the new one in
your widget configs (`type = "gammons/screensaver:canvas"`, and so on) and disable the old
plugin id (`noctalia msg plugins disable gammons/noctalia-screensaver`).

Then set up the lock screen and idle timeline below. Try the visuals right away without locking:

```sh
noctalia msg plugin gammons/screensaver:daemon all preview show
```

## Lock screen setup

Add the canvas widget with one widget table per monitor, using the output's **logical**
size, for example in `~/.config/noctalia/screensaver.toml`:

```toml
[lockscreen_widgets.widget.screensaver]
type = "gammons/screensaver:canvas"
output = "DP-2"          # your connector
cx = 1920.0              # half the output's logical width
cy = 1080.0              # half the output's logical height
box_width = 3840.0       # output logical width
box_height = 2160.0      # output logical height

[lockscreen_widgets.widget.screensaver.settings]
background = false       # without these three lines Noctalia draws a card and padding
background_padding = 0.0 # behind the widget, leaving a ~30-40px border
background_radius = 0.0
```

**Gotcha:** the GUI state in `~/.local/state/noctalia/settings.toml` overrides config files.
The widget does not appear unless it is listed first in that file's
`[lockscreen_widgets] widget_order` (and `enabled = true`); the easiest way is
`noctalia msg lockscreen-widgets-edit`. See the
[detailed lock screen setup](screensaver/README.md#lock-screen-setup) for multiple
monitors and the exact `settings.toml` edit.

## Idle timeline

Noctalia owns the idle timeline; the saver plays from lock until the screen turns off:

```toml
[idle.behavior.lock]
action = "lock"
timeout = 300          # idle seconds until the session locks and the visuals start

[idle.behavior.screen-off]
action = "screen_off"
timeout = 300          # idle seconds until screen off while unlocked
locked_timeout = 900   # idle seconds until screen off while locked (visuals run 900 - 300 = 600 s)
```

## Bar widget & Control Center tile

Optional. The bar widget (`gammons/screensaver:widget`) and the Control Center tile
(`gammons/screensaver:toggle`) show the current preset or shader and turn red when the
renderer has a problem. Left click shows the preview, right click skips to the next item. See
[the plugin docs](screensaver/README.md#bar-widget--control-center-tile) for the
config.

## Favorites and hiding

Open the preview, **click the visuals once** to enable keys (the display says "Click to use
keys"), then:

| Key | Action |
|---|---|
| `F` | Toggle favorite (♥) |
| `X` | Hide the item; it never plays again |
| `←` / `→` | Previous / next item |
| `Esc` | Close the preview (clicks never close it) |

Set the **Play** setting to "Favorites only" to rotate just your favorites (with none, everything
plays and you are told once). Hidden items never play; the `unhide-all` IPC event brings them
back. A lock or preview that starts after the screensaver has been idle for at least 10 s
begins on a new item. The lists live in
`~/.local/state/noctalia/plugins/data/gammons/screensaver/library.json`. Everything
else, including IPC events for keybinds (`favorite`, `hide`, `prev`, `unhide-all`), is in the
[plugin docs](screensaver/README.md#favorites-hidden-items-and-audition-mode).

## How it works

Noctalia's idle logic locks the session, and the lock screen instantiates this plugin's canvas
widget. The widget connects to the Unix socket of `noctalia-saverd`, a small C++ renderer that
the plugin's service supervises, and Noctalia pulls frames from it on demand. When the screen
turns off Noctalia stops requesting frames, so the renderer goes idle and PipeWire audio
capture stops about two seconds later. Unlocking removes the widget and closes the connection.

## Writing your own shaders

Drop Shadertoy-style `.glsl` files that define `mainImage(out vec4, in vec2)` into a folder
and point the `shader_dir` setting at it. Available uniforms are `iTime`, `iResolution`,
`iFrame`, `uAudio` (bass, mid, treble, level) and `uPalette[4]` (the Noctalia theme); see
[Writing shaders](screensaver/README.md#writing-shaders).

## Documentation

[`screensaver/README.md`](screensaver/README.md) is the detailed reference:
settings, IPC and keybinds, shader authoring and troubleshooting. Repository layout:

- `screensaver/` – the Noctalia plugin (service, lock screen canvas widget, preview layer)
- `saverd/` – `noctalia-saverd`, the C++20 renderer the plugin supervises
- `scripts/` – `install.sh` and `fetch-presets.sh`
- `catalog.toml` – plugin source index for Noctalia

## License and credits

MIT, see [LICENSE](LICENSE). The bundled shaders are original work, also MIT. MilkDrop
presets you download have their own authors and licenses.

Built on [projectM](https://github.com/projectM-visualizer/projectm), the MilkDrop-compatible
visualizer library, and made for [Noctalia](https://noctalia.dev). MilkDrop presets in the
screenshots are from projectM's Cream of the Crop pack.
