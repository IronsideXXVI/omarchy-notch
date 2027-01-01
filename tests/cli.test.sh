#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
CLI="${REPO_ROOT}/bin/omarchy-notch"

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "${TMP_DIR}"' EXIT

PASS=0
FAIL=0

assert_eq() {
  local expected="$1"
  local actual="$2"
  local label="$3"
  if [[ "$expected" == "$actual" ]]; then
    PASS=$((PASS + 1))
  else
    echo "FAIL: ${label}: expected='${expected}', actual='${actual}'" >&2
    FAIL=$((FAIL + 1))
  fi
}

assert_contains() {
  local needle="$1"
  local haystack="$2"
  local label="$3"
  if [[ "$haystack" == *"$needle"* ]]; then
    PASS=$((PASS + 1))
  else
    echo "FAIL: ${label}: expected output to contain '${needle}', got:\n${haystack}" >&2
    FAIL=$((FAIL + 1))
  fi
}

# Create mock hyprctl script driven by MOCK_MODE env var
MOCK_HYPRCTL="${TMP_DIR}/mock-hyprctl"
cat > "${MOCK_HYPRCTL}" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

ARGS_LOG="${MOCK_LOG_FILE:-/dev/null}"
printf '%s\n' "$*" >> "${ARGS_LOG}"

MODE="${MOCK_MODE:-shown}"

if [[ "$1" == "version" ]]; then
  echo '{"version":"0.57.2","commit":"deadbeef","abiHash":"deadbeef_aq_0.16"}'
  exit 0
fi

if [[ "$1" == "plugin" && "$2" == "list" ]]; then
  if [[ "${MOCK_PLUGIN_LOADED:-1}" == "1" ]]; then
    echo "Plugin omarchy-notch by IronsideXXVI:"
  fi
  exit 0
fi

if [[ "$1" == "-j" && "$2" == "notch" ]]; then
  ACTION="$3"
  MONITOR="${4:-eDP-1}"
  case "$MODE" in
    not_loaded)
      echo "unknown request"
      exit 0
      ;;
    unsupported)
      echo '{"supported":false,"reason":"no_notched_apple_panel","notchHidden":false,"message":"No notched Apple Silicon display detected"}'
      exit 0
      ;;
    error)
      echo '{"ok":false,"supported":true,"error":"applyMonitorRule failed"}'
      exit 0
      ;;
    not_fullscreen)
      if [[ "$ACTION" == "hide" || "$ACTION" == "toggle" ]]; then
        echo '{"ok":false,"supported":true,"inFullscreen":false,"reason":"not_fullscreen","error":"Notch-free mode is only available in fullscreen"}'
        exit 0
      fi
      ;;
  esac

  case "$ACTION" in
    hide)
      STATE="hidden"; HIDDEN="true"; ACT_H=1890; LOG_H=945
      ;;
    show)
      STATE="shown"; HIDDEN="false"; ACT_H=1964; LOG_H=982
      ;;
    toggle)
      if [[ "$MODE" == "shown" ]]; then
        STATE="hidden"; HIDDEN="true"; ACT_H=1890; LOG_H=945
      else
        STATE="shown"; HIDDEN="false"; ACT_H=1964; LOG_H=982
      fi
      ;;
    status)
      if [[ "$MODE" == "hidden" ]]; then
        STATE="hidden"; HIDDEN="true"; ACT_H=1890; LOG_H=945
      else
        STATE="shown"; HIDDEN="false"; ACT_H=1964; LOG_H=982
      fi
      ;;
    *)
      echo '{"ok":false,"error":"bad action"}'
      exit 0
      ;;
  esac

  cat <<JSON
{"supported":true,"monitor":"${MONITOR}","enabled":${HIDDEN},"state":"${STATE}","notchHidden":${HIDDEN},"inFullscreen":true,"notchRows":74,"source":"sysfs_cutout_geometry","fullMode":{"width":3024,"height":1964,"refreshRate":120.00},"notchFreeMode":{"width":3024,"height":1890,"refreshRate":120.00},"activeMode":{"width":3024,"height":${ACT_H},"refreshRate":120.00},"logicalSize":{"width":1512,"height":${LOG_H}},"scale":2.0000,"bitdepth":10,"colorManagement":"hdr","vrr":false}
JSON
  exit 0
fi

echo "unexpected mock args: $*" >&2
exit 1
EOF
chmod +x "${MOCK_HYPRCTL}"

export OMARCHY_NOTCH_HYPRCTL="${MOCK_HYPRCTL}"
export MOCK_LOG_FILE="${TMP_DIR}/calls.log"

# Test 1: toggle from shown -> hidden
out="$(MOCK_MODE=shown "${CLI}" toggle)"
assert_eq "hidden" "$out" "toggle from shown"

# Test 2: toggle from hidden -> shown
out="$(MOCK_MODE=hidden "${CLI}" toggle)"
assert_eq "shown" "$out" "toggle from hidden"

# Test 3: hide & aliases (crop, notch-free)
for alias_cmd in hide crop notch-free; do
  out="$(MOCK_MODE=shown "${CLI}" "${alias_cmd}")"
  assert_eq "hidden" "$out" "alias ${alias_cmd}"
done

# Test 4: show & alias (full)
for alias_cmd in show full; do
  out="$(MOCK_MODE=hidden "${CLI}" "${alias_cmd}")"
  assert_eq "shown" "$out" "alias ${alias_cmd}"
done

# Test 5: monitor arg passthrough
: > "${MOCK_LOG_FILE}"
out="$(MOCK_MODE=shown "${CLI}" hide eDP-2)"
assert_eq "hidden" "$out" "hide with explicit monitor"
assert_contains "-j notch hide eDP-2" "$(cat "${MOCK_LOG_FILE}")" "monitor arg forwarded to hyprctl"

# Test 6: status human-readable output
out="$(MOCK_MODE=hidden "${CLI}" status)"
assert_contains "Monitor:          eDP-1" "$out" "status monitor line"
assert_contains "Setting:          on" "$out" "status setting line"
assert_contains "Active state:     hidden" "$out" "status hidden line"
assert_contains "3024x1890@120Hz" "$out" "status active mode"

# Test 7: status --json
out="$(MOCK_MODE=hidden "${CLI}" status --json)"
assert_eq "true" "$(printf '%s' "$out" | jq -r '.notchHidden')" "status --json notchHidden"
assert_eq "74" "$(printf '%s' "$out" | jq -r '.notchRows')" "status --json notchRows"

# Test 8: unsupported hardware -> exit code 3
set +e
out="$(MOCK_MODE=unsupported "${CLI}" status --json 2>&1)"
rc=$?
set -e
assert_eq "3" "$rc" "unsupported status --json exit code"
assert_eq "false" "$(printf '%s' "$out" | jq -r '.supported')" "unsupported json supported=false"

set +e
out="$(MOCK_MODE=unsupported "${CLI}" toggle 2>&1)"
rc=$?
set -e
assert_eq "3" "$rc" "unsupported toggle exit code"

# Test 9: plugin not loaded -> exit code 1
set +e
out="$(MOCK_MODE=not_loaded "${CLI}" status 2>&1)"
rc=$?
set -e
assert_eq "1" "$rc" "plugin not loaded exit code"
assert_contains "not loaded" "$out" "plugin not loaded error message"

# Test 10: runtime IPC error -> exit code 1
set +e
out="$(MOCK_MODE=error "${CLI}" hide 2>&1)"
rc=$?
set -e
assert_eq "1" "$rc" "runtime error exit code"

# Test 11: invalid command / usage -> exit code 2
set +e
out="$("${CLI}" bogus-command 2>&1)"
rc=$?
set -e
assert_eq "2" "$rc" "unknown command exit code"

set +e
out="$("${CLI}" 2>&1)"
rc=$?
set -e
assert_eq "2" "$rc" "no arguments exit code"

set +e
out="$("${CLI}" status --bad-flag 2>&1)"
rc=$?
set -e
assert_eq "2" "$rc" "invalid status flag exit code"

# Test 12: not in fullscreen -> exit code 4
set +e
out="$(MOCK_MODE=not_fullscreen "${CLI}" hide 2>&1)"
rc=$?
set -e
assert_eq "4" "$rc" "not_fullscreen hide exit code"
assert_contains "fullscreen" "$out" "not_fullscreen error message"

set +e
out="$(MOCK_MODE=not_fullscreen "${CLI}" toggle 2>&1)"
rc=$?
set -e
assert_eq "4" "$rc" "not_fullscreen toggle exit code"

# Test 13: --version and --help
out="$("${CLI}" --version)"
assert_contains "omarchy-notch 1.0.0" "$out" "version output"
out="$("${CLI}" --help)"
assert_contains "Usage: omarchy-notch" "$out" "help output"

# Test 14: Self-contained uninstall works even when source repo is absent,
# and removes both hyprland.lua require line and bindings.lua keybind.
UNINSTALL_SANDBOX="${TMP_DIR}/uninstall-sandbox"
mkdir -p \
  "${UNINSTALL_SANDBOX}/bin" \
  "${UNINSTALL_SANDBOX}/share/omarchy-notch" \
  "${UNINSTALL_SANDBOX}/state/omarchy-notch" \
  "${UNINSTALL_SANDBOX}/hypr" \
  "${UNINSTALL_SANDBOX}/plugin"

cp "${CLI}" "${UNINSTALL_SANDBOX}/bin/omarchy-notch"
chmod +x "${UNINSTALL_SANDBOX}/bin/omarchy-notch"
touch "${UNINSTALL_SANDBOX}/share/omarchy-notch/omarchy-notch-hypr.so"
touch "${UNINSTALL_SANDBOX}/state/omarchy-notch/state.json"
touch "${UNINSTALL_SANDBOX}/hypr/notch.lua"
touch "${UNINSTALL_SANDBOX}/plugin/manifest.json"
cat > "${UNINSTALL_SANDBOX}/hypr/hyprland.lua" <<'LUA'
require("default.hypr.omarchy")

-- Omarchy Notch: Apple Silicon hardware notch-free display mode
require("hypr.notch")
LUA
cat > "${UNINSTALL_SANDBOX}/hypr/bindings.lua" <<'LUA'
o.bind("SUPER + RETURN", "Terminal", "xdg-terminal-exec")

-- Display Notch toggle (fullscreen only)
o.bind("SUPER + ALT + N", "Toggle display notch", "omarchy-notch toggle")
LUA

# Provide a mock hyprctl that handles `notch show` and `plugin unload`
UNINSTALL_HYPRCTL="${UNINSTALL_SANDBOX}/mock-hyprctl"
cat > "${UNINSTALL_HYPRCTL}" <<'EOF'
#!/usr/bin/env bash
exit 0
EOF
chmod +x "${UNINSTALL_HYPRCTL}"

out="$(
  OMARCHY_NOTCH_HYPRCTL="${UNINSTALL_HYPRCTL}" \
  OMARCHY_NOTCH_OMARCHY_CMD="true" \
  OMARCHY_NOTCH_SHELL_CMD="true" \
  XDG_BIN_HOME="${UNINSTALL_SANDBOX}/bin" \
  OMARCHY_NOTCH_SHARE_DIR="${UNINSTALL_SANDBOX}/share/omarchy-notch" \
  OMARCHY_NOTCH_STATE_DIR="${UNINSTALL_SANDBOX}/state/omarchy-notch" \
  OMARCHY_NOTCH_HYPR_DIR="${UNINSTALL_SANDBOX}/hypr" \
  OMARCHY_NOTCH_PLUGIN_DIR="${UNINSTALL_SANDBOX}/plugin" \
  "${UNINSTALL_SANDBOX}/bin/omarchy-notch" uninstall
)"
assert_contains "Uninstalled cleanly." "$out" "standalone uninstall output"
assert_eq "0" "$(test -e "${UNINSTALL_SANDBOX}/bin/omarchy-notch" && echo 1 || echo 0)" "standalone uninstall removes CLI"
assert_eq "0" "$(test -e "${UNINSTALL_SANDBOX}/share/omarchy-notch" && echo 1 || echo 0)" "standalone uninstall removes share dir"
assert_eq "0" "$(test -e "${UNINSTALL_SANDBOX}/state/omarchy-notch" && echo 1 || echo 0)" "standalone uninstall removes state dir"
assert_eq "0" "$(test -e "${UNINSTALL_SANDBOX}/hypr/notch.lua" && echo 1 || echo 0)" "standalone uninstall removes notch.lua"
assert_eq "0" "$(test -e "${UNINSTALL_SANDBOX}/plugin" && echo 1 || echo 0)" "standalone uninstall removes shell plugin"
assert_eq "0" "$(grep -c 'hypr\.notch' "${UNINSTALL_SANDBOX}/hypr/hyprland.lua" || true)" "standalone uninstall removes require(hypr.notch)"
assert_eq "0" "$(grep -c 'omarchy-notch toggle' "${UNINSTALL_SANDBOX}/hypr/bindings.lua" || true)" "standalone uninstall removes keybind"
assert_contains "Terminal" "$(cat "${UNINSTALL_SANDBOX}/hypr/bindings.lua")" "standalone uninstall preserves other bindings"

echo "CLI tests: ${PASS} passed, ${FAIL} failed."
if [[ "${FAIL}" -gt 0 ]]; then
  exit 1
fi
