import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import "Model.js" as Model

Item {
  id: root

  property var shell: null

  property bool initialized: false
  property bool pluginLoaded: false
  property bool supported: false
  property bool notchEnabled: false
  property bool notchHidden: false
  property bool inFullscreen: false
  property string monitorName: ""
  property int notchRows: 0
  property int activeWidth: 0
  property int activeHeight: 0
  property real activeRefreshHz: 0
  property int fullWidth: 0
  property int fullHeight: 0
  property real fullRefreshHz: 0
  property int notchFreeWidth: 0
  property int notchFreeHeight: 0
  property int logicalWidth: 0
  property int logicalHeight: 0
  property real displayScale: 1
  property int bitdepth: 8
  property string colorManagement: ""
  property bool vrrActive: false
  property string statusReason: ""
  property string lastRawJson: "{}"

  property bool showOsd: true
  property bool abiNotified: false
  property bool busy: false
  property string pendingAction: ""

  signal stateUpdated()

  Commons.Translations {
    id: strings
    directory: Qt.resolvedUrl("i18n")
  }

  function applyParsedStatus(rawText, allowOsd) {
    var prevInitialized = root.initialized
    var prevEnabled = root.notchEnabled
    var parsed = Model.parseStatusJson(rawText)

    root.lastRawJson = parsed.pluginLoaded ? String(rawText || "{}").trim() : JSON.stringify({
      supported: false,
      pluginLoaded: false,
      enabled: false,
      notchHidden: false,
      inFullscreen: false,
      reason: parsed.reason
    })

    root.pluginLoaded = parsed.pluginLoaded
    root.supported = parsed.supported
    root.notchEnabled = parsed.enabled
    root.notchHidden = parsed.notchHidden
    root.inFullscreen = parsed.inFullscreen
    root.monitorName = parsed.monitor
    root.notchRows = parsed.notchRows
    root.activeWidth = parsed.activeWidth
    root.activeHeight = parsed.activeHeight
    root.activeRefreshHz = parsed.activeRefreshHz
    root.fullWidth = parsed.fullWidth
    root.fullHeight = parsed.fullHeight
    root.fullRefreshHz = parsed.fullRefreshHz
    root.notchFreeWidth = parsed.notchFreeWidth
    root.notchFreeHeight = parsed.notchFreeHeight
    root.logicalWidth = parsed.logicalWidth
    root.logicalHeight = parsed.logicalHeight
    root.displayScale = parsed.scale
    root.bitdepth = parsed.bitdepth
    root.colorManagement = parsed.colorManagement
    root.vrrActive = parsed.vrr
    root.statusReason = parsed.reason
    root.initialized = true

    root.stateUpdated()

    // Only fire the OSD pill when the user's sticky setting itself changes,
    // not on every automatic enter/exit fullscreen transition.
    if (allowOsd && prevInitialized && root.supported && root.showOsd && prevEnabled !== root.notchEnabled) {
      root.showToggleOsd(root.notchEnabled)
    }

    if (!root.pluginLoaded && !root.abiNotified) {
      root.checkAbiDrift()
    }
  }

  function showToggleOsd(hidden) {
    var icon = hidden ? Model.ICON_NOTCH_FREE : Model.ICON_FULL
    var msg = hidden ? strings.t("osd.hidden") : strings.t("osd.shown")
    var payload = Model.buildOsdPayload(icon, msg, 1000)
    Quickshell.execDetached(["omarchy-shell", "-q", "osd", "show", payload])
  }

  function checkAbiDrift() {
    if (!abiCheckProc.running) {
      abiCheckProc.running = true
    }
  }

  function refresh() {
    if (statusProc.running) return
    statusProc.running = true
  }

  function scheduleRefresh() {
    refreshDebounce.restart()
  }

  function runSwitch(action) {
    if (action !== "toggle" && action !== "hide" && action !== "show") return
    if (actionProc.running) {
      root.pendingAction = action
      return
    }
    root.busy = true
    actionProc.command = ["hyprctl", "-j", "notch", action]
    actionProc.running = true
  }

  function toggle() {
    runSwitch("toggle")
  }

  function hideNotch() {
    runSwitch("hide")
  }

  function showNotch() {
    runSwitch("show")
  }

  function rebuildPlugin() {
    if (rebuildProc.running) return
    root.busy = true
    rebuildProc.running = true
  }

  // Reactive screen geometry watcher (zero polling timers): re-queries status
  // only when a Wayland screen's dimensions or count change.
  Variants {
    model: Quickshell.screens
    delegate: QtObject {
      required property var modelData
      property int screenWidth: modelData ? modelData.width : 0
      property int screenHeight: modelData ? modelData.height : 0
      onScreenWidthChanged: root.scheduleRefresh()
      onScreenHeightChanged: root.scheduleRefresh()
    }
  }

  Timer {
    id: refreshDebounce
    interval: 120
    repeat: false
    onTriggered: root.refresh()
  }

  Process {
    id: statusProc
    command: ["hyprctl", "-j", "notch", "status"]
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: root.applyParsedStatus(text, true)
    }
    onExited: function(exitCode) {
      if (exitCode !== 0 && !root.initialized) {
        root.applyParsedStatus("", false)
      }
    }
  }

  function applyActionResponse(rawText) {
    var raw = String(rawText || "").trim()
    try {
      var parsed = JSON.parse(raw)
      if (parsed && parsed.ok === false && parsed.reason === "not_fullscreen") {
        root.inFullscreen = false
        return
      }
    } catch (e) {
      // Fall through to standard parser
    }
    root.applyParsedStatus(raw, true)
  }

  Process {
    id: actionProc
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: root.applyActionResponse(text)
    }
    onExited: function() {
      root.busy = false
      if (root.pendingAction !== "") {
        var next = root.pendingAction
        root.pendingAction = ""
        root.runSwitch(next)
      }
    }
  }

  Process {
    id: rebuildProc
    command: ["omarchy-notch", "rebuild"]
    onExited: function() {
      root.busy = false
      root.abiNotified = false
      root.refresh()
    }
  }

  // Only notify about ABI drift if the user actually has an installed .so
  // and a notched Apple panel on this machine.
  Process {
    id: abiCheckProc
    command: ["bash", "-c", "test -f \"${XDG_DATA_HOME:-$HOME/.local/share}/omarchy-notch/omarchy-notch-hypr.so\" && ls /sys/class/drm/card*-eDP-*/notch >/dev/null 2>&1"]
    onExited: function(exitCode) {
      if (exitCode === 0 && !root.pluginLoaded && !root.abiNotified) {
        root.abiNotified = true
        var title = Model.sanitizePlainText(strings.t("notify.abiTitle"), 80)
        var body = Model.sanitizePlainText(strings.t("notify.abiBody"), 160)
        Quickshell.execDetached(["omarchy-notification-send", title, body])
      }
    }
  }

  Component.onCompleted: refresh()

  ShellIpc {
    target: "ironsidexxvi.notch"

    function toggle(): string {
      if (!root.supported) return "unsupported"
      if (!root.inFullscreen) return "not_fullscreen"
      var expected = !root.notchEnabled
      root.toggle()
      return expected ? "hidden" : "shown"
    }

    function hide(): string {
      if (!root.supported) return "unsupported"
      if (!root.inFullscreen) return "not_fullscreen"
      root.hideNotch()
      return "hidden"
    }

    function show(): string {
      root.showNotch()
      return root.supported ? "shown" : "unsupported"
    }

    function status(): string {
      return root.lastRawJson
    }

    function ping(): string {
      return "ok"
    }
  }
}
