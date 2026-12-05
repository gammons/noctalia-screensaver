# Spike: pixelStream on the Noctalia lock screen

Date: 2026-12-06 · Noctalia 5.6.0 · SwayFX 0.6.1 · DP-2 3840×2160 @ 120 Hz, scale 1
Setup: throwaway Python companion streaming a 1920×1080 gradient; minimal plugin
`gammons/noctalia-screensaver` with one `[[desktop_widget]] canvas` rendering
`ui.pixelStream({ width = 3840, height = 2160, fit = "cover" })`.

**Verdict: Approach 1 works. Proceed with the plan as written.**

## Answers

1. **Plugin desktop widget usable in `[lockscreen_widgets]`?** Yes. On lock the
   widget instantiates (script loads at lock time) and connects to the socket
   immediately.
2. **Sizing.** `box_width = 3840.0`, `box_height = 2160.0`, `cx = 1920.0`,
   `cy = 1080.0` with `pixelStream` `width = 3840, height = 2160, fit = "cover"`
   gave exact full-screen coverage. The `desktopWidget` table only has
   `render, setWantsSecondTicks, setVisible, setNeedsFrameTick` — **no
   host-provided size**, so the canvas needs `width`/`height` widget-entry
   settings (default 3840/2160), as Task 9 assumes.
3. **Login box above the widget and usable?** Yes (human confirmed; unlock
   worked). The widget was listed first in `widget_order`, before the login boxes.
4. **FPS / quality.** Steady ~120 fps (display refresh) at 1920×1080 upscaled to
   4K while locked, even from a Python companion. Human: "worked perfectly".
5. **REQUESTs pause with the screen off?** Yes. With the session locked and
   `noctalia msg dpms-off`, the connection stays open but REQUESTs drop to 0 fps;
   they resume at 120 fps on `dpms-on`. Unlock closes the connection.
6. **Host-provided box size?** None (see 2).

## Other findings (feed into README / Task 9–10)

- **Plugin data dir:** `~/.local/state/noctalia/plugins/data/gammons/noctalia-screensaver`.
- **`widget_order` is authoritative.** The GUI state file
  `~/.local/state/noctalia/settings.toml` holds `[lockscreen_widgets] widget_order`
  and `enabled`, and it overrides `~/.config/noctalia/*.toml`. A widget defined
  only in a config file does not appear unless its id is in `widget_order`, and
  `enabled = false` in `settings.toml` beats `enabled = true` in config. The
  README must tell users to either add the widget via the lock screen widget
  editor (`noctalia msg lockscreen-widgets-edit`) or edit `widget_order` /
  `enabled` in `settings.toml`, and to put the canvas **first** so it is drawn
  beneath the login box.
- Noctalia writes the instantiated widget back into `settings.toml` with
  `placement_width` / `placement_height` fields.
- On unlock Noctalia closes the socket mid-stream; a companion that writes to
  it gets `EPIPE`. saverd must use `MSG_NOSIGNAL` and drop the client (already
  required by the plan).
