# Spike: key input in the preview overlay

Date: 2026-12-06 · Noctalia 5.6.0 · SwayFX 0.6.1
Setup: the existing `[[layer]] preview` (overlay, `keyboard = "exclusive"`) with the
`ui.pixelStream`'s dismiss handlers replaced by logging `onPointerDown`, `onKeyEvent`,
`onTextInput`. Two runs with the human pressing keys.

**Verdict: option (a) works — keep the preview layer; one click focuses it. No panel needed.**

## Findings

1. **No key reached the stream before the first click** in either run. This matches
   the docs: declaring `onKeyEvent`/`onTextInput` makes the control focusable by clicking.
2. **After one click** (`onPointerDown` fires on that click too):
   - Arrows and Escape arrive via `onKeyEvent(chord, pressed)` with chords
     `"Right"`, `"Left"`, `"Escape"`; `pressed` is the string-ish boolean `"true"`
     on press, `"false"` on release (observed `pressed=true` / `pressed=false`).
     Act on press only.
   - Letters arrive via `onTextInput(text)` as the typed character (`"f"`, `"j"`);
     they do not arrive as `onKeyEvent` chords. Uppercase arrives as `"F"` with Shift.
3. Later clicks keep focus and fire `onPointerDown` again.

## Consequences for Task 5

- Keep the `[[layer]] preview`. The first click focuses (it must NOT close).
- Close with Escape only (and the existing IPC `preview hide`); clicks never close.
- Before the first click the HUD shows "Click to use keys"; after it, the normal hint line.
- Map `onTextInput`: `f`/`F` → favorite, `x`/`X` → hide. Map `onKeyEvent` on press:
  `Right` → next, `Left` → previous, `Escape` → close. Compare `pressed` with
  `pressed == true or pressed == "true"` to be robust.
