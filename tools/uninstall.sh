#!/usr/bin/env bash
set -euo pipefail

BIN_DIR="${XDG_BIN_HOME:-$HOME/.local/bin}"
SHARE_DIR="${OMARCHY_NOTCH_SHARE_DIR:-${XDG_DATA_HOME:-$HOME/.local/share}/omarchy-notch}"
STATE_DIR="${OMARCHY_NOTCH_STATE_DIR:-${XDG_STATE_HOME:-$HOME/.local/state}/omarchy-notch}"
HYPR_DIR="${OMARCHY_NOTCH_HYPR_DIR:-${XDG_CONFIG_HOME:-$HOME/.config}/hypr}"
PLUGIN_DIR="${OMARCHY_NOTCH_PLUGIN_DIR:-${XDG_CONFIG_HOME:-$HOME/.config}/omarchy/plugins/ironsidexxvi.notch}"
SO_PATH="${SHARE_DIR}/omarchy-notch-hypr.so"

# 1. Restore full panel mode and unload Hyprland plugin if running
if command -v hyprctl >/dev/null 2>&1 && hyprctl version -j >/dev/null 2>&1; then
  if hyprctl plugin list 2>/dev/null | grep -q 'Plugin omarchy-notch'; then
    hyprctl notch show >/dev/null 2>&1 || true
    hyprctl plugin unload "${SO_PATH}" >/dev/null 2>&1 || true
    echo "[omarchy-notch] Restored full mode and unloaded Hyprland plugin"
  fi
fi

# 2. Disable shell plugin
if command -v omarchy >/dev/null 2>&1; then
  omarchy plugin disable ironsidexxvi.notch >/dev/null 2>&1 || true
fi

# 3. Remove Hyprland loader, hyprland.lua require line, and optional keybinding
HYPRLAND_LUA="${HYPR_DIR}/hyprland.lua"
if [[ -f "${HYPRLAND_LUA}" ]] && grep -q 'require("hypr\.notch")' "${HYPRLAND_LUA}"; then
  cp "${HYPRLAND_LUA}" "${HYPRLAND_LUA}.bak.$(date +%s)"
  grep -v -E '^(require\("hypr\.notch"\)|-- Omarchy Notch: Apple Silicon hardware notch-free display mode)$' "${HYPRLAND_LUA}" > "${HYPRLAND_LUA}.tmp"
  mv -f "${HYPRLAND_LUA}.tmp" "${HYPRLAND_LUA}"
  echo "[omarchy-notch] Removed require(\"hypr.notch\") from ${HYPRLAND_LUA}"
fi
rm -f "${HYPR_DIR}/notch.lua"

BINDINGS_LUA="${HYPR_DIR}/bindings.lua"
if [[ -f "${BINDINGS_LUA}" ]] && grep -q 'omarchy-notch toggle' "${BINDINGS_LUA}"; then
  cp "${BINDINGS_LUA}" "${BINDINGS_LUA}.bak.$(date +%s)"
  grep -v -E '^(-- Display Notch toggle \(fullscreen only\)|o\.bind\("SUPER \+ ALT \+ N", "Toggle display notch", "omarchy-notch toggle"\))$' "${BINDINGS_LUA}" > "${BINDINGS_LUA}.tmp"
  mv -f "${BINDINGS_LUA}.tmp" "${BINDINGS_LUA}"
  echo "[omarchy-notch] Removed omarchy-notch keybinding from ${BINDINGS_LUA}"
fi

# 4. Remove CLI, data, staged sources, state, and shell plugin copy
rm -f "${BIN_DIR}/omarchy-notch"
rm -rf "${SHARE_DIR}" "${STATE_DIR}" "${PLUGIN_DIR}"

if command -v omarchy-shell >/dev/null 2>&1; then
  omarchy-shell shell reloadPlugins >/dev/null 2>&1 || true
fi

echo "[omarchy-notch] Uninstalled cleanly."
