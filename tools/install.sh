#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

BIN_DIR="${XDG_BIN_HOME:-$HOME/.local/bin}"
SHARE_DIR="${OMARCHY_NOTCH_SHARE_DIR:-${XDG_DATA_HOME:-$HOME/.local/share}/omarchy-notch}"
HYPR_DIR="${OMARCHY_NOTCH_HYPR_DIR:-${XDG_CONFIG_HOME:-$HOME/.config}/hypr}"
PLUGIN_DIR="${OMARCHY_NOTCH_PLUGIN_DIR:-${XDG_CONFIG_HOME:-$HOME/.config}/omarchy/plugins/ironsidexxvi.notch}"

ADD_KEYBIND=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    --keybind)
      ADD_KEYBIND=1
      shift
      ;;
    -h|--help)
      cat <<'EOF'
Usage: install.sh [--keybind]

Options:
  --keybind  Add SUPER + ALT + N keybinding to ~/.config/hypr/bindings.lua
EOF
      exit 0
      ;;
    *)
      echo "[omarchy-notch] Unknown option: $1" >&2
      exit 2
      ;;
  esac
done

if ! command -v jq >/dev/null 2>&1; then
  echo "[omarchy-notch] ERROR: jq is required but not installed (sudo pacman -S --needed jq)" >&2
  exit 1
fi

# 1. Build & install Hyprland C++ plugin + ABI stamp + staged rebuild sources
"${REPO_ROOT}/tools/build-hypr-plugin.sh"

# 2. Install CLI to ~/.local/bin/omarchy-notch
mkdir -p "${BIN_DIR}"
install -m 0755 "${REPO_ROOT}/bin/omarchy-notch" "${BIN_DIR}/omarchy-notch"
echo "[omarchy-notch] Installed CLI to ${BIN_DIR}/omarchy-notch"

# 3. Install Hyprland Lua loader (~/.config/hypr/notch.lua) and wire hyprland.lua
mkdir -p "${HYPR_DIR}"
install -m 0644 "${REPO_ROOT}/hypr/notch.lua" "${HYPR_DIR}/notch.lua"
echo "[omarchy-notch] Installed Hyprland loader to ${HYPR_DIR}/notch.lua"

HYPRLAND_LUA="${HYPR_DIR}/hyprland.lua"
if [[ -f "${HYPRLAND_LUA}" ]]; then
  if ! grep -q 'require("hypr\.notch")' "${HYPRLAND_LUA}"; then
    cp "${HYPRLAND_LUA}" "${HYPRLAND_LUA}.bak.$(date +%s)"
    printf '\n-- Omarchy Notch: Apple Silicon hardware notch-free display mode\nrequire("hypr.notch")\n' >> "${HYPRLAND_LUA}"
    echo "[omarchy-notch] Added require(\"hypr.notch\") to ${HYPRLAND_LUA}"
  else
    echo "[omarchy-notch] ${HYPRLAND_LUA} already loads hypr.notch"
  fi
fi

# 4. Install Omarchy shell service plugin as a clean non-symlinked directory copy
if [[ -f "${REPO_ROOT}/manifest.json" ]]; then
  rm -rf "${PLUGIN_DIR}"
  mkdir -p "${PLUGIN_DIR}/i18n"

  for f in manifest.json Service.qml Model.js; do
    if [[ -f "${REPO_ROOT}/${f}" ]]; then
      install -m 0644 "${REPO_ROOT}/${f}" "${PLUGIN_DIR}/${f}"
    fi
  done

  if [[ -d "${REPO_ROOT}/i18n" ]]; then
    for lang_file in "${REPO_ROOT}/i18n"/*.json; do
      [[ -f "${lang_file}" ]] || continue
      install -m 0644 "${lang_file}" "${PLUGIN_DIR}/i18n/$(basename "${lang_file}")"
    done
  fi

  echo "[omarchy-notch] Installed Omarchy shell service plugin to ${PLUGIN_DIR}"

  if command -v omarchy >/dev/null 2>&1; then
    omarchy plugin validate "${PLUGIN_DIR}"
  fi
fi

# 5. Optional keybinding in ~/.config/hypr/bindings.lua
if [[ "${ADD_KEYBIND}" -eq 1 ]]; then
  BINDINGS_LUA="${HYPR_DIR}/bindings.lua"
  if [[ -f "${BINDINGS_LUA}" ]]; then
    if ! grep -q 'omarchy-notch' "${BINDINGS_LUA}"; then
      cp "${BINDINGS_LUA}" "${BINDINGS_LUA}.bak.$(date +%s)"
      printf '\n-- Display Notch toggle (fullscreen only)\no.bind("SUPER + ALT + N", "Toggle display notch", "omarchy-notch toggle")\n' >> "${BINDINGS_LUA}"
      echo "[omarchy-notch] Added SUPER + ALT + N binding to ${BINDINGS_LUA}"
    else
      echo "[omarchy-notch] Binding already present in ${BINDINGS_LUA}"
    fi
  fi
fi

# 6. Load Hyprland plugin live if Hyprland is running
if command -v hyprctl >/dev/null 2>&1 && hyprctl version -j >/dev/null 2>&1; then
  SO_PATH="${SHARE_DIR}/omarchy-notch-hypr.so"
  if hyprctl plugin list 2>/dev/null | grep -q 'Plugin omarchy-notch'; then
    hyprctl plugin unload "${SO_PATH}" >/dev/null 2>&1 || true
  fi
  hyprctl plugin load "${SO_PATH}" >/dev/null
  echo "[omarchy-notch] Loaded ${SO_PATH} into running Hyprland"
fi

# 7. Rescan & enable Omarchy shell service plugin (cleanly removing any legacy bar placement)
if command -v omarchy >/dev/null 2>&1; then
  omarchy plugin disable ironsidexxvi.notch >/dev/null 2>&1 || true
fi
if command -v omarchy-shell >/dev/null 2>&1; then
  omarchy-shell shell rescanPlugins >/dev/null 2>&1 || true
  omarchy-shell shell reloadPlugins >/dev/null 2>&1 || true
fi
if command -v omarchy >/dev/null 2>&1; then
  omarchy plugin enable ironsidexxvi.notch || true
fi

if [[ ":${PATH}:" != *":${BIN_DIR}:"* ]]; then
  echo "[omarchy-notch] Note: ${BIN_DIR} is not in your PATH. Add it to run 'omarchy-notch' directly."
fi

if ! compgen -G "/sys/class/drm/card*-eDP-*/notch" >/dev/null 2>&1; then
  echo "[omarchy-notch] Note: No supported Apple Silicon notch/island panel detected on this machine; plugin will remain idle."
fi

echo "[omarchy-notch] Installation complete."
