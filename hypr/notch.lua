-- Omarchy Notch — Hyprland plugin loader (ABI-safe, zero-deadlock).
-- Installed to ~/.config/hypr/notch.lua and loaded via require("hypr.notch").

local home = os.getenv("HOME") or ""
local data_home = os.getenv("XDG_DATA_HOME")
if not data_home or data_home == "" then
  data_home = home .. "/.local/share"
end

local share_dir = data_home .. "/omarchy-notch"
local so_path = share_dir .. "/omarchy-notch-hypr.so"
local abi_file = share_dir .. "/abi.txt"
local version_header = "/usr/include/hyprland/src/version.h"

local function read_file(path)
  local f = io.open(path, "r")
  if not f then
    return nil
  end
  local content = f:read("*a")
  f:close()
  return content
end

local function file_exists(path)
  local f = io.open(path, "r")
  if not f then
    return false
  end
  f:close()
  return true
end

local function trim(s)
  return (s or ""):gsub("^%s+", ""):gsub("%s+$", "")
end

local function strip_patch(ver)
  if not ver then
    return nil
  end
  return ver:match("^(%d+%.%d+)") or ver
end

local function current_abi_from_headers()
  local content = read_file(version_header)
  if not content then
    return nil
  end

  local commit = content:match('#define%s+GIT_COMMIT_HASH%s+"([^"]+)"')
  if not commit then
    return nil
  end

  local aq = strip_patch(content:match('#define%s+AQUAMARINE_VERSION%s+"([^"]+)"'))
  local hu = strip_patch(content:match('#define%s+HYPRUTILS_VERSION%s+"([^"]+)"'))
  local hg = strip_patch(content:match('#define%s+HYPRGRAPHICS_VERSION%s+"([^"]+)"'))
  local hc = strip_patch(content:match('#define%s+HYPRCURSOR_VERSION%s+"([^"]+)"'))
  local hlg = strip_patch(content:match('#define%s+HYPRLANG_VERSION%s+"([^"]+)"'))

  if aq and hu and hg and hc and hlg then
    return string.format("%s_aq_%s_hu_%s_hg_%s_hc_%s_hlg_%s", commit, aq, hu, hg, hc, hlg)
  end
  return commit
end

if not file_exists(so_path) then
  return
end

local built_abi = trim(read_file(abi_file))
local expected_abi = current_abi_from_headers()

if expected_abi and built_abi ~= "" and built_abi ~= expected_abi then
  -- Hyprland upgraded since omarchy-notch-hypr.so was compiled.
  -- Skip loading the stale binary to avoid error banners and self-heal asynchronously.
  if hl and hl.exec_once then
    hl.exec_once("omarchy-notch rebuild >/dev/null 2>&1")
  end
  return
end

if hl and hl.plugin and hl.plugin.load then
  hl.plugin.load(so_path)
end
