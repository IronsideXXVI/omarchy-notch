#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

SHARE_DIR="${OMARCHY_NOTCH_SHARE_DIR:-${XDG_DATA_HOME:-$HOME/.local/share}/omarchy-notch}"
HYPR_VERSION_H="${OMARCHY_NOTCH_VERSION_H:-/usr/include/hyprland/src/version.h}"
SO_TARGET="${SHARE_DIR}/omarchy-notch-hypr.so"
ABI_FILE="${SHARE_DIR}/abi.txt"
SOURCE_FILE="${SHARE_DIR}/source-dir.txt"
STAGED_SRC_DIR="${SHARE_DIR}/src"

if [[ -n "${OMARCHY_NOTCH_BUILD_DIR:-}" ]]; then
  BUILD_DIR="${OMARCHY_NOTCH_BUILD_DIR}"
elif [[ "${REPO_ROOT}" == "${STAGED_SRC_DIR}" ]]; then
  BUILD_DIR="${SHARE_DIR}/build"
else
  BUILD_DIR="${REPO_ROOT}/hypr-plugin/build"
fi

check_build_prereqs() {
  local missing_cmds=()
  local cmd
  for cmd in cmake pkg-config; do
    command -v "${cmd}" >/dev/null 2>&1 || missing_cmds+=("${cmd}")
  done
  if ! command -v g++ >/dev/null 2>&1 && ! command -v clang++ >/dev/null 2>&1; then
    missing_cmds+=("g++")
  fi

  if (( ${#missing_cmds[@]} > 0 )); then
    echo "[omarchy-notch] ERROR: Missing required build tool(s): ${missing_cmds[*]}" >&2
    echo "[omarchy-notch] Install them on Arch/Omarchy with: sudo pacman -S --needed cmake base-devel pkgconf" >&2
    exit 1
  fi

  local missing_pkgs=()
  local pkg
  for pkg in hyprland aquamarine libdrm lua; do
    pkg-config --exists "${pkg}" 2>/dev/null || missing_pkgs+=("${pkg}")
  done

  if (( ${#missing_pkgs[@]} > 0 )); then
    echo "[omarchy-notch] ERROR: Missing pkg-config development package(s): ${missing_pkgs[*]}" >&2
    echo "[omarchy-notch] Ensure Hyprland and its headers are installed: sudo pacman -S --needed hyprland aquamarine libdrm lua" >&2
    exit 1
  fi
}

stage_rebuild_sources() {
  if [[ "${REPO_ROOT}" == "${STAGED_SRC_DIR}" ]]; then
    return 0
  fi

  mkdir -p "${STAGED_SRC_DIR}/hypr-plugin/src" "${STAGED_SRC_DIR}/tools"
  install -m 0644 "${REPO_ROOT}/hypr-plugin/CMakeLists.txt" "${STAGED_SRC_DIR}/hypr-plugin/CMakeLists.txt"
  install -m 0644 "${REPO_ROOT}/hypr-plugin/src/main.cpp" "${STAGED_SRC_DIR}/hypr-plugin/src/main.cpp"
  install -m 0644 "${REPO_ROOT}/hypr-plugin/src/notch_math.hpp" "${STAGED_SRC_DIR}/hypr-plugin/src/notch_math.hpp"
  install -m 0755 "${REPO_ROOT}/tools/build-hypr-plugin.sh" "${STAGED_SRC_DIR}/tools/build-hypr-plugin.sh"
}

check_build_prereqs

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

BUILD_TESTS_FLAG="ON"
if [[ ! -f "${REPO_ROOT}/hypr-plugin/tests/test_notch_math.cpp" ]]; then
  BUILD_TESTS_FLAG="OFF"
fi

echo "[omarchy-notch] Configuring CMake build in ${BUILD_DIR}..."
cmake -S "${REPO_ROOT}/hypr-plugin" -B "${BUILD_DIR}" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS="${BUILD_TESTS_FLAG}"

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

stage_rebuild_sources

ABI_HASH=""
if ABI_HASH="$(compute_abi_from_headers "${HYPR_VERSION_H}")" && [[ -n "${ABI_HASH}" ]]; then
  :
elif command -v hyprctl >/dev/null 2>&1 && command -v jq >/dev/null 2>&1; then
  ABI_HASH="$(hyprctl version -j 2>/dev/null | jq -r '.abiHash // .commit // empty' || true)"
fi

if [[ -n "${ABI_HASH}" ]]; then
  printf '%s\n' "${ABI_HASH}" > "${ABI_FILE}"
fi

if [[ "${REPO_ROOT}" != "${STAGED_SRC_DIR}" ]]; then
  printf '%s\n' "${REPO_ROOT}" > "${SOURCE_FILE}"
fi

echo "[omarchy-notch] Installed plugin to ${SO_TARGET}"
if [[ -n "${ABI_HASH}" ]]; then
  echo "[omarchy-notch] Recorded ABI stamp: ${ABI_HASH}"
fi
