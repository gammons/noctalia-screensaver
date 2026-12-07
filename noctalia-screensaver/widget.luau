--!nonstrict
-- Bar widget: a glyph that previews the screensaver (left click) or skips to the
-- next item (right click). Everything it shows comes from the service's state.

local config = require("./lib/config.luau")

local GLYPH = "sparkles"

local item = noctalia.state.get("saver.item")
local health = noctalia.state.get("saver.health")
local detail = noctalia.state.get("saver.healthDetail") or ""

local function render()
  barWidget.setGlyph(GLYPH)
  barWidget.setText("")
  if config.isProblem(health) then
    barWidget.setGlyphColor("error")
    barWidget.setTooltip(noctalia.tr("widget.tooltip_problem", { detail = detail }))
    return
  end
  barWidget.setGlyphColor("on_surface")
  if type(item) == "table" and type(item.name) == "string" and item.name ~= "" then
    local tooltip = noctalia.tr("widget.tooltip_item", { kind = item.kind, name = item.name })
    if item.favorite then
      tooltip = tooltip .. " ♥"
    end
    barWidget.setTooltip(tooltip)
  else
    barWidget.setTooltip(noctalia.tr("widget.tooltip_starting"))
  end
end

noctalia.state.watch("saver.item", function(value)
  item = value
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
  config.sendCommand("preview-show")
end

function onRightClick()
  config.sendCommand("next")
end
