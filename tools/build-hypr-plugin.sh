#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

SHARE_DIR="${OMARCHY_NOTCH_SHARE_DIR:-${XDG_DATA_HOME:-$HOME/.local/share}/omarchy-notch}"
BUILD_DIR="${OMARCHY_NOTCH_BUILD_DIR:-${REPO_ROOT}/hypr-plugin/build}"
HYPR_VERSION_H="${OMARCHY_NOTCH_VERSION_H:-/usr/include/hyprland/src/version.h}"
SO_TARGET="${SHARE_DIR}/omarchy-notch-hypr.so"
ABI_FILE="${SHARE_DIR}/abi.txt"
SOURCE_FILE="${SHARE_DIR}/source-dir.txt"

compute_abi_from_headers() {
  local header="$1"
  if [[ ! -r "$header" ]]; then
    return 1
  fi

  local commit aq hu hg hc hlg
  commit="$(sed -n 's/^#define GIT_COMMIT_HASH[[:space:]]*"\([^"]*\)".*/\1/p' "$header" | head -n1)"
  aq="$(sed -n 's/^#define AQUAMARINE_VERSION[[:space:]]*"\([^"]*\)".*/\1/p' "$header" | head -n1)"
  hu="$(sed -n 's/^#define HYPRUTILS_VERSION[[:space:]]*"\([^"]*\)".*/\1/p' "$header" | head -n1)"
  hg="$(sed -n 's/^#define HYPRGRAPHICS_VERSION[[:space:]]*"\([^"]*\)".*/\1/p' "$header" | head -n1)"
  hc="$(sed -n 's/^#define HYPRCURSOR_VERSION[[:space:]]*"\([^"]*\)".*/\1/p' "$header" | head -n1)"
  hlg="$(sed -n 's/^#define HYPRLANG_VERSION[[:space:]]*"\([^"]*\)".*/\1/p' "$header" | head -n1)"

  if [[ -z "$commit" ]]; then
    return 1
  fi

  strip_patch() {
    local v="$1"
    if [[ "$v" == *.* ]]; then
      printf '%s' "${v%.*}"
    else
      printf '%s' "$v"
    fi
  }

  if [[ -n "$aq" && -n "$hu" && -n "$hg" && -n "$hc" && -n "$hlg" ]]; then
    printf '%s_aq_%s_hu_%s_hg_%s_hc_%s_hlg_%s' \
      "$commit" "$(strip_patch "$aq")" "$(strip_patch "$hu")" \
      "$(strip_patch "$hg")" "$(strip_patch "$hc")" "$(strip_patch "$hlg")"
  else
    printf '%s' "$commit"
  fi
}

echo "[omarchy-notch] Configuring CMake build in ${BUILD_DIR}..."
cmake -S "${REPO_ROOT}/hypr-plugin" -B "${BUILD_DIR}" -DCMAKE_BUILD_TYPE=Release

echo "[omarchy-notch] Building omarchy-notch-hypr.so..."
cmake --build "${BUILD_DIR}" -j

if [[ ! -f "${BUILD_DIR}/omarchy-notch-hypr.so" ]]; then
  echo "[omarchy-notch] ERROR: Build did not produce ${BUILD_DIR}/omarchy-notch-hypr.so" >&2
  exit 1
fi

mkdir -p "${SHARE_DIR}"

# Atomic replace so an already-dlopen'd .so is never truncated in place.
TMP_SO="$(mktemp "${SHARE_DIR}/.omarchy-notch-hypr.so.XXXXXX")"
cp "${BUILD_DIR}/omarchy-notch-hypr.so" "${TMP_SO}"
chmod 0755 "${TMP_SO}"
mv -f "${TMP_SO}" "${SO_TARGET}"

ABI_HASH=""
if ABI_HASH="$(compute_abi_from_headers "${HYPR_VERSION_H}")" && [[ -n "${ABI_HASH}" ]]; then
  :
elif command -v hyprctl >/dev/null 2>&1; then
  ABI_HASH="$(hyprctl version -j 2>/dev/null | jq -r '.abiHash // .commit // empty' || true)"
fi

if [[ -n "${ABI_HASH}" ]]; then
  printf '%s\n' "${ABI_HASH}" > "${ABI_FILE}"
fi

printf '%s\n' "${REPO_ROOT}" > "${SOURCE_FILE}"

echo "[omarchy-notch] Installed plugin to ${SO_TARGET}"
if [[ -n "${ABI_HASH}" ]]; then
  echo "[omarchy-notch] Recorded ABI stamp: ${ABI_HASH}"
fi
