# Omarchy Notch — Technical Specification

> **Plugin ID:** `ironsidexxvi.notch`  
> **CLI:** `omarchy-notch`  
> **Hyprland Companion Plugin:** `omarchy-notch` (`omarchy-notch-hypr.so`)  
> **Target Platform:** Apple Silicon MacBooks (M1–M5 Pro/Air with display notch) running Omarchy (Arch Linux, Linux 7.3+ `appledrm`, Aquamarine 0.16+, Hyprland 0.57+, `omarchy-shell` / Quickshell)

---

## 1. Problem Statement & User Goal

On M-series MacBooks with a camera notch, Omarchy configures the built-in display (`eDP-1`) at its full physical resolution (for example, `3024×1964@120Hz` on the 14-inch M4 MacBook Pro). While Omarchy's top bar is notch-aware during normal tiled use, **true fullscreen windows** (`Super+F` or app-requested fullscreen) span the entire `0..width × 0..height` output, causing app headers, tab bars, toolbars, and menus to sit behind the camera housing.

Some workloads (video playback, games) look great spanning the full display, while productivity apps and browsers often need macOS-style notch avoidance where the top edge of the screen ends cleanly below the notch.

### Desired Behavior

1. **One command / shortcut / toggle** resizes the built-in screen so its active area ends **flush with the bottom of the notch** (e.g., `3024×1964` → `3024×1890`, exact `16:10`).
2. **Hardware pitch-black notch strip:** Every pixel in the notch band is literally not scanned out (pitch black / Mini-LED backlight off in hardware), not hidden behind a software rectangle.
3. **Works in every mode — fullscreen, tiled, or floating:** Because the display's real resolution changes, true fullscreen windows, tiled layouts, floating windows, screenshots, screen recordings, pointer bounds, and touch input all automatically respect the smaller screen.
4. **Instant, flicker-free, zero-root toggling:** Switching between **Full** (`shown`) and **Notch-Free** (`hidden`) happens in a single frame with no display blanking, no modeset, and no `sudo`/`pkexec` prompt.
5. **Seamless Omarchy integration:**
   - `omarchy.bar` automatically collapses its notch floor and re-centers the clock in notch-free mode, and restores notch-aware layout in full mode.
   - 10-bit Liquid Retina XDR (`bitdepth=10`, `cm=hdr`), ProMotion VRR, display scale, and external monitors remain intact.
   - Ships as a clean Omarchy shell plugin (`service` + optional `bar-widget`) + CLI (`omarchy-notch`) + lightweight Hyprland C++ plugin (`omarchy-notch-hypr.so`).

---

## 2. Verified Hardware, Kernel & Compositor Mechanics

This architecture is derived directly from inspecting the live target system (`Apple MacBook Pro 14-inch, M4, 2024`, kernel `7.3.0-ARCH`, `appledrm`, `aquamarine 0.16.0`, `hyprland 0.57.2`, and `/usr/share/omarchy/shell/`).

### 2.1 How the Linux 7.3+ `appledrm` Kernel Handles the Notch

Documented in kernel `Documentation/gpu/apple-dcp-notch.rst` and implemented in `drivers/gpu/drm/apple/dcp-notch.h`, `apple_drv.c`, and `iomfb.c`:

- The panel always runs its native hardware timing. For every timing, the driver recognizes **two geometries**:
  - **Full mode:** covers the entire panel including `notch_rows` (on 14" M4: `3024×1964@120Hz`, `clock=804560` kHz, `h=(3024, 3032, 3064, 3104)`, `v=(1964, 2066, 2074, 2160)`, `flags=0x0`).
  - **Notch-free twin:** `notch_rows` shorter vertically, folded into the vertical sync pulse so clock, totals, and refresh rate are unchanged (`dcp_notch_free_mode()`):
    ```c
    twin.vdisplay    = full.vdisplay    - notch_rows;  // 1964 - 74 = 1890
    twin.vsync_start = full.vsync_start - notch_rows;  // 2066 - 74 = 1992
    // clock, hdisplay, hsync_start, hsync_end, htotal, vsync_end, vtotal, flags IDENTICAL
    ```
- **Both geometries are always accepted** in DRM atomic commits regardless of `/sys/class/drm/card*-eDP-*/notch` (`shown` vs `hidden`).
- **Fastset / zero-modeset switching:** `apple_connector_mode_fastset()` checks `dcp_notch_twins(&old_cs->mode, &new_cs->mode, dcp->notch_rows)` and `dcp_notch_mode_known(dcp, &new_cs->mode)`. When matched, it clears `new_cs->mode_changed = false` — **no CRTC disable, no display firmware modeset, no blanking, no flicker**.
- **Hardware black scanout:** `dcp_notch_offset()` sets `dst_y = notch_rows` (`74` on 14" M4) whenever `mode->vdisplay == panel_rows - notch_rows`. The DCP scans out starting at row 74, leaving rows `0..73` completely black/off.
- **Touchscreen remapping:** Every frame flip calls `dcp_notch_scanned_out(dcp, dst_y)`, automatically remapping touch input if present.
- **World-readable hardware geometry:** `/sys/class/drm/card1-eDP-1/cutout_geometry` (`-r--r--r--`) exposes 9 space-separated unsigned integers:
  ```text
  panel_width panel_height x y width height top_radius bottom_radius notch_rows
  # Example on 14" M4 MacBook Pro:
  3024 1964 1328 0 368 63 0 20 74
  ```
  Field 9 (`74`) is the exact `dcp->notch_rows`.

### 2.2 Why the Two Obvious Naive Approaches Fail (Do Not Use Them)

1. **Writing `hidden` to `/sys/class/drm/card*-eDP-*/notch` fails to resize Hyprland live:**
   - Writing that sysfs file requires root AND emits `drm_kms_helper_hotplug_event()`.
   - However, in Aquamarine `0.16.0` (`src/backend/drm/DRM.cpp`, `CDRMBackend::recheckOutputs()` and `SDRMConnector::connect()`), an already-connected connector with non-empty `output->modes` is skipped (`"Not connecting connector eDP-1 because it's already connected"`). Aquamarine never refreshes `output->modes` on a mode-list-only hotplug event.
2. **Passing a Hyprland `modeline` string via `hyprctl keyword monitor` fails with `-EINVAL`:**
   - In Hyprland `0.57.2` (`src/config/shared/monitor/Parser.cpp`, line 50):
     ```cpp
     ASSIGN_OR_FAIL(mode.clock, float); // assigns float 804.560 into uint32_t -> 804!
     mode.clock *= 1000;                // becomes 804000 != 804560!
     ```
   - `iomfb.c`'s `dcp_notch_mode_known()` requires exact `clock` equality (`804560 == 804560`). Any panel whose pixel clock in kHz is not a multiple of 1000 gets rejected by the kernel. Likewise, CVT-generated modes for `3024×1890@120` have wrong clock and porches and are rejected.
3. **Software overlays / `addreserved` cannot fix true fullscreen:**
   - Hyprland true fullscreen (`fullscreen` mode 2) ignores reserved areas and layer-shell exclusive zones; a black overlay would cover the app's header instead of moving the app below the notch.

### 2.3 The Clean Solution: Exact Twin-Mode Injection Inside Hyprland

In Aquamarine `0.16.0` (`DRM.cpp` line 2810):

```cpp
if (MODE->modeInfo.has_value())
    data.modeInfo = *MODE->modeInfo;
else
    data.calculateMode(connector);
```

And in Hyprland `0.57.2` (`CMonitor` has public `SP<Aquamarine::IOutput> m_output`, `Config::CMonitorRule m_activeMonitorRule`, and `applyMonitorRule(...)`):

A tiny (~250–350 line) Hyprland C++ plugin (`omarchy-notch-hypr.so`) running inside Hyprland:
1. Reads the built-in panel's real `SOutputMode` (which already carries `modeInfo` with exact `uint32_t clock = 804560`, exact h/v sync timings, and flags).
2. Reads `notch_rows` dynamically from sysfs `cutout_geometry` (with device-tree fallback).
3. Clones the native full `SOutputMode`, applies `dcp_notch_free_mode` (`vdisplay -= notch_rows`, `vsync_start -= notch_rows`, `preferred = false`), and appends it to `monitor->m_output->modes`.
4. Switches between full and notch-free modes on demand via `monitor->applyMonitorRule(...)`, preserving every monitor attribute (`bitdepth=10`, `cm=hdr`, `vrr`, `transform`, `offset`, `sdr*`, `scale`), then runs Hyprland's standard post-rule refresh (`ensureVRR`, `updateSurfaceScaleTransformDetails`, `State::monitorLayoutController()->arrange()`).

### 2.4 Why Omarchy's Top Bar Adapts Automatically

In `/usr/share/omarchy/shell/plugins/bar/BarModel.js` and `Bar.qml`:
- `BarModel.cutoutTop(...)` matches the screen against `/usr/share/omarchy-platform/display-cutouts.json` by connector prefix AND physical dimensions (`Math.abs(width - panel.width) <= 4 && Math.abs(height - panel.height) <= 4`).
- In **Full** mode (`3024×1964`), `cutoutTop` returns `32` logical px: `Bar.qml` raises the top bar height to `notchFloor` and moves center widgets beside right (`centerBesideRight = true`).
- In **Notch-Free** mode (`3024×1890`), `height` (`1890`) does not match `1964`: `cutoutTop` reactively returns `0`! `Bar.qml` automatically shrinks the bar to normal `barSize` and re-centers the clock below the blacked-out notch strip — with **zero modifications to `omarchy.bar`**.

---

## 3. Architecture & Repository Layout

Everything lives in one self-contained git repository (`~/Projects/omarchy-notch`), structured so the repo root is directly installable as an Omarchy shell plugin (`manifest.json` at root) while also housing the Hyprland C++ plugin source, CLI, installer, and tests:

```text
omarchy-notch/
├── manifest.json                 # Omarchy shell plugin manifest (id: ironsidexxvi.notch)
├── Service.qml                   # Headless service: IPC, reactive Hyprland state, OSD, ABI health
├── BarWidget.qml                 # Optional bar/tray toggle widget + PopupCard
├── PlainText.qml                 # Text.PlainText helper (UI safety)
├── Model.js                      # Pure JS model (state formatting, icons, markup neutralization)
├── i18n/
│   └── en.json                   # Translation catalog (CLDR-compliant)
├── hypr-plugin/
│   ├── CMakeLists.txt            # Builds omarchy-notch-hypr.so + unit test binary
│   ├── src/
│   │   ├── notch_math.hpp        # Pure header: cutout_geometry parser, twin-mode math, clean scale
│   │   └── main.cpp              # Hyprland 0.57.2 plugin entrypoint, dispatchers, hyprctl, Lua, EventBus
│   └── tests/
│       └── test_notch_math.cpp   # Standalone C++ unit tests (CTest, no Hyprland runtime required)
├── bin/
│   └── omarchy-notch             # User CLI (toggle, hide, show, status, rebuild, doctor, install, uninstall)
├── hypr/
│   └── notch.lua                 # Hyprland Lua loader snippet (ABI-aware auto-check + plugin load)
├── tools/
│   ├── build-hypr-plugin.sh      # Builds omarchy-notch-hypr.so and writes ABI metadata stamp
│   ├── install.sh                # End-to-end user installer (build, copy shell plugin, wire Hyprland/CLI)
│   └── uninstall.sh              # Clean uninstaller
├── tests/
│   ├── model.test.js             # Node unit tests for Model.js (including markup-safety regressions)
│   └── cli.test.sh               # CLI contract & mock-hyprctl tests
├── AGENTS.md
├── SPEC.md
├── README.md
├── LICENSE
└── .gitignore
```

### Runtime Install Paths (All User-Owned, Zero System Modification)

| Component | Installed Location |
|-----------|--------------------|
| Compiled Hyprland plugin | `~/.local/share/omarchy-notch/omarchy-notch-hypr.so` |
| Built ABI stamp | `~/.local/share/omarchy-notch/abi.txt` |
| Runtime state (optional persistence / last state) | `~/.local/state/omarchy-notch/state.json` |
| CLI binary (symlink or copy) | `~/.local/bin/omarchy-notch` |
| Hyprland loader module | `~/.config/hypr/notch.lua` (required from `~/.config/hypr/hyprland.lua`) |
| Omarchy shell plugin | `~/.config/omarchy/plugins/ironsidexxvi.notch/` (copied, never symlinked) |

---

## 4. Detailed Component Specifications

### 4.1 Hyprland C++ Plugin (`hypr-plugin/`)

#### 4.1.1 Build Requirements

- Standard C++23 (`CMAKE_CXX_STANDARD 23`), built with `cmake` + `g++` against system packages:
  - `pkg-config hyprland` (0.57.2+)
  - `pkg-config aquamarine` (0.16.0+)
  - `pkg-config libdrm`
- Output shared library: `omarchy-notch-hypr.so` (with `PREFIX ""`).
- Must define `APICALL EXPORT std::string PLUGIN_API_VERSION()` returning `HYPRLAND_API_VERSION`.
- Must validate `HyprlandAPI::getHyprlandVersion(handle).hash == std::string(GIT_COMMIT_HASH)` on load, returning an informative error string on ABI mismatch instead of crashing.

#### 4.1.2 Pure Core Logic (`src/notch_math.hpp`)

Keep all non-Hyprland math and parsing in a standalone header with zero Hyprland includes so CTest can test it thoroughly offline:

1. **`parseCutoutGeometry(std::string_view line)`**:
   - Parses the 9 unsigned integers from `/sys/class/drm/card*-<connector>/cutout_geometry`:
     `panel_width panel_height x y width height top_radius bottom_radius notch_rows`.
   - Validates `panel_width > 0`, `panel_height > 0`, `notch_rows > 0`, `notch_rows < panel_height`.
   - Returns `std::optional<CutoutGeometry>`.
2. **`detectNotchRows(connectorName, sysRoot = "/sys", procRoot = "/proc", cutoutsJsonPath = "/usr/share/omarchy-platform/display-cutouts.json", fullWidth, fullHeight)`**:
   - **Priority 1:** Glob `<sysRoot>/class/drm/card*-<connectorName>/cutout_geometry` -> use field 9 (`notch_rows`).
   - **Priority 2:** Read `<procRoot>/device-tree/aliases/dcp` (NUL-trimmed) -> `<procRoot>/device-tree<alias>/apple,notch-height`, or first `<procRoot>/device-tree/soc/dcp*/apple,notch-height` (4-byte big-endian `uint32_t`).
   - **Priority 3 (informational fallback only when kernel notch is absent):** Do **not** inject fake DRM twin modes if the kernel doesn't expose `/sys/class/drm/card*-<connectorName>/notch` or `apple,notch-height` — fail cleanly with reason `"unsupported_kernel_or_panel"` so we never submit invalid DRM timings to a non-Apple display!
3. **`makeNotchFreeTwin(const drmModeModeInfo& fullMode, uint32_t notchRows)`**:
   - Guards: `notchRows > 0`, `fullMode.vdisplay > notchRows`, `fullMode.vsync_start >= fullMode.vdisplay`.
   - Copies `fullMode` verbatim:
     - `twin.vdisplay = fullMode.vdisplay - notchRows`
     - `twin.vsync_start = fullMode.vsync_start - notchRows`
     - `twin.type &= ~DRM_MODE_TYPE_PREFERRED`
     - Updates `twin.name` to `"{hdisplay}x{vdisplay}"` (NUL-terminated).
   - Preserves `clock`, `hdisplay`, `hsync_start`, `hsync_end`, `htotal`, `hskew`, `vsync_end`, `vtotal`, `vscan`, `vrefresh`, `flags` bit-for-bit.
4. **`isNotchTwinOf(const drmModeModeInfo& fullMode, const drmModeModeInfo& candidate, uint32_t notchRows)`**:
   - Exact mirror of kernel `dcp_notch_twin_of()`. Used to avoid duplicate mode injection and to accurately detect whether the monitor is currently in `hidden` (notch-free) or `shown` (full) state!
5. **`computeCleanScale(float requestedScale, int width, int height)`**:
   - Mirrors Hyprland `Monitor.cpp` (`searchScale = round(scale * 120)`, finding exact `k / 120` divisor where `width / scale` and `height / scale` are integers) so we pass a valid scale directly and avoid Hyprland's red auto-scale warning toast on fractional scales (e.g., `1.6` on `3024×1964` -> clean scale on `3024×1890`).

#### 4.1.3 Monitor Discovery & Twin Injection (`src/main.cpp`)

For every connected monitor (`g_pCompositor->m_monitors` at plugin init, and on `Event::bus()->m_events.monitor.newMon` & `monitor.added`):

1. Ignore monitors without `m_output` or whose `m_output->getBackend()->type() != Aquamarine::AQ_BACKEND_DRM` or whose name does not start with `eDP-`.
2. Verify `/sys/class/drm/card*-<m_name>/notch` exists (confirming Linux 7.3+ `appledrm` runtime notch support) and resolve `notchRows` via `detectNotchRows(...)`.
3. Locate the full-panel native mode(s) in `m_output->modes` that have `mode->modeInfo.has_value()` and `modeInfo->vdisplay == fullHeight` (or `preferred == true` and `vdisplay > notchRows`).
4. For each full-panel timing, check if a matching twin (`isNotchTwinOf`) already exists in `m_output->modes`. If not:
   - Allocate `auto twin = makeShared<Aquamarine::SOutputMode>();`
   - `twin->pixelSize = {static_cast<double>(twinInfo.hdisplay), static_cast<double>(twinInfo.vdisplay)};`
   - `twin->refreshRate = fullMode->refreshRate;`
   - `twin->preferred = false;`
   - `twin->modeInfo = twinInfo;`
   - `m_output->modes.emplace_back(twin);`
5. Store per-monitor plugin tracking state in an in-memory map keyed by monitor name:
   ```cpp
   struct NotchMonitorState {
       std::string name;
       uint32_t    notchRows = 0;
       int         fullWidth = 0;
       int         fullHeight = 0;
       float       fullRefreshHz = 0.0f;
       bool        desiredHidden = false;
       std::optional<float> savedFullScale; // restored when returning to full mode
   };
   ```

#### 4.1.4 Mode Switching Flow (`setNotchHidden(monitor, bool hide)`)

When switching a tracked monitor to `hide == true` (notch-free) or `hide == false` (full):

1. Ensure the twin mode is present in `monitor->m_output->modes` (re-inject if missing).
2. Determine target dimensions:
   - `hide == true`: `targetW = fullWidth`, `targetH = fullHeight - notchRows`.
   - `hide == false`: `targetW = fullWidth`, `targetH = fullHeight`.
3. If the monitor is already running at `(targetW, targetH)`, update `desiredHidden = hide` and return success (idempotent no-op).
4. Clone the monitor's current rule so **all** color/HDR/VRR/transform/position settings are preserved:
   ```cpp
   Config::CMonitorRule rule = monitor->m_activeMonitorRule;
   rule.m_name        = monitor->m_name;
   rule.m_resolution  = Vector2D(targetW, targetH);
   rule.m_refreshRate = state.fullRefreshHz;
   rule.m_drmMode     = {}; // use our injected SOutputMode from m_output->modes
   ```
5. Handle scale losslessly:
   - When transitioning `full -> hidden`: save `state.savedFullScale = monitor->m_scale`. Compute `cleanScale = computeCleanScale(monitor->m_scale, targetW, targetH)` and set `rule.m_scale = cleanScale`.
   - When transitioning `hidden -> full`: if `state.savedFullScale.has_value()`, restore `rule.m_scale = *state.savedFullScale` (unless the user manually changed scale while hidden, detected by comparing `monitor->m_scale` against the last applied hidden scale), then clear `savedFullScale`.
6. Apply the rule and perform Hyprland's post-rule refresh sequence (matching `MonitorRuleManager.cpp`):
   ```cpp
   if (!monitor->applyMonitorRule(std::move(rule)))
       return error("applyMonitorRule failed");

   Config::monitorRuleMgr()->ensureVRR(monitor);
   for (auto const& w : Desktop::windowState()->windows())
       w->updateSurfaceScaleTransformDetails();
   State::monitorLayoutController()->arrange();
   State::monitorLayoutController()->checkOverlapsAndNotify();
   ```
   Also trigger monitor layout recalculation / damage so any **currently fullscreen window** immediately re-configures to the new logical height (e.g., `1512×945` ↔ `1512×982`) on the very next frame.
7. Update `state.desiredHidden = hide`.
8. Emit a custom Hyprland event (optional, or rely on `modeChanged` / `hyprctl` query) so listeners stay synchronized.

#### 4.1.5 EventBus Lifecycle Hooks

Register via `Event::bus()->m_events` (keeping the returned listener pointers alive until `PLUGIN_EXIT`):

- **`monitor.newMon` / `monitor.added`**: Inspect newly added/reconnected `eDP-*` monitors, inject twin mode, and if `desiredHidden == true`, re-apply notch-free mode (deferred via `g_pEventLoopManager->doLater(...)` so Hyprland finishes initial `onConnect` first).
- **`monitor.destroyMon`**: Clean up stale per-monitor pointers (keep `desiredHidden` preference if monitor reappears on resume).
- **`config.reloaded`**: After `hyprctl reload`, Hyprland reapplies `monitors.lua` (`mode = "preferred"`, i.e., full panel). If `state.desiredHidden == true`, schedule a `doLater` callback to re-apply notch-free mode so **`hyprctl reload` never unexpectedly drops out of notch-free mode**!
- **`PLUGIN_EXIT`**: Cleanly unregister dispatchers, hyprctl commands, Lua callbacks, and EventBus listeners. (Do not leave dangling pointers in `m_output->modes`; if desired, revert to full mode or leave the mode intact — leaving the current mode intact during a live reload/rebuild avoids jarring screen jumps.)

#### 4.1.6 Interfaces Exposed by the Hyprland Plugin

1. **Hyprctl command (`HyprlandAPI::registerHyprCtlCommand`)**: `notch`
   - `hyprctl notch toggle [MONITOR]`
   - `hyprctl notch hide [MONITOR]`
   - `hyprctl notch show [MONITOR]`
   - `hyprctl notch status [MONITOR]`
   - `hyprctl -j notch status [MONITOR]` (JSON output when `eHyprCtlOutputFormat::FORMAT_JSON` is requested):
     ```json
     {
       "supported": true,
       "monitor": "eDP-1",
       "state": "hidden",
       "notchHidden": true,
       "notchRows": 74,
       "fullMode": { "width": 3024, "height": 1964, "refreshRate": 120.0 },
       "notchFreeMode": { "width": 3024, "height": 1890, "refreshRate": 120.0 },
       "activeMode": { "width": 3024, "height": 1890, "refreshRate": 120.0 },
       "logicalSize": { "width": 1512, "height": 945 },
       "scale": 2.0,
       "bitdepth": 10,
       "colorManagement": "hdr"
     }
     ```
     When no notched Apple panel is present, return `{"supported": false, "reason": "no_notched_apple_panel", "notchHidden": false}`.
2. **Dispatcher (`HyprlandAPI::addDispatcherV2`)**: `notch`
   - `hyprctl dispatch notch toggle`
   - `hyprctl dispatch notch hide`
   - `hyprctl dispatch notch show`
   - Optional second arg: monitor name (e.g., `toggle eDP-1`), defaults to the first tracked notched built-in panel.
3. **Lua API (`HyprlandAPI::addLuaFunction`, namespace `"notch"`)**:
   - `hl.plugin.notch.toggle()`
   - `hl.plugin.notch.hide()`
   - `hl.plugin.notch.show()`
   - `hl.plugin.notch.status()` -> `"hidden"` | `"shown"` | `"unsupported"`

---

### 4.2 Omarchy Shell Plugin (`ironsidexxvi.notch`)

Lives at the repo root (`manifest.json`, `Service.qml`, `BarWidget.qml`, `PlainText.qml`, `Model.js`, `i18n/en.json`), strictly following the `omarchy-make-plugin` skill.

#### 4.2.1 `manifest.json`

```json
{
  "schemaVersion": 1,
  "id": "ironsidexxvi.notch",
  "name": "Display Notch",
  "version": "1.0.0",
  "author": "IronsideXXVI",
  "description": "Toggle Apple Silicon hardware notch-free display mode on demand",
  "kinds": ["service", "bar-widget"],
  "entryPoints": {
    "service": "Service.qml",
    "barWidget": "BarWidget.qml"
  },
  "barWidget": {
    "displayName": "Display Notch",
    "description": "Toggle hardware notch-free screen sizing on Apple Silicon MacBooks",
    "category": "System",
    "allowMultiple": false,
    "defaultSection": "right",
    "defaults": {
      "showOsd": true,
      "hideWhenUnsupported": true
    },
    "schema": [
      { "key": "showOsd", "type": "boolean", "label": "Show OSD feedback on toggle" },
      { "key": "hideWhenUnsupported", "type": "boolean", "label": "Hide widget when no notched display is present" }
    ]
  }
}
```

#### 4.2.2 `Service.qml` (Headless Background Service)

- Registered as a singleton service inside `omarchy-shell` (zero bar clutter if user enables the service without putting the widget on the bar).
- **Reactive, zero-polling state sync:**
  - Queries `hyprctl -j notch status` once on startup, then re-queries **only** on reactive Hyprland monitor/geometry change signals (watching `Quickshell.screens` / `Hyprland.monitors` dimensions) or after an IPC action. Never runs a periodic polling timer.
- **IPC target (`ShellIpc { target: "ironsidexxvi.notch" }`)**:
  - `toggle()` -> runs toggle, returns `"hidden"` / `"shown"` / error
  - `hide()` -> switches to notch-free mode
  - `show()` -> switches to full mode
  - `status()` -> returns JSON status string
  - `ping()` -> `"ok"`
- **Native Omarchy OSD Feedback:**
  - When `notchHidden` transitions (and `showOsd` is true), fires a crisp native Omarchy OSD pill via `omarchy-shell -q osd show '<json>'` (e.g., `"Notch hidden · 16:10"` vs `"Full display"`). No progress bar (`hasProgress: false`), short duration (~1000ms), localized via `i18n/en.json`.
- **ABI Drift Detection:**
  - If `hyprctl -j notch status` fails because `omarchy-notch-hypr.so` is not loaded (e.g., right after a Hyprland package upgrade), `Service.qml` records `pluginLoaded: false` and can send a single non-spammy desktop notification prompting `omarchy-notch rebuild`.

#### 4.2.3 `BarWidget.qml` (Optional Bar / Tray Widget)

- Extends `BarWidget`, uses `WidgetButton` + `PopupCard` (`qs.Ui`) and `Commons.Color` (`import qs.Commons as Commons`).
- **Auto-hide when unsupported:** When `hideWhenUnsupported` is true and no notched display is detected, collapses cleanly (`visible: false`, `implicitWidth: 0`).
- **Visual states:**
  - Uses Material Design Nerd Font (`md-*`) glyphs verified via `omarchy agent look plugin .`:
    - **Full panel (notch shown):** subtle monitor/fullscreen-style glyph, normal bar ink color (`active: false`).
    - **Notch-free (notch hidden):** distinct cropped/16:10 monitor glyph, highlighted state (`active: true` or accent styling) so the user can tell at a glance that notch-free mode is active.
- **Interactions:**
  - **Left click:** Instant toggle (`full` ↔ `notch-free`).
  - **Right click:** Opens `PopupCard` showing:
    - Current mode badge (`Notch-free (16:10)` vs `Full panel`)
    - Physical & logical resolution (`3024×1890` / `1512×945` vs `3024×1964` / `1512×982`)
    - Notch band status (`74 px hardware off` vs `Active`)
    - Color & refresh summary (`120 Hz · 10-bit HDR`)
    - Quick action buttons: **Toggle Mode**, and (if ABI mismatch detected) **Rebuild Plugin**.
- **UI Safety & Motion:**
  - All plugin text uses `PlainText.qml` (`Text.PlainText`).
  - All dynamic strings passed to shared components (tooltips, OSD, notifications) are sanitized through `Model.sanitizePlainText(...)` with unit tests for markup-shaped payloads (`<img src=...>`, `<b>`, etc.).
  - Every animation duration uses `Style.duration(ms)` and `Style.easeOut` / `Easing.OutCubic`.
  - All user-visible strings live in `i18n/en.json` and read via `Commons.Translations`; numbers formatted with `Commons.I18n.formatNumber(...)`.

---

### 4.3 CLI (`bin/omarchy-notch`) & Installer (`tools/`)

#### 4.3.1 CLI Interface (`bin/omarchy-notch`)

Pure Bash (with `jq` for JSON), fast (<20ms execution), zero root required for normal commands:

| Command | Behavior |
|---------|----------|
| `omarchy-notch toggle [MONITOR]` | Toggles between full and notch-free mode. Prints new state (`hidden` or `shown`). |
| `omarchy-notch hide [MONITOR]` | Enables notch-free mode (screen resized flush below notch, notch pixels off). Aliases: `crop`, `notch-free`. |
| `omarchy-notch show [MONITOR]` | Restores full panel mode (includes notch area). Alias: `full`. |
| `omarchy-notch status [--json] [MONITOR]` | Displays current notch state, monitor name, physical/logical geometry, notch rows, refresh rate, and color mode. |
| `omarchy-notch rebuild` | Rebuilds `omarchy-notch-hypr.so` against installed Hyprland headers, writes `abi.txt`, unloads old plugin if loaded, loads new `.so`, verifies `hyprctl -j notch status`. |
| `omarchy-notch doctor` | Runs full diagnostic check: Apple Silicon check, kernel `cutout_geometry` & `notch` sysfs presence, `libdrm` timing read, Hyprland version vs `abi.txt`, loaded plugin check, `omarchy-shell` plugin validation. |
| `omarchy-notch install [--bar] [--keybind]` | Runs `tools/install.sh` to build, install CLI + Hyprland loader + Omarchy shell plugin, optionally place widget on bar / add keybinding. |
| `omarchy-notch uninstall` | Runs `tools/uninstall.sh` cleanly removing installed files and unloading plugin. |

**Exit Codes:**
- `0`: Success
- `1`: Runtime/IPC error (e.g., Hyprland not running, plugin not loaded)
- `2`: Invalid usage / unknown command
- `3`: Unsupported hardware/kernel (no notched Apple panel detected)

#### 4.3.2 Hyprland Loader (`hypr/notch.lua`)

Installed to `~/.config/hypr/notch.lua` and loaded from `~/.config/hypr/hyprland.lua` via `require("hypr.notch")`:

1. Checks `~/.local/share/omarchy-notch/omarchy-notch-hypr.so` exists.
2. Compares `~/.local/share/omarchy-notch/abi.txt` against `hyprctl version -j` (`commit` / `versionTag`) — or simply checks before calling `hl.plugin.load(...)`.
3. If ABI matches, calls `hl.plugin.load(so_path)`.
4. If ABI drifted after a Hyprland upgrade, skips loading the stale `.so` (preventing Hyprland error banners) and optionally triggers an async background `omarchy-notch rebuild` so it self-heals within ~2 seconds of login!

#### 4.3.3 Keybinding & Omarchy Menu Integration

- **Suggested keybinding** (verified free against all Omarchy stock bindings and user `bindings.lua`):
  ```lua
  o.bind("SUPER + ALT + N", "Toggle display notch", "omarchy-notch toggle")
  ```
  *(Or once `hl.plugin.notch` is loaded, can even bind directly to `hl.plugin.notch.toggle` for zero subprocess overhead while `Service.qml` reactively shows the OSD!)*
- **Optional Omarchy Command Menu entry** (`~/.config/omarchy/extensions/omarchy-menu.jsonc` snippet documented in README/installer):
  Allows toggling from `Super+Space` -> **Toggle → Display notch** with live `checked:` status from `omarchy-notch status`.

---

## 5. Edge Cases & Design Invariants

| Edge Case | Required Behavior |
|-----------|-------------------|
| **Already-fullscreen window when toggling** | Window immediately resizes from `1512×982` → `1512×945` (or back) without exiting fullscreen. Must work cleanly with `~/.config/hypr/tiled-fullscreen.lua` (`sync_fullscreen = false` + `o.toggle_system_fullscreen`). |
| **Tiled & floating workspaces** | Workspaces, gaps, borders, dock, and `omarchy.bar` all reflow immediately to `1512×945` (logical). |
| **Omarchy top bar (`omarchy.bar`)** | Automatically drops `notchFloor` and sets `centerBesideRight = false` (re-centering clock) in notch-free mode; restores both in full mode. |
| **10-bit XDR (`bitdepth=10`, `cm=hdr`) & ProMotion VRR** | Cloned `m_activeMonitorRule` + `ensureVRR(monitor)` preserves `XRGB2101010`, `colorManagementPreset: hdr`, and VRR without reverting to 8-bit sRGB. |
| **Fractional scale (e.g., `1.6`)** | `computeCleanScale` selects the nearest valid `k/120` scale for the notch-free mode without triggering Hyprland's red warning toast, and restores the exact saved scale when returning to full mode. |
| **`hyprctl reload`** | `Event::bus()->m_events.config.reloaded` re-applies notch-free mode if `desiredHidden == true`, so config reloads never silently kick the user back to full mode. |
| **Multi-monitor setups** | Only the notched built-in `eDP-*` panel is modified. External displays keep their modes/scales/HDR untouched; `State::monitorLayoutController()->arrange()` re-settles adjacent monitor coordinates cleanly. |
| **Suspend / resume & lid close (clamshell)** | `monitor.added` / `monitor.newMon` re-injects the twin mode and restores `desiredHidden` on wake/open. |
| **Screenshots & screen recording** | `omarchy capture screenshot` and `omarchy screenrecord` capture the clean `3024×1890` frame with no notch cutout or black bar artifacts. |
| **Cursor bounds & touch input** | Pointer cannot enter the dead notch strip (`y < 0` clamped by Hyprland output height). Touch input remaps automatically via kernel `dcp_notch_scanned_out`. |
| **Hyprland package upgrade (ABI bump)** | `notch.lua` detects mismatch via `abi.txt` and refuses to load stale `.so`; `omarchy-notch rebuild` compiles and loads the updated `.so` in ~2s. |
| **Non-Apple or older kernel (<7.3)** | No twin mode is injected; `hyprctl -j notch status` returns `{"supported": false, ...}`; `BarWidget.qml` hides itself; CLI exits `3` with a clear explanation. |
| **Upstream Hyprland `Parser.cpp` fix (future-proofing)** | If upstream Hyprland fixes `Parser.cpp` line 50 to parse `float clockMhz` before multiplying by `1000` (fixing kHz truncation), `bin/omarchy-notch` can optionally add a pure-IPC fallback backend without changing any CLI or shell plugin contracts. |

---

## 6. Implementation Milestones

Build and verify sequentially — each milestone should be green before starting the next:

### Milestone 1: C++ Core Math & Hyprland Plugin (`hypr-plugin/`)
- Implement `hypr-plugin/src/notch_math.hpp` + `hypr-plugin/tests/test_notch_math.cpp`.
- Verify unit tests cover:
  - `cutout_geometry` parsing (valid 14" M4, 16" Pro, 13"/15" Air, malformed inputs, out-of-range `notch_rows`).
  - `makeNotchFreeTwin` exact timing invariants (`clock`, `h*`, `vsync_end`, `vtotal`, `flags` untouched; `vdisplay` and `vsync_start` decremented by `notch_rows`).
  - `isNotchTwinOf` positive & negative cases (off-by-1 kHz clock must return `false`).
  - `computeCleanScale` for `1.0`, `1.5`, `1.6`, `2.0`, `2.5` on `3024×1964` and `3024×1890`.
- Implement `hypr-plugin/src/main.cpp` and `hypr-plugin/CMakeLists.txt`.
- Build `omarchy-notch-hypr.so`, load live with `hyprctl plugin load`, and verify:
  - `hyprctl monitors` shows BOTH `3024x1964@120.00Hz` and `3024x1890@120.00Hz`.
  - `hyprctl -j notch status` returns valid JSON.
  - `hyprctl notch hide` -> instant zero-flicker transition to `3024x1890@120.00Hz`, `XRGB2101010`, `cm=hdr`, `scale=2`, notch rows physically pitch black.
  - `hyprctl notch show` -> instant zero-flicker return to `3024x1964@120.00Hz`.
  - `hyprctl reload` while hidden keeps notch-free mode active.

### Milestone 2: CLI, Builder & Hyprland Loader (`bin/`, `hypr/`, `tools/`)
- Implement `tools/build-hypr-plugin.sh`, `bin/omarchy-notch`, `hypr/notch.lua`, `tools/install.sh`, `tools/uninstall.sh`.
- Add `tests/cli.test.sh` testing argument parsing, aliases (`hide`/`crop`/`notch-free`, `show`/`full`), exit codes, and JSON output with a mocked `hyprctl`.
- Verify `omarchy-notch doctor`, `omarchy-notch status --json`, `omarchy-notch toggle`, and `omarchy-notch rebuild` end-to-end.

### Milestone 3: Omarchy Shell Plugin (`manifest.json`, `Service.qml`, `BarWidget.qml`, `Model.js`, `i18n/en.json`)
- Implement `Model.js` + `tests/model.test.js` (including markup-sanitization regression tests).
- Implement `PlainText.qml`, `i18n/en.json`, `Service.qml`, `BarWidget.qml`, and `manifest.json`.
- Validate with:
  - `node --test tests/model.test.js`
  - `omarchy plugin validate .`
  - `omarchy agent look plugin .` (full state)
  - `omarchy agent look plugin . --set notchHidden=true` (notch-free state)
  - Visually inspect rendered screenshots and fix any alignment/icon/theme issues.

### Milestone 4: End-to-End Live Verification
- Install cleanly via `tools/install.sh` (non-symlinked copy in `~/.config/omarchy/plugins/ironsidexxvi.notch/`).
- Verify all acceptance criteria in Section 7 on the live MacBook Pro.

---

## 7. Acceptance Criteria & Verification Checklist

- [ ] `ctest --test-dir hypr-plugin/build --output-on-failure` passes 100%.
- [ ] `node --test tests/*.test.js` and `bash tests/cli.test.sh` pass 100%.
- [ ] `omarchy plugin validate .` passes with zero errors or warnings.
- [ ] `omarchy agent look plugin .` (both `notchHidden=false` and `notchHidden=true`) renders cleanly with zero QML warnings/errors.
- [ ] `omarchy-notch hide` switches `eDP-1` to `3024×1890@120Hz` instantaneously with zero screen blanking, zero root prompts, `currentFormat: XRGB2101010`, `colorManagementPreset: hdr`, and hardware-off pitch-black notch strip.
- [ ] A true fullscreen app (`Super+F`) starts flush below the notch with zero header/toolbar clipped behind the camera housing, and updates live if toggled while already fullscreen.
- [ ] `omarchy.bar` automatically shrinks from notch-floor height to standard height and re-centers the clock in notch-free mode, then restores notch-floor + right-shifted center in full mode.
- [ ] `omarchy-notch show` restores `3024×1964@120Hz` cleanly with original scale and settings intact.
- [ ] `hyprctl reload && hyprctl configerrors` produces zero errors and preserves notch-free state when active.
- [ ] `omarchy-notch doctor` reports healthy status across kernel, Hyprland ABI, loaded plugin, and shell plugin.

---

## 8. Phase 2 Stretch Ideas (Out of Scope for Initial MVP)

Keep the MVP razor-focused on instant manual toggling. Once solid, consider as separate follow-up PRs:

1. **Per-app fullscreen rules:** Optional config list (e.g., auto-hide notch when specific window classes like `google-chrome` or `code` enter true fullscreen, keep full panel for `mpv` / games, always yielding to manual toggle).
2. **Session persistence:** Optional config flag to remember last notch state across reboots via `~/.local/state/omarchy-notch/state.json`.
3. **Upstream Hyprland PR:** Submit a 3-line fix to Hyprland's `Parser.cpp` (`float clockMhz; ASSIGN_OR_FAIL(clockMhz, float); mode.clock = std::lround(clockMhz * 1000.0f);`) so future Hyprland versions can also support exact kHz modelines natively.
