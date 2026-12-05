--!nonstrict
-- Control Center tile: lit while the preview is showing. Click toggles the preview,
-- right click skips to the next item. A renderer problem shows in the label.

local config = require("./lib/config.luau")

local GLYPH = "sparkles"

local active = noctalia.state.get("saver.preview") == true
local health = noctalia.state.get("saver.health")
local detail = noctalia.state.get("saver.healthDetail") or ""

local function render()
  if config.isProblem(health) then
    shortcut.setLabel(noctalia.tr("shortcut.label_problem", { detail = detail }))
  else
    shortcut.setLabel(noctalia.tr("shortcut.label"))
  end
  shortcut.setIcon(GLYPH)
  shortcut.setActive(active)
  shortcut.setEnabled(true)
end

noctalia.state.watch("saver.preview", function(value)
  active = value == true
  render()
end)

noctalia.state.watch("saver.health", function(value)
  health = value
  render()
end)

noctalia.state.watch("saver.healthDetail", function(value)
  detail = value or ""
  render()
end)

render()

function onClick()
  config.sendCommand("preview-toggle")
end

function onRightClick()
  config.sendCommand("next")
end
