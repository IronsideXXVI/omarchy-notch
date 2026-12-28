.pragma library

var ICON_FULL = "󰌢"        // md-laptop (U+F0322)
var ICON_NOTCH_FREE = "󱔓"  // md-dock_top (U+F1513)
var ICON_UNSUPPORTED = "󰛧" // md-laptop_off (U+F06E7)

var MAX_RAW_JSON_BYTES = 16384
var MAX_TEXT_LENGTH = 160

function sanitizePlainText(value, maxLen) {
  var limit = (typeof maxLen === "number" && maxLen > 0) ? Math.floor(maxLen) : MAX_TEXT_LENGTH
  var text = String(value === undefined || value === null ? "" : value)
  // Neutralize angle brackets so QML AutoText sinks can never parse tags like <img src=...> or <b>.
  text = text.replace(/</g, "\u2039").replace(/>/g, "\u203a")
  // Strip control characters (including NUL, ESC, newlines, tabs) and collapse whitespace.
  text = text.replace(/[\u0000-\u001f\u007f]+/g, " ").replace(/\s+/g, " ").trim()
  if (text.length > limit) {
    text = text.slice(0, limit)
  }
  return text
}

function clampInt(value, minVal, maxVal, fallback) {
  var n = Number(value)
  if (!isFinite(n)) return fallback
  n = Math.round(n)
  if (n < minVal) return minVal
  if (n > maxVal) return maxVal
  return n
}

function clampFloat(value, minVal, maxVal, fallback) {
  var n = Number(value)
  if (!isFinite(n)) return fallback
  if (n < minVal) return minVal
  if (n > maxVal) return maxVal
  return n
}

function defaultStatus(pluginLoaded, reason) {
  return {
    pluginLoaded: !!pluginLoaded,
    supported: false,
    enabled: false,
    notchHidden: false,
    inFullscreen: false,
    monitor: "",
    notchRows: 0,
    activeWidth: 0,
    activeHeight: 0,
    activeRefreshHz: 0,
    fullWidth: 0,
    fullHeight: 0,
    fullRefreshHz: 0,
    notchFreeWidth: 0,
    notchFreeHeight: 0,
    logicalWidth: 0,
    logicalHeight: 0,
    scale: 1,
    bitdepth: 8,
    colorManagement: "",
    vrr: false,
    reason: sanitizePlainText(reason || "", 64)
  }
}

function parseStatusJson(rawText) {
  var raw = String(rawText === undefined || rawText === null ? "" : rawText).trim()
  if (!raw || raw.length > MAX_RAW_JSON_BYTES) {
    return defaultStatus(false, "invalid_or_empty_response")
  }

  var parsed
  try {
    parsed = JSON.parse(raw)
  } catch (e) {
    return defaultStatus(false, "plugin_not_loaded")
  }

  if (!parsed || typeof parsed !== "object" || Array.isArray(parsed)) {
    return defaultStatus(false, "invalid_payload")
  }

  if (parsed.ok === false && parsed.supported === undefined) {
    return defaultStatus(true, parsed.error || "command_failed")
  }

  var supported = parsed.supported === true
  if (!supported) {
    return defaultStatus(true, parsed.reason || "no_notched_apple_panel")
  }

  var activeMode = parsed.activeMode || {}
  var fullMode = parsed.fullMode || {}
  var notchFreeMode = parsed.notchFreeMode || {}
  var logicalSize = parsed.logicalSize || {}

  return {
    pluginLoaded: true,
    supported: true,
    enabled: parsed.enabled === true,
    notchHidden: parsed.notchHidden === true || parsed.state === "hidden",
    inFullscreen: parsed.inFullscreen === true,
    monitor: sanitizePlainText(parsed.monitor || "", 32),
    notchRows: clampInt(parsed.notchRows, 0, 2048, 0),
    activeWidth: clampInt(activeMode.width, 0, 32768, 0),
    activeHeight: clampInt(activeMode.height, 0, 32768, 0),
    activeRefreshHz: clampFloat(activeMode.refreshRate, 0, 1000, 0),
    fullWidth: clampInt(fullMode.width, 0, 32768, 0),
    fullHeight: clampInt(fullMode.height, 0, 32768, 0),
    fullRefreshHz: clampFloat(fullMode.refreshRate, 0, 1000, 0),
    notchFreeWidth: clampInt(notchFreeMode.width, 0, 32768, 0),
    notchFreeHeight: clampInt(notchFreeMode.height, 0, 32768, 0),
    logicalWidth: clampInt(logicalSize.width, 0, 32768, 0),
    logicalHeight: clampInt(logicalSize.height, 0, 32768, 0),
    scale: clampFloat(parsed.scale, 0.1, 10, 1),
    bitdepth: clampInt(parsed.bitdepth, 6, 16, 8),
    colorManagement: sanitizePlainText(parsed.colorManagement || "", 24),
    vrr: parsed.vrr === true,
    reason: ""
  }
}

function iconForState(notchHidden, supported, pluginLoaded) {
  if (!pluginLoaded || !supported) return ICON_UNSUPPORTED
  return notchHidden ? ICON_NOTCH_FREE : ICON_FULL
}

function formatNumberSafe(value, decimals, formatNumberFn) {
  var n = Number(value)
  if (!isFinite(n)) n = 0
  if (typeof formatNumberFn === "function") {
    return sanitizePlainText(formatNumberFn(n, decimals), 32)
  }
  if (typeof decimals === "number" && decimals > 0) {
    return n.toFixed(decimals)
  }
  return String(Math.round(n))
}

function formatResolution(width, height, formatNumberFn) {
  if (!width || !height) return ""
  return formatNumberSafe(width, 0, formatNumberFn) + "\u00d7" + formatNumberSafe(height, 0, formatNumberFn)
}

function formatColorPreset(cm) {
  var clean = sanitizePlainText(cm || "", 24).toLowerCase()
  if (clean === "hdr" || clean === "hdr_edid") return "HDR"
  if (clean === "srgb") return "sRGB"
  if (clean === "dp3") return "Display P3"
  if (clean === "dcip3") return "DCI-P3"
  if (clean === "wide") return "Wide"
  if (clean === "edid") return "EDID"
  if (clean === "adobe") return "Adobe RGB"
  return clean ? clean.toUpperCase() : "sRGB"
}

function formatRefreshAndColor(refreshHz, bitdepth, colorManagement, formatNumberFn) {
  var hzText = formatNumberSafe(refreshHz, 0, formatNumberFn) + " Hz"
  var bitsText = formatNumberSafe(bitdepth, 0, formatNumberFn) + "-bit"
  var preset = formatColorPreset(colorManagement)
  return sanitizePlainText(hzText + " \u00b7 " + bitsText + " " + preset, 64)
}

function buildOsdPayload(icon, message, durationMs) {
  var dur = clampInt(durationMs, 200, 5000, 1000)
  return JSON.stringify({
    icon: sanitizePlainText(icon || ICON_FULL, 8),
    message: sanitizePlainText(message || "", 96),
    duration: dur
  })
}

if (typeof module !== "undefined") {
  module.exports = {
    ICON_FULL: ICON_FULL,
    ICON_NOTCH_FREE: ICON_NOTCH_FREE,
    ICON_UNSUPPORTED: ICON_UNSUPPORTED,
    sanitizePlainText: sanitizePlainText,
    parseStatusJson: parseStatusJson,
    iconForState: iconForState,
    formatResolution: formatResolution,
    formatColorPreset: formatColorPreset,
    formatRefreshAndColor: formatRefreshAndColor,
    buildOsdPayload: buildOsdPayload
  }
}
