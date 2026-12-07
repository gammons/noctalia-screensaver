--!nonstrict
-- The favorites/hidden library: <pluginDataDir>/library.json. Only the plugin
-- writes it (atomically); noctalia-saverd only reads it.

local M = {}

local VERSION = 1

function M.path()
  return noctalia.pluginDataDir() .. "/library.json"
end

local OLD_ID_DIR = "gammons/noctalia-screensaver"
local NEW_ID_DIR = "gammons/screensaver"

-- The plugin used to be gammons/noctalia-screensaver. Copy its library.json into
-- the new data dir once; the old file is left in place. Returns a log line when
-- something was copied, or nil, and an error string when the copy failed.
function M.migrate()
  local dir = noctalia.pluginDataDir()
  if dir == nil or string.sub(dir, -#NEW_ID_DIR) ~= NEW_ID_DIR then
    return nil
  end
  local newPath = dir .. "/library.json"
  if noctalia.fileExists(newPath) then
    return nil
  end
  local oldPath = string.sub(dir, 1, #dir - #NEW_ID_DIR) .. OLD_ID_DIR .. "/library.json"
  if not noctalia.fileExists(oldPath) then
    return nil
  end
  local raw, readErr = noctalia.readFile(oldPath)
  if raw == nil then
    return nil, "cannot read " .. oldPath .. ": " .. tostring(readErr)
  end
  local tmp = newPath .. ".tmp"
  local ok, writeErr = noctalia.writeFile(tmp, raw)
  if not ok then
    noctalia.removeFile(tmp)
    return nil, "cannot write " .. tmp .. ": " .. tostring(writeErr)
  end
  local renamed, renameErr = noctalia.renameFile(tmp, newPath)
  if not renamed then
    noctalia.removeFile(tmp)
    return nil, "cannot rename " .. tmp .. ": " .. tostring(renameErr)
  end
  return "migrated library.json from " .. OLD_ID_DIR
end

local function setOf(list)
  if list == nil then
    return {}
  end
  if type(list) ~= "table" then
    return nil
  end
  local set = {}
  local count = 0
  for k, v in pairs(list) do
    if type(k) ~= "number" or type(v) ~= "string" then
      return nil
    end
    set[v] = true
    count += 1
  end
  if count ~= #list then
    return nil
  end
  return set
end

local function sorted(set)
  local list = {}
  for key in pairs(set) do
    table.insert(list, key)
  end
  table.sort(list)
  return list
end

-- A missing file is an empty library. An unreadable or malformed one is also
-- empty, but flagged corrupt so the next save keeps a copy of it.
function M.load()
  local lib = { favorites = {}, hidden = {}, corrupt = false }
  local path = M.path()
  if not noctalia.fileExists(path) then
    return lib
  end
  local raw, readErr = noctalia.readFile(path)
  if raw == nil then
    lib.corrupt = true
    return lib, "cannot read library.json: " .. tostring(readErr)
  end
  local data, decodeErr = noctalia.json.decode(raw)
  if type(data) ~= "table" then
    lib.corrupt = true
    return lib, "library.json is not a JSON object: " .. tostring(decodeErr)
  end
  if data.version ~= VERSION then
    lib.corrupt = true
    return lib, "library.json: version must be " .. tostring(VERSION)
  end
  local favorites = setOf(data.favorites)
  local hidden = setOf(data.hidden)
  if favorites == nil or hidden == nil then
    lib.corrupt = true
    return lib, "library.json: favorites and hidden must be lists of strings"
  end
  lib.favorites = favorites
  lib.hidden = hidden
  return lib
end

-- json.encode writes an empty table as {}, which saverd rejects as a list, so
-- the lists are assembled here and only the strings go through the encoder.
local function encodeList(set)
  local items = {}
  for _, key in ipairs(sorted(set)) do
    local encoded, err = noctalia.json.encode(key)
    if encoded == nil then
      return nil, err
    end
    table.insert(items, "    " .. encoded)
  end
  if #items == 0 then
    return "[]"
  end
  return "[\n" .. table.concat(items, ",\n") .. "\n  ]"
end

local function encode(lib)
  local favorites, favErr = encodeList(lib.favorites)
  local hidden, hidErr = encodeList(lib.hidden)
  if favorites == nil or hidden == nil then
    return nil, tostring(favErr or hidErr)
  end
  return '{\n  "version": ' .. tostring(VERSION) .. ',\n  "favorites": ' .. favorites .. ',\n  "hidden": ' .. hidden .. "\n}\n"
end

function M.save(lib)
  local path = M.path()
  local text, encodeErr = encode(lib)
  if text == nil then
    return false, "encode failed: " .. tostring(encodeErr)
  end
  local tmp = path .. ".tmp"
  local ok, err = noctalia.writeFile(tmp, text)
  if not ok then
    return false, "write failed: " .. tostring(err)
  end
  if lib.corrupt and noctalia.fileExists(path) then
    local bad = path .. ".bad-" .. tostring(os.time())
    local moved, moveErr = noctalia.renameFile(path, bad)
    if not moved then
      noctalia.removeFile(tmp)
      return false, "could not keep a copy of the invalid library: " .. tostring(moveErr)
    end
  end
  lib.corrupt = false
  local renamed, renameErr = noctalia.renameFile(tmp, path)
  if not renamed then
    noctalia.removeFile(tmp)
    return false, "rename failed: " .. tostring(renameErr)
  end
  return true
end

function M.isFavorite(lib, key)
  return lib.favorites[key] == true
end

function M.toggleFavorite(lib, key)
  if lib.favorites[key] then
    lib.favorites[key] = nil
    return false
  end
  lib.favorites[key] = true
  return true
end

function M.hide(lib, key)
  lib.hidden[key] = true
end

function M.unhideAll(lib)
  lib.hidden = {}
end

function M.counts(lib)
  local favorites, hidden = 0, 0
  for _ in pairs(lib.favorites) do
    favorites += 1
  end
  for _ in pairs(lib.hidden) do
    hidden += 1
  end
  return favorites, hidden
end

return M
