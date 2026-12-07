# Screensaver

Plays MilkDrop presets and GLSL shaders on Noctalia's lock screen, behind the login box,
reacting to system audio. A small renderer, `noctalia-saverd`, does the drawing; this plugin
supervises it and streams its frames into the lock screen.

![MilkDrop preset "flexi - color strike aaa" playing](screenshots/color-strike.webp)

## Plugin

| Field | Value |
| --- | --- |
| ID | `gammons/screensaver` |
| Entries | Service: `daemon`; desktop widget: `canvas`; layer: `preview`; bar widget: `widget`; shortcut: `toggle` |

- `daemon` supervises the renderer and answers the IPC events below.
- `canvas` is the lock screen widget that shows the stream.
- `preview` is a full-screen overlay for auditioning visuals without locking.
- `widget` is an optional bar glyph; `toggle` is an optional Control Center tile.

## Requirements

- **`noctalia-saverd`**, the companion renderer. Plugins cannot ship compiled code, so you
  build it once from the [project repository](https://github.com/gammons/noctalia-screensaver).
  It needs no sudo and installs to `~/.local/bin`, which the plugin finds even when it is
  not on Noctalia's `PATH`:

  ```sh
  git clone https://github.com/gammons/noctalia-screensaver.git
  cd noctalia-screensaver
  scripts/install.sh --renderer-only
  ```

  The build needs CMake ≥ 3.24, Ninja, a C++20 compiler, the development packages for
  EGL/GBM/epoxy/PipeWire (and projectM, if wanted), and `git` with network access: the first
  configure fetches Catch2 and stb. CMake tells you what is missing. Build details are in
  the [repository README](https://github.com/gammons/noctalia-screensaver#readme).
- **`libprojectm (optional)`**: libprojectM 4 for MilkDrop presets. On Arch:
  `pacman -S libprojectm` (4.1.x in `extra`; the `projectm` package is the old 3.x app and
  does not work). Without it, `noctalia-saverd` builds shaders-only.
- Noctalia 5.5.0 or newer (plugin API 52).
- A GPU with Mesa EGL and OpenGL 3.3 (tested on AMD).
- PipeWire for system audio (without it the visuals use a synthetic audio signal).

## Usage

### Install

Install the plugin from the Noctalia plugin store (or enable it from a plugin source), build
the renderer once as described under [Requirements](#requirements), then enable it:

```sh
noctalia msg plugins enable gammons/screensaver
```

To work from a checkout instead, `scripts/install.sh` (without `--renderer-only`) builds the
renderer and also links the plugin into Noctalia:

```sh
git clone https://github.com/gammons/noctalia-screensaver.git && cd noctalia-screensaver
scripts/install.sh
noctalia msg plugins enable gammons/screensaver
```

`scripts/install.sh` configures a Release build with `CMAKE_INSTALL_PREFIX=$HOME/.local`,
installs `noctalia-saverd` to `~/.local/bin` and the bundled shaders to
`~/.local/share/noctalia-saverd/shaders`, and symlinks `screensaver/` to
`~/.local/share/noctalia/plugins/screensaver`. It replaces an existing symlink at
that path but refuses to overwrite a real directory.

If you install the plugin from a Noctalia plugin source instead
(`noctalia msg plugins source add gammons git https://github.com/gammons/noctalia-screensaver`),
run `scripts/install.sh --renderer-only`: it builds and installs only `noctalia-saverd` and
skips the symlink, which would otherwise shadow the source's copy (Noctalia's local data dir
outranks every source). If you already ran the plain script, remove that link first:
`rm ~/.local/share/noctalia/plugins/screensaver`. (The plain script also removes the link
left by the old plugin id, `~/.local/share/noctalia/plugins/noctalia-screensaver`, when it
points into the checkout.)

The bundled shader directory is baked into the binary at configure time from the install
prefix. If you build by hand, configure with the prefix you install to, or the renderer
looks in the wrong place and shows black (`warn item-failed` for every shader):

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$HOME/.local"
cmake --build build && cmake --install build
```

`~/.local/bin` is found even when it is not on Noctalia's `PATH`. A custom `saverd_path`
setting must keep the binary name `noctalia-saverd`: the plugin tells instances apart by
that process name.

`scripts/install.sh` restarts a running `noctalia-saverd` so a new binary takes effect (the
service relaunches it). Noctalia hot-reloads edited `.luau` files; manifest changes are
picked up on the next config reload.

### MilkDrop presets

MilkDrop presets are **not bundled**. They are user-supplied, and the look of the screensaver
depends on what you install. The recommended pack is
[Cream of the Crop](https://github.com/projectM-visualizer/presets-cream-of-the-crop)
(about 10,000 curated presets):

```sh
scripts/fetch-presets.sh            # into ~/.local/share/noctalia-screensaver/presets
scripts/fetch-presets.sh ~/presets  # or anywhere else
```

The script shallow-clones the pack, or runs `git pull --ff-only` if it is already there, and
prints the number of `.milk` files. Any folder of `.milk` files works: point the
`preset_dir` setting at it (it is searched recursively).

Without presets, or without libprojectM, MilkDrop is skipped, the bundled shaders play
instead (even with `mode = milkdrop`), and you get one notification explaining why.

### Lock screen setup

Noctalia's lock screen shows widgets from `[lockscreen_widgets]`. Add the canvas widget
(for example in `~/.config/noctalia/screensaver.toml`) with one widget table per monitor:

```toml
[lockscreen_widgets.widget.screensaver]
type = "gammons/screensaver:canvas"
output = "DP-2"          # your connector
cx = 1920.0              # half the output's logical width
cy = 1080.0              # half the output's logical height
box_width = 3840.0       # output logical width
box_height = 2160.0      # output logical height

[lockscreen_widgets.widget.screensaver.settings]
background = false       # Noctalia draws a rounded card + padding behind widgets by default;
background_padding = 0.0 # without these three lines you get a ~30-40px border
background_radius = 0.0
```

Use the output's **logical** size (after scaling). The canvas also has its own `width` and
`height` widget settings that default to 3840 and 2160. Set them to the output's logical
size for other monitors; they appear in the widget's settings in the lock screen widget
editor, or in the `.settings` table above (`width = 2560`, `height = 1440`).

For a second monitor, add a second table (for example
`[lockscreen_widgets.widget.screensaver-dp3]`) with its own `output`, `cx`, `cy`, `box_*`
and `width`/`height`. Both show the same stream.

**The GUI state overrides config files.** `~/.local/state/noctalia/settings.toml` takes
precedence over `~/.config/noctalia/*.toml`. A widget defined only in a config file does not
appear unless it is listed in `widget_order` there, and `enabled = false` there beats
`enabled = true` in your config. Either add the widget through the editor:

```sh
noctalia msg lockscreen-widgets-edit
```

or edit `~/.local/state/noctalia/settings.toml` (with Noctalia not rewriting it at the same
time):

```toml
[lockscreen_widgets]
enabled = true
widget_order = [
    "screensaver",                       # first = drawn beneath the login box
    "lockscreen-login-box@DP-2",
    # ...the rest of your existing entries
]
```

The canvas must come **first** in `widget_order`; widgets are drawn in list order, and the
login box has to be on top.

### Idle timeline

Noctalia owns the idle timeline. Put this in your Noctalia config:

```toml
[idle.behavior.lock]
action = "lock"
timeout = 300          # idle seconds until the session locks and the visuals start

[idle.behavior.screen-off]
action = "screen_off"
timeout = 300          # idle seconds until screen off while unlocked
locked_timeout = 900   # idle seconds (from when you stopped using the machine) until the
                       # screen turns off while locked
```

Both timeouts count from the start of idle, so the saver plays for
`locked_timeout - lock.timeout`. With these values: after 5 minutes idle the screen locks
with visuals playing, and 15 minutes after the idle start the screen turns off, so the
visuals run for 10 minutes. Suspend behaves as before
(for example a `lock-and-suspend` behavior). While the screen is off Noctalia stops
requesting frames, so `noctalia-saverd` uses no GPU or CPU. Input wakes the screen with the
visuals still running under the login box.

The plugin checks your `[idle]` config once at startup and notifies if the lock behavior is
disabled, if screen-off would fire before the lock, if screen-off has no `locked_timeout`, or
if the screen-off's effective locked timeout (`locked_timeout`, or `timeout` when
`locked_timeout` is 0) is not after the lock timeout, since the visuals would never be seen.

### Bar widget & Control Center tile

Two optional clickable entries sit on top of the service. Both show the same state: the
current item, and the renderer's health.

| | Left click | Right click | Shows |
|---|---|---|---|
| Bar widget (`:widget`) | Show the preview | Next item | A sparkles glyph; tooltip `Screensaver — <kind>: <name>` (with ` ♥` appended for a favorite), or `Screensaver — starting…` before the first item. If the renderer is missing, crash-looping or failed, the glyph turns the theme's error color and the tooltip says why. Middle click keeps Noctalia's default (widget settings). |
| Control Center tile (`:toggle`) | Toggle the preview | Next item | "Screensaver", lit while the preview is showing. On a renderer problem the label reads `Screensaver: <problem>`. |

"Next item" (right click) only has something to skip while the renderer is drawing: with
nothing connected it takes effect at the next lock or preview.

Add the bar widget in `~/.config/noctalia/config.toml` (or pick "Screensaver" in the bar's
Add-widget picker):

```toml
[bar.default]
end = [ "screensaver", "clock" ]   # wherever you want it

[widget.screensaver]
type = "gammons/screensaver:widget"
```

Add the tile from Settings → Control Center → Shortcuts, or in the config:

```toml
[[control_center.shortcuts]]
type = "gammons/screensaver:toggle"
```

The Home tab shows at most 6 shortcuts, and declaring any `[[control_center.shortcuts]]`
replaces the default set (`wifi`, `bluetooth`, `caffeine`, `nightlight`, `notification`,
`power_profile`), so list the ones you want to keep and drop one to make room.

The preview overlay covers the Control Center, so once it is showing, close it with Esc
(the tile's click only toggles it on). To favorite or hide items, see
[audition keys](#audition-keys).

### Favorites, hidden items and audition mode

The preview doubles as an audition mode: watch the visuals, keep the ones you like and get rid
of the ones you don't. Nothing here appears on the lock screen, which takes no input from the
plugin.

#### Audition keys

Open the preview (bar button, Control Center tile, or
`noctalia msg plugin gammons/screensaver:daemon all preview show`). A small heads-up
display at the bottom left shows the current item's name, kind and a ♥ when it is a favorite.
Noctalia only delivers keys to the visuals after a click, so **click the visuals once**; until
then the display says "Click to use keys". After that:

| Key | Action |
|---|---|
| `F` | Toggle favorite |
| `X` | Hide the item; the next one starts |
| `←` | Previous item |
| `→` | Next item |
| `Esc` | Close the preview |

Clicks never close the preview, so clicking again is harmless. Esc (or `preview hide`) is the
way out. A held key repeats at most about three times a second. The display shows a short
confirmation ("Favorited", "Hidden", …) and fades after 3 s without keys; any key brings it
back. Each time the preview opens it needs a new click.

#### Play setting

The `play` setting ([Settings](#settings)) is `all` or `favorites` ("Favorites only"). It
applies to the lock screen and the preview alike:

- **All:** everything the `mode` allows, except hidden items.
- **Favorites only:** only favorites (that are not hidden). If none of your favorites can
  play (you have none, or the files are gone), everything that is not hidden plays instead and
  you get one notification, "No favorites yet — playing everything".

Hidden items never play in either mode. Changing `play` restarts the renderer; favoriting,
hiding and `unhide-all` take effect immediately. If you hide everything, nothing is playable:
the visuals are black, the bar widget and tile show the error state, and you get an error
notification (once per such period; it ends when an item plays again, for example after
`unhide-all`).

#### New item on every lock and preview

Every new lock, and every preview open, starts on a new item instead of resuming the old one
(a lock or preview counts as new when the first frame request comes at least 10 seconds after
the previous one). Within a session items still rotate every `preset_duration` seconds.

#### Undoing hide

There is no browsing UI. Run

```sh
noctalia msg plugin gammons/screensaver:daemon all unhide-all
```

to make every hidden item playable again, or remove single entries from the `hidden` list in
[`library.json`](#libraryjson) and reload the plugin afterwards. Favorites are toggled: press
`F` on a favorite to remove it.

#### library.json

Favorites and hidden items live in
`~/.local/state/noctalia/plugins/data/gammons/screensaver/library.json`, so they
survive restarts, reinstalls and plugin updates. The plugin writes it (atomically) and
`noctalia-saverd` only reads it:

```json
{
  "version": 1,
  "favorites": ["milkdrop:Fractal/foo.milk", "shader:bundled/aurora.glsl"],
  "hidden": ["shader:bundled/plasma.glsl"]
}
```

Item keys are paths relative to the folder that was scanned, so they survive restarts and
updates:

| Item | Key |
|---|---|
| MilkDrop preset | `milkdrop:<path relative to preset_dir>`, `/` separators |
| Bundled shader | `shader:bundled/<file name>` |
| Shader from `shader_dir` | `shader:user/<path relative to shader_dir>` |

The renderer prints the current key as an `itemkey` status line and in the second line of the
`current` file, which is the easiest way to copy one. Keys for files that no longer exist stay
in the file but are ignored. An item in both lists counts as hidden. Moving or renaming the
`preset_dir` folder itself keeps the keys as long as the layout below it is unchanged; moving
or renaming a preset file, or a subfolder inside `preset_dir`, changes its key, so its
favorite or hidden mark no longer applies. The same goes for `shader_dir`.

You can edit the file by hand. It is invalid if it is not a JSON object, if `version` is not
1, or if `favorites` or `hidden` is present but not an array of strings; a missing list counts
as empty, and extra fields are ignored (and dropped the next time the plugin saves). An
invalid file is ignored (nothing is favorited or hidden), you get a notification, and the next
change you make in the plugin first renames the bad file to `library.json.bad-<time>`, so you
can recover your edits. The plugin reads the file only when it starts, and its next save
overwrites hand edits made in between, so after editing reload the plugin
(`noctalia msg plugins disable gammons/screensaver`, then `enable`).

The bar widget's tooltip ends with ♥ when the current item is a favorite.

### Writing shaders

Drop `.glsl` files into a folder and set it as `shader_dir` (searched recursively). The item
name is the file name without extension. A shader is a Shadertoy-style fragment shader that
defines:

```glsl
void mainImage(out vec4 fragColor, in vec2 fragCoord)
```

`noctalia-saverd` prepends `#version 330 core` and the declarations below, so do not declare
them yourself, and appends a `main()` that calls `mainImage` with `gl_FragCoord.xy` and
forces alpha to 1.0:

```glsl
uniform float iTime;          // seconds since the shader was loaded
uniform vec3  iResolution;    // render size in pixels (z = 1.0)
uniform int   iFrame;         // frame counter
uniform vec4  uAudio;         // x = bass, y = mid, z = treble, w = overall level
uniform vec3  uPalette[4];    // 0..1 RGB: primary, secondary, tertiary, surface
```

Notes:

- `uPalette` is the Noctalia theme (roles `primary`, `secondary`, `tertiary`, `surface`);
  with `use_theme_colors = false` it is a fixed default palette.
- With `audio = synthetic` or `off`, or when the system is silent, `uAudio` carries the
  synthetic signal or zeros: the shader must look good without audio.
- The renderer caps final brightness (`max_brightness`), but keep large areas dark anyway
  on OLED panels.
- Only use code you wrote or that is MIT/CC0. Shaders that fail to compile are skipped and
  logged as `warn item-failed`.
- Start from one of the bundled shaders in `saverd/shaders/` (each has a license header).

Preview a shader quickly with `preview show` and `next`, or render frames to disk:

```sh
noctalia-saverd --only my.glsl --size 1280x720 --dump-frames 30 --out /tmp/frames
```

Items played with `--only` bypass favorites and hidden items.

## Settings

Open them with `noctalia msg settings-open-plugin gammons/screensaver`. Changing a setting
(or the theme colors) restarts the renderer.

| Setting | Type | Default | Description |
| --- | --- | --- | --- |
| `mode` | `select` | `mixed` | `milkdrop`, `shaders` or `mixed` (rotate both; shaders about a third of the time). |
| `play` | `select` | `all` | `all`, or `favorites` to rotate only the items you marked (see [Favorites](#favorites-hidden-items-and-audition-mode)). Hidden items never play. |
| `preset_dir` | `folder` | `~/.local/share/noctalia-screensaver/presets` | Folder searched recursively for `.milk` presets. |
| `shader_dir` | `folder` | empty | Extra folder of `.glsl` shaders, added to the bundled ones. |
| `preset_duration` | `int` | `60` | Seconds per item, 10–3600. |
| `shuffle` | `bool` | `true` | Random order (each item once per round) or alphabetical. |
| `render_resolution` | `select` | `1920x1080` | `1280x720`, `1920x1080` or `2560x1440`, scaled to the screen with `cover` fit. |
| `max_fps` | `int` | `60` | Frame-rate cap, 15–240. |
| `max_brightness` | `double` | `0.8` | Brightness cap, 0.2–1.0 (OLED-friendly). |
| `audio` | `select` | `system` | `system` (real audio, synthetic when silent for 2 s or more), `synthetic`, or `off`. |
| `use_theme_colors` | `bool` | `true` | Pass the Noctalia palette to shaders. |
| `saverd_path` | `file` | `noctalia-saverd` | Renderer command or path (advanced). It must keep the binary name `noctalia-saverd`. |

Canvas desktop widget settings (set per widget, see [Lock screen setup](#lock-screen-setup)):

| Setting | Type | Default | Description |
| --- | --- | --- | --- |
| `width` | `int` | `3840` | Output logical width in pixels, 320–16384. |
| `height` | `int` | `2160` | Output logical height in pixels, 240–16384. |

Pixel frames are limited by Noctalia to 4096 px per side and 4,194,304 pixels in total,
so native 4K cannot be streamed; that is why the render size tops out at 2560×1440.

## IPC

All commands go through the service entry:

```sh
noctalia msg plugin gammons/screensaver:daemon all <event>
```

| Event | Effect |
| --- | --- |
| `preview show` | Full-screen preview overlay on the focused output (audition visuals without locking). |
| `preview hide` | Hide the preview (Esc also closes it; clicks do not). |
| `next` | Skip to the next preset or shader (takes effect at the next lock or preview when nothing is connected). |
| `prev` | Go back to the previously shown item (the last 20 are remembered; entries that are no longer in the pool, such as hidden items, or non-favorites with `play = favorites`, are skipped; does nothing at the start of the history). |
| `favorite` | Toggle the current item as a favorite. |
| `hide` | Hide the current item: it never plays again and the next one starts. |
| `unhide-all` | Make every hidden item playable again. |
| `info` | Notify with the current item's name (also written to `<plugin data dir>/current`). |

The plugin data dir is `~/.local/state/noctalia/plugins/data/gammons/screensaver`.
`<plugin data dir>/current` holds two lines: the item's name and its library key.

Example bindings for sway:

```
bindsym $mod+Shift+s exec noctalia msg plugin gammons/screensaver:daemon all preview show
bindsym $mod+Shift+n exec noctalia msg plugin gammons/screensaver:daemon all next
bindsym $mod+Shift+f exec noctalia msg plugin gammons/screensaver:daemon all favorite
bindsym $mod+Shift+x exec noctalia msg plugin gammons/screensaver:daemon all hide
```

`favorite`, `hide` and `prev` act on the item that is currently showing, so they are most
useful while the preview is open or a lock is active. With nothing connected, the saved lists
still change and apply the next time something plays.

## Notes

### How it works

Noctalia's idle logic locks the session. The lock screen instantiates a
canvas widget from this plugin, which connects to the Unix socket of `noctalia-saverd`, a
small renderer that the plugin's service supervises. The renderer produces a frame only
when Noctalia asks for one. When the screen turns off Noctalia stops requesting frames, so
the renderer goes idle. When you unlock, the widget disappears, the connection closes and
the renderer idles again. If the renderer is missing or crashes, you get the plain lock
screen.

The renderer never captures the screen. PipeWire capture (system audio) runs only while a
client is connected and still requesting frames: it stops about 2 seconds after the last
request (for example while the screen is off) and restarts with the next one.

### Network, files and processes

- **Network:** none. The plugin makes no network calls. (Building the renderer and
  `scripts/fetch-presets.sh` use the network, but they are run by you, not by the plugin.)
- **Processes spawned:** `noctalia-saverd`, the one long-running child, launched through
  `noctalia.runStream` as `/bin/sh -c 'exec noctalia-saverd …'` with shell-quoted arguments
  built from your settings, and restarted with backoff if it dies. The command is the
  `saverd_path` setting (default `noctalia-saverd`), so whatever you put there is what runs.
  Signals go through `pkill -USR1`, `-USR2` or `-HUP`, matched on `noctalia-saverd` plus that
  renderer's own socket path, to skip items or reload the library. Nothing else is executed.
- **Processes inspected:** every 2 seconds the service calls `noctalia.processMatches` to
  check that the renderer is still running (it looks for a command line containing
  `noctalia-saverd` and the socket path), and once at start-up to detect a leftover instance.
  It calls `noctalia.commandExists` to find the renderer binary (`saverd_path`, then
  `~/.local/bin/noctalia-saverd`). Both are read-only.
- **Files written by the plugin**, all in the plugin data dir
  (`~/.local/state/noctalia/plugins/data/gammons/screensaver`): `library.json` (favorites and
  hidden items, written atomically through the transient `library.json.tmp`; an invalid file is
  first kept as `library.json.bad-<time>`) and the one-time migration copy described below
  (also through `library.json.tmp`).
- **Files written by the renderer** in the same directory: `saver.sock` and `saver.sock.lock`
  (the stream socket and its lock) and `current` (the current item's name and key, updated
  atomically through the transient `current.tmp`). It reads
  your `.milk` presets and `.glsl` shaders, the bundled shaders in
  `~/.local/share/noctalia-saverd/shaders`, and `library.json`.
- **Privacy:** audio is captured through PipeWire only while a client is connected and still
  requesting frames; it stops about 2 seconds after the last request. The renderer never
  captures the screen.

### Migrating from gammons/noctalia-screensaver

Before 0.4.0 this plugin had the id `gammons/noctalia-screensaver`. On start, if there is no
`library.json` in the new data dir and the old plugin's
`~/.local/state/noctalia/plugins/data/gammons/noctalia-screensaver/library.json` exists, the
service copies it over and logs `migrated library.json from gammons/noctalia-screensaver`. The
old file is never deleted. Your favorites and hidden items come along, but **plugin settings
are not migrated**: set them again under Settings → Plugins (the new id starts from the
defaults). Update the ids in your widget configs
(`gammons/noctalia-screensaver:canvas` becomes `gammons/screensaver:canvas`, and so on) and
disable the old plugin: `noctalia msg plugins disable gammons/noctalia-screensaver`.

### Troubleshooting

Logs: the plugin relays the renderer's `warn` and `fatal` status lines, `ready`, and any
output it cannot parse to the Noctalia log. Per-item `item` and `itemkey` status lines (the
current preset or shader and its library key) are not logged. If Noctalia runs as a systemd
user service, use `journalctl --user -u noctalia -f`; otherwise look wherever your session
starts Noctalia logs to. Lines start with `saverd:`. Some warnings also raise a notification, as noted below.

| Status | Meaning and fix |
|---|---|
| `warn no-presets` | No `.milk` files in `preset_dir`. Run `scripts/fetch-presets.sh` or fix the setting. Shaders play meanwhile. Notifies once. |
| `warn no-projectm` | Built without libprojectM, or projectM failed to initialise. Install libprojectm 4 and rebuild with `scripts/install.sh`. Notifies once. |
| `warn pipewire-unavailable` | Cannot open the audio monitor stream. The synthetic signal is used. Check that PipeWire is running. Notifies once. |
| `warn item-failed <name>` | A preset or shader failed to load or compile and was skipped for this run. Log only. |
| `warn item-failed all` | Every preset and shader failed, so the screen is black. The bar widget and tile show the error state ("no playable presets or shaders") and you get an error notification; the renderer keeps running. Likely causes: the binary was built with a different install prefix so the bundled shaders are not found (rebuild with `scripts/install.sh`), or `mode = milkdrop` with an empty `preset_dir` and no `shader_dir` shaders, or every item is hidden (run `unhide-all`; the error state clears as soon as an item plays, and a later empty period is reported again). Fix it, then restart the renderer (`pkill noctalia-saverd`) if it does not recover by itself. |
| `warn no-favorites` | `play = favorites`, but none of your favorites can play. Everything that is not hidden plays instead. Favorite something with `F` in the preview, or set `play` back to `all`. Notifies once. |
| `warn library-invalid <detail>` | `library.json` could not be read or has the wrong shape (see [library.json](#libraryjson)), so nothing is favorited or hidden. Log only; the plugin's own check notifies. Fix the file or delete it. |
| `itemkey <key>` | Not a problem: printed after every `item` line with the item's library key. Copy it into `library.json`. Not logged by the plugin. |
| `fatal gpu` | EGL/OpenGL initialisation failed. The service does not retry. Check Mesa and your render node permissions; see the env hooks below. |
| `fatal socket` | The socket in the plugin data dir could not be created or locked. Like `fatal args` and `fatal gpu`, the service stops retrying until the plugin is reloaded. |
| `fatal args` | The renderer rejected a setting (out of range value). Fix it in the plugin settings; the service does not retry until the plugin reloads, which changing a setting does. |
| exit code 4 | Another `noctalia-saverd` already owns the socket. The service waits for the old one to go away; if it persists, `pkill noctalia-saverd`. |

Other problems:

- **Nothing on the lock screen:** check that the widget is in `widget_order` of
  `~/.local/state/noctalia/settings.toml` and that `enabled = true` there (see
  [Lock screen setup](#lock-screen-setup)). Check that the plugin is enabled:
  `noctalia msg plugins list`. Try `preview show` first; if that works, the problem is the
  widget configuration, not the renderer.
- **Border around the visuals:** the three `background*` lines are missing.
- **Visuals cover only part of the screen:** `box_width`/`box_height` and the canvas
  `width`/`height` do not match the output's logical size.
- **F, X and the arrow keys do nothing in the preview:** click the visuals once first (the
  display says "Click to use keys" until you do). The click only focuses; it never closes the
  preview. Esc closes it.
- **Everything is black after hiding items:** you hid all of them. Run `unhide-all`.
- **Repeated crashes:** after 5 crashes within 2 minutes the service stops and notifies.
  Read the log, then reload the plugin.
- **Binary not found:** the notification says so; install it or set `saverd_path`. The bar
  widget turns red with the same message. After installing it, reload the plugin
  (`noctalia msg plugins disable gammons/screensaver`, then `enable`).

Debug environment variables for `noctalia-saverd` (not needed normally):
`SAVERD_FORCE_GBM=1` skips the surfaceless EGL platform and uses GBM, `SAVERD_NO_PBUFFER=1`
makes the GL context surfaceless instead of current on a pbuffer. Set them in the
environment Noctalia is started from.

If you run `noctalia-saverd` by hand, it reacts to signals: `SIGUSR1` skips to the next item,
`SIGUSR2` goes back to the previous one, and `SIGHUP` re-reads the library given with
`--library <path>` (`--play all|favorites` picks the rotation). The plugin sends these itself.

### License

MIT, see `LICENSE`. The bundled shaders in `saverd/shaders/` are original work, also MIT
(each file carries an `SPDX-License-Identifier` header). MilkDrop presets you download have
their own authors and licenses; none are bundled.
