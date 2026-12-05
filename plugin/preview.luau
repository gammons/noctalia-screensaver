--!nonstrict
-- Full-screen preview overlay, shown by the service. Any click, key or text input
-- dismisses it.

local config = require("./lib/config.luau")

-- Dismissal stays local so a missing service can never leave the overlay stuck;
-- the state key tells the service and the tile the preview is gone.
local function hide()
  noctalia.state.set("saver.preview", false)
  noctalia.layer.hide("preview")
end

local width, height = 3840, 2160
local name = layer.outputName()
for _, output in ipairs(noctalia.outputs()) do
  if output.name == name then
    width, height = output.width, output.height
    break
  end
end

layer.render(ui.column({ fill = "#000000", flexGrow = 1, onClick = hide }, {
  ui.pixelStream({
    key = "saver",
    path = config.socketPath(),
    width = width,
    height = height,
    fit = "cover",
    onPointerDown = hide,
    onKeyEvent = hide,
    onTextInput = hide,
  }),
}))
