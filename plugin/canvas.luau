--!nonstrict
-- Lock screen canvas: shows saverd's frames. Place it first in [lockscreen_widgets]
-- so the login box is drawn above it.

local config = require("./lib/config.luau")

local width = noctalia.getConfig("width") or 3840
local height = noctalia.getConfig("height") or 2160

desktopWidget.render(ui.pixelStream({
  key = "saver",
  path = config.socketPath(),
  width = width,
  height = height,
  fit = "cover",
}))
