#include "notch_math.hpp"

#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/state/MonitorState.hpp>
#include <hyprland/src/state/MonitorLayoutController.hpp>
#include <hyprland/src/config/shared/monitor/MonitorRuleManager.hpp>
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/layout/LayoutManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/helpers/CMType.hpp>

#include <aquamarine/backend/Backend.hpp>
#include <aquamarine/output/Output.hpp>
#include <drm_fourcc.h>

extern "C" {
#include <lua.h>
}

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace OmarchyNotch;

namespace {

HANDLE g_handle = nullptr;

struct NotchMonitorState {
    std::string          name;
    uint32_t             notchRows      = 0;
    int                  fullWidth      = 0;
    int                  fullHeight     = 0;
    float                fullRefreshHz  = 60.0f;
    drmModeModeInfo      fullModeInfo   = {};
    bool                 hasFullMode    = false;
    bool                 desiredHidden  = false; // Sticky user setting: hide notch whenever in true fullscreen
    std::optional<float> savedFullScale;
    std::optional<float> lastHiddenScale;
    std::string          detectionSource;
};

std::map<std::string, NotchMonitorState> g_trackedMonitors;
std::vector<CHyprSignalListener>         g_listeners;
SP<IPC::Socket1::SCommand>               g_hyprctlCmd;
std::filesystem::path                    g_stateFilePath;
bool                                     g_persistedEnabled = false;
bool                                     g_applyingRule     = false;
bool                                     g_reconcileQueued  = false;

std::string jsonEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20)
                    out += std::format("\\u{:04x}", static_cast<unsigned>(c));
                else
                    out.push_back(static_cast<char>(c));
                break;
        }
    }
    return out;
}

std::vector<std::string> splitWhitespace(std::string_view input) {
    std::vector<std::string> tokens;
    size_t pos = 0;
    while (pos < input.size()) {
        while (pos < input.size() && std::isspace(static_cast<unsigned char>(input[pos])))
            ++pos;
        if (pos >= input.size())
            break;
        size_t start = pos;
        while (pos < input.size() && !std::isspace(static_cast<unsigned char>(input[pos])))
            ++pos;
        tokens.emplace_back(input.substr(start, pos - start));
    }
    return tokens;
}

int bitdepthForMonitor(const PHLMONITOR& monitor) {
    if (!monitor)
        return 8;
    switch (monitor->m_drmFormat) {
        case DRM_FORMAT_XRGB2101010:
        case DRM_FORMAT_ARGB2101010:
        case DRM_FORMAT_XBGR2101010:
        case DRM_FORMAT_ABGR2101010:
            return 10;
        default:
            return monitor->m_enabled10bit ? 10 : 8;
    }
}

bool isEligibleInternalDrmMonitor(const PHLMONITOR& monitor) {
    if (!monitor || !monitor->m_output)
        return false;
    if (monitor->m_name.rfind("eDP-", 0) != 0)
        return false;
    auto backend = monitor->m_output->getBackend();
    if (!backend || backend->type() != Aquamarine::AQ_BACKEND_DRM)
        return false;
    return true;
}

PHLMONITOR findLiveMonitorByName(const std::string& name) {
    if (!State::monitorState())
        return nullptr;
    for (const auto& m : State::monitorState()->monitors()) {
        if (m && m->m_name == name)
            return m;
    }
    for (const auto& m : State::monitorState()->allMonitors()) {
        if (m && m->m_name == name)
            return m;
    }
    return nullptr;
}

bool ensureTwinModesForMonitor(const PHLMONITOR& monitor) {
    if (!isEligibleInternalDrmMonitor(monitor))
        return false;

    auto& modes = monitor->m_output->modes;
    if (modes.empty())
        return false;

    uint32_t hintPanelWidth  = 0;
    uint32_t hintPanelHeight = 0;
    for (const auto& mode : modes) {
        if (!mode || !mode->modeInfo.has_value())
            continue;
        if (mode->modeInfo->vdisplay > hintPanelHeight ||
            (mode->modeInfo->vdisplay == hintPanelHeight && mode->preferred)) {
            hintPanelWidth  = mode->modeInfo->hdisplay;
            hintPanelHeight = mode->modeInfo->vdisplay;
        }
    }

    const auto detection = detectNotchRows(
        monitor->m_name,
        "/sys",
        "/proc",
        "/usr/share/omarchy-platform/display-cutouts.json",
        hintPanelWidth,
        hintPanelHeight);
    if (!detection.supported || detection.notchRows == 0)
        return false;

    uint32_t expectedFullHeight = detection.panelHeight > 0 ? detection.panelHeight : hintPanelHeight;

    if (expectedFullHeight <= detection.notchRows)
        return false;

    std::vector<SP<Aquamarine::SOutputMode>> fullModes;
    SP<Aquamarine::SOutputMode>              primaryFullMode;

    for (const auto& mode : modes) {
        if (!mode || !mode->modeInfo.has_value())
            continue;
        if (mode->modeInfo->vdisplay != expectedFullHeight)
            continue;
        fullModes.push_back(mode);
        if (!primaryFullMode || mode->preferred || mode->refreshRate > primaryFullMode->refreshRate)
            primaryFullMode = mode;
    }

    if (!primaryFullMode || !primaryFullMode->modeInfo.has_value())
        return false;

    for (const auto& fullMode : fullModes) {
        const auto twinInfo = makeNotchFreeTwin(*fullMode->modeInfo, detection.notchRows);
        if (!twinInfo.has_value())
            continue;

        bool alreadyPresent = false;
        for (const auto& existing : modes) {
            if (!existing || !existing->modeInfo.has_value())
                continue;
            if (isNotchTwinOf(*fullMode->modeInfo, *existing->modeInfo, detection.notchRows)) {
                alreadyPresent = true;
                break;
            }
        }

        if (!alreadyPresent) {
            auto twin         = makeShared<Aquamarine::SOutputMode>();
            twin->pixelSize   = {static_cast<double>(twinInfo->hdisplay), static_cast<double>(twinInfo->vdisplay)};
            twin->refreshRate = fullMode->refreshRate;
            twin->preferred   = false;
            twin->modeInfo    = *twinInfo;
            modes.emplace_back(std::move(twin));
        }
    }

    const bool isNew      = (g_trackedMonitors.find(monitor->m_name) == g_trackedMonitors.end());
    auto&      state      = g_trackedMonitors[monitor->m_name];
    state.name            = monitor->m_name;
    state.notchRows       = detection.notchRows;
    state.fullWidth       = static_cast<int>(primaryFullMode->modeInfo->hdisplay);
    state.fullHeight      = static_cast<int>(primaryFullMode->modeInfo->vdisplay);
    state.fullRefreshHz   = static_cast<float>(primaryFullMode->refreshRate) / 1000.0f;
    state.fullModeInfo    = *primaryFullMode->modeInfo;
    state.hasFullMode     = true;
    state.detectionSource = detection.source;

    if (isNew)
        state.desiredHidden = g_persistedEnabled;

    return true;
}

void scanAllMonitors() {
    if (!State::monitorState())
        return;
    for (const auto& m : State::monitorState()->monitors())
        ensureTwinModesForMonitor(m);
    for (const auto& m : State::monitorState()->allMonitors())
        ensureTwinModesForMonitor(m);
}

bool isMonitorInFullscreen(const PHLMONITOR& monitor) {
    if (!monitor || !Fullscreen::controller())
        return false;
    return Fullscreen::controller()->hasFullscreen(monitor);
}

bool isCurrentlyHidden(const PHLMONITOR& monitor, const NotchMonitorState& state) {
    if (!monitor || !state.hasFullMode)
        return false;

    if (monitor->m_currentMode && monitor->m_currentMode->modeInfo.has_value()) {
        if (isNotchTwinOf(state.fullModeInfo, *monitor->m_currentMode->modeInfo, state.notchRows))
            return true;
    }

    const int liveH = static_cast<int>(std::lround(monitor->m_pixelSize.y));
    const int twinH = state.fullHeight - static_cast<int>(state.notchRows);
    return liveH == twinH && static_cast<int>(std::lround(monitor->m_pixelSize.x)) == state.fullWidth;
}

struct MonitorTarget {
    PHLMONITOR         monitor;
    NotchMonitorState* state = nullptr;
    std::string        error;
    bool               unsupported = false;
};

MonitorTarget resolveTarget(const std::string& requestedName) {
    scanAllMonitors();

    if (!requestedName.empty()) {
        auto it = g_trackedMonitors.find(requestedName);
        if (it == g_trackedMonitors.end())
            return {.monitor = nullptr, .state = nullptr, .error = "Monitor '" + requestedName + "' does not have a supported Apple notch panel", .unsupported = true};

        auto mon = findLiveMonitorByName(requestedName);
        if (!mon)
            return {.monitor = nullptr, .state = nullptr, .error = "Monitor '" + requestedName + "' is currently disconnected", .unsupported = false};

        return {.monitor = mon, .state = &it->second, .error = "", .unsupported = false};
    }

    for (auto& [name, st] : g_trackedMonitors) {
        auto mon = findLiveMonitorByName(name);
        if (mon && mon->m_dpmsStatus && !mon->m_activeMonitorRule.m_disabled)
            return {.monitor = mon, .state = &st, .error = "", .unsupported = false};
    }

    for (auto& [name, st] : g_trackedMonitors) {
        auto mon = findLiveMonitorByName(name);
        if (mon)
            return {.monitor = mon, .state = &st, .error = "", .unsupported = false};
    }

    return {.monitor = nullptr, .state = nullptr, .error = "No notched Apple Silicon display detected", .unsupported = true};
}

// Applies the hardware DRM scanout mode (twin vs full) WITHOUT changing the user's
// persistent `desiredHidden` preference.
bool applyHardwareNotchMode(const PHLMONITOR& monitor, NotchMonitorState& state, bool hide, bool forceRuleSync = false) {
    if (!monitor || !state.hasFullMode)
        return false;

    ensureTwinModesForMonitor(monitor);

    const int  targetW       = state.fullWidth;
    const int  targetH       = hide ? (state.fullHeight - static_cast<int>(state.notchRows)) : state.fullHeight;
    const bool alreadyHidden = isCurrentlyHidden(monitor, state);

    if (!forceRuleSync && alreadyHidden == hide &&
        static_cast<int>(std::lround(monitor->m_pixelSize.x)) == targetW &&
        static_cast<int>(std::lround(monitor->m_pixelSize.y)) == targetH) {
        return true;
    }

    Config::CMonitorRule rule = monitor->m_activeMonitorRule;
    rule.m_name               = monitor->m_name;
    rule.m_resolution         = Vector2D(static_cast<double>(targetW), static_cast<double>(targetH));
    rule.m_refreshRate        = state.fullRefreshHz;
    rule.m_drmMode            = {};

    if (hide) {
        if (!alreadyHidden)
            state.savedFullScale = monitor->m_scale;

        const float desiredScale = state.savedFullScale.value_or(monitor->m_scale);
        const float cleanScale   = computeCleanScale(desiredScale, targetW, targetH);
        rule.m_scale             = cleanScale;
        state.lastHiddenScale    = cleanScale;
    } else {
        float restoreScale = monitor->m_scale;
        if (state.savedFullScale.has_value()) {
            const bool userChangedScaleWhileHidden =
                state.lastHiddenScale.has_value() &&
                std::fabs(monitor->m_scale - *state.lastHiddenScale) > 0.01f;
            if (!userChangedScaleWhileHidden)
                restoreScale = *state.savedFullScale;
        }
        rule.m_scale = computeCleanScale(restoreScale, targetW, targetH);
    }

    g_applyingRule = true;
    if (Config::monitorRuleMgr()) {
        Config::CMonitorRule persistedRule = rule;
        Config::monitorRuleMgr()->add(std::move(persistedRule));
    }
    const bool applied = monitor->applyMonitorRule(std::move(rule));
    g_applyingRule = false;

    if (!applied)
        return false;

    if (!hide) {
        state.savedFullScale.reset();
        state.lastHiddenScale.reset();
    }

    if (Config::monitorRuleMgr())
        Config::monitorRuleMgr()->ensureVRR(monitor);

    if (Desktop::windowState()) {
        for (const auto& w : Desktop::windowState()->windows()) {
            if (w)
                w->updateSurfaceScaleTransformDetails();
        }
    }

    if (g_layoutManager) {
        g_layoutManager->invalidateMonitorGeometries(monitor);
        g_layoutManager->recalculateMonitor(monitor);
    }

    if (State::monitorLayoutController()) {
        State::monitorLayoutController()->arrange();
        State::monitorLayoutController()->checkOverlapsAndNotify();
    }

    monitor->scheduleFrame();
    return true;
}

struct SwitchResult {
    bool        ok            = false;
    bool        unsupported   = false;
    bool        notFullscreen = false;
    bool        enabled       = false;
    bool        hidden        = false;
    std::string message;
};

SwitchResult setUserNotchEnabled(const std::string& requestedMonitor, bool enable, bool requireFullscreen) {
    auto target = resolveTarget(requestedMonitor);
    if (!target.monitor || !target.state) {
        return {.ok = false, .unsupported = target.unsupported, .notFullscreen = false, .enabled = false, .hidden = false, .message = target.error};
    }

    auto& monitor = target.monitor;
    auto& state   = *target.state;

    const bool inFullscreen  = isMonitorInFullscreen(monitor);
    const bool alreadyHidden = isCurrentlyHidden(monitor, state);

    if (requireFullscreen && !inFullscreen) {
        return {
            .ok            = false,
            .unsupported   = false,
            .notFullscreen = true,
            .enabled       = state.desiredHidden,
            .hidden        = alreadyHidden,
            .message       = "Notch-free mode can only be toggled in fullscreen",
        };
    }

    state.desiredHidden = enable;
    g_persistedEnabled  = enable;
    savePersistedEnabled(g_stateFilePath, enable);

    const bool wantHardwareHidden = enable && inFullscreen;
    if (!applyHardwareNotchMode(monitor, state, wantHardwareHidden)) {
        return {
            .ok            = false,
            .unsupported   = false,
            .notFullscreen = false,
            .enabled       = state.desiredHidden,
            .hidden        = isCurrentlyHidden(monitor, state),
            .message       = "Failed to apply monitor rule for " + monitor->m_name,
        };
    }

    const bool finalHidden = isCurrentlyHidden(monitor, state);
    return {
        .ok            = true,
        .unsupported   = false,
        .notFullscreen = false,
        .enabled       = state.desiredHidden,
        .hidden        = finalHidden,
        .message       = finalHidden ? "hidden" : "shown",
    };
}

SwitchResult toggleNotch(const std::string& requestedMonitor) {
    auto target = resolveTarget(requestedMonitor);
    if (!target.monitor || !target.state)
        return {.ok = false, .unsupported = target.unsupported, .notFullscreen = false, .enabled = false, .hidden = false, .message = target.error};

    if (!isMonitorInFullscreen(target.monitor)) {
        return {
            .ok            = false,
            .unsupported   = false,
            .notFullscreen = true,
            .enabled       = target.state->desiredHidden,
            .hidden        = isCurrentlyHidden(target.monitor, *target.state),
            .message       = "Notch-free mode can only be toggled in fullscreen",
        };
    }

    const bool nextEnabled = !target.state->desiredHidden;
    return setUserNotchEnabled(target.monitor->m_name, nextEnabled, /*requireFullscreen=*/true);
}

std::string buildStatusResponse(const std::string& requestedMonitor, bool json) {
    auto target = resolveTarget(requestedMonitor);
    if (!target.monitor || !target.state) {
        if (json) {
            return std::format(
                R"({{"supported":false,"reason":"no_notched_apple_panel","enabled":false,"notchHidden":false,"inFullscreen":false,"message":"{}"}})",
                jsonEscape(target.error));
        }
        return "unsupported: " + target.error + "\n";
    }

    const auto& mon   = target.monitor;
    const auto& state = *target.state;

    const bool        hidden       = isCurrentlyHidden(mon, state);
    const bool        inFullscreen = isMonitorInFullscreen(mon);
    const bool        enabled      = state.desiredHidden;
    const std::string stateStr     = hidden ? "hidden" : "shown";
    const int         activeW      = static_cast<int>(std::lround(mon->m_pixelSize.x));
    const int         activeH      = static_cast<int>(std::lround(mon->m_pixelSize.y));
    const int         logicalW     = static_cast<int>(std::lround(mon->m_size.x));
    const int         logicalH     = static_cast<int>(std::lround(mon->m_size.y));
    const int         twinH        = state.fullHeight - static_cast<int>(state.notchRows);
    const int         bitdepth     = bitdepthForMonitor(mon);
    const std::string cmStr        = NCMType::toString(mon->m_cmType);
    const double      activeHz     = static_cast<double>(mon->m_refreshRate);
    const double      fullHz       = static_cast<double>(state.fullRefreshHz);

    if (json) {
        return std::format(
            R"({{"supported":true,"monitor":"{}","enabled":{},"state":"{}","notchHidden":{},"inFullscreen":{},"notchRows":{},"source":"{}","fullMode":{{"width":{},"height":{},"refreshRate":{:.2f}}},"notchFreeMode":{{"width":{},"height":{},"refreshRate":{:.2f}}},"activeMode":{{"width":{},"height":{},"refreshRate":{:.2f}}},"logicalSize":{{"width":{},"height":{}}},"scale":{:.4f},"bitdepth":{},"colorManagement":"{}","vrr":{}}})",
            jsonEscape(mon->m_name),
            enabled ? "true" : "false",
            stateStr,
            hidden ? "true" : "false",
            inFullscreen ? "true" : "false",
            state.notchRows,
            jsonEscape(state.detectionSource),
            state.fullWidth,
            state.fullHeight,
            fullHz,
            state.fullWidth,
            twinH,
            fullHz,
            activeW,
            activeH,
            activeHz,
            logicalW,
            logicalH,
            static_cast<double>(mon->m_scale),
            bitdepth,
            jsonEscape(cmStr),
            mon->m_vrrActive ? "true" : "false");
    }

    return std::format(
        "monitor: {}\nenabled: {}\nstate: {}\nin_fullscreen: {}\nnotch_rows: {}\nactive_mode: {}x{}@{:.2f}Hz\nfull_mode: {}x{}@{:.2f}Hz\nnotch_free_mode: {}x{}@{:.2f}Hz\nlogical_size: {}x{}\nscale: {:.2f}\nbitdepth: {}\ncolor_management: {}\n",
        mon->m_name,
        enabled ? "yes" : "no",
        stateStr,
        inFullscreen ? "yes" : "no",
        state.notchRows,
        activeW, activeH, activeHz,
        state.fullWidth, state.fullHeight, fullHz,
        state.fullWidth, twinH, fullHz,
        logicalW, logicalH,
        static_cast<double>(mon->m_scale),
        bitdepth,
        cmStr);
}

void scheduleReconcile() {
    if (g_applyingRule || g_reconcileQueued || !g_pEventLoopManager)
        return;

    g_reconcileQueued = true;
    g_pEventLoopManager->doLater([]() {
        g_reconcileQueued = false;
        scanAllMonitors();

        for (auto& [name, st] : g_trackedMonitors) {
            auto mon = findLiveMonitorByName(name);
            if (!mon)
                continue;

            const bool wantHidden = st.desiredHidden && isMonitorInFullscreen(mon);
            const bool isHidden   = isCurrentlyHidden(mon, st);

            if (wantHidden) {
                const int targetW = st.fullWidth;
                const int targetH = st.fullHeight - static_cast<int>(st.notchRows);
                bool ruleMatches  = false;
                if (Config::monitorRuleMgr()) {
                    const auto activeRule = Config::monitorRuleMgr()->get(mon);
                    ruleMatches =
                        static_cast<int>(std::lround(activeRule.m_resolution.x)) == targetW &&
                        static_cast<int>(std::lround(activeRule.m_resolution.y)) == targetH;
                }
                if (!isHidden || !ruleMatches)
                    applyHardwareNotchMode(mon, st, true, /*forceRuleSync=*/true);
            } else if (isHidden) {
                applyHardwareNotchMode(mon, st, false, /*forceRuleSync=*/true);
            }
        }
    });
}

IPC::Socket1::SResponse handleHyprctlCommand(const IPC::Socket1::SRequest& req) {
    const auto tokens = splitWhitespace(req.command);
    if (tokens.empty() || tokens[0] != "notch")
        return std::string("unknown command\n");

    const std::string action  = tokens.size() >= 2 ? tokens[1] : "status";
    const std::string monitor = tokens.size() >= 3 ? tokens[2] : "";
    const bool        asJson  = (req.format == IPC::Socket1::FORMAT_JSON);

    if (action == "status")
        return buildStatusResponse(monitor, asJson);

    SwitchResult res;
    if (action == "toggle") {
        res = toggleNotch(monitor);
    } else if (action == "hide" || action == "crop" || action == "notch-free") {
        res = setUserNotchEnabled(monitor, true, /*requireFullscreen=*/true);
    } else if (action == "show" || action == "full") {
        res = setUserNotchEnabled(monitor, false, /*requireFullscreen=*/false);
    } else {
        const std::string err = "Usage: notch <toggle|hide|show|status> [monitor]";
        if (asJson)
            return std::format(R"({{"ok":false,"error":"{}"}})", jsonEscape(err));
        return err + "\n";
    }

    if (asJson) {
        if (!res.ok) {
            if (res.notFullscreen) {
                return std::format(
                    R"({{"ok":false,"supported":true,"enabled":{},"inFullscreen":false,"reason":"not_fullscreen","error":"{}"}})",
                    res.enabled ? "true" : "false",
                    jsonEscape(res.message));
            }
            return std::format(R"({{"ok":false,"supported":{},"error":"{}"}})",
                               res.unsupported ? "false" : "true",
                               jsonEscape(res.message));
        }
        return buildStatusResponse(monitor, true);
    }

    if (!res.ok)
        return "error: " + res.message + "\n";

    return res.message + "\n";
}

SDispatchResult handleDispatcher(std::string arg) {
    const auto        tokens  = splitWhitespace(arg);
    const std::string action  = tokens.empty() ? "toggle" : tokens[0];
    const std::string monitor = tokens.size() >= 2 ? tokens[1] : "";

    SwitchResult res;
    if (action == "toggle")
        res = toggleNotch(monitor);
    else if (action == "hide" || action == "crop" || action == "notch-free")
        res = setUserNotchEnabled(monitor, true, /*requireFullscreen=*/true);
    else if (action == "show" || action == "full")
        res = setUserNotchEnabled(monitor, false, /*requireFullscreen=*/false);
    else
        return SDispatchResult{.passEvent = false, .success = false, .requestRelease = false, .error = "Invalid notch action: " + action};

    return SDispatchResult{.passEvent = false, .success = res.ok, .requestRelease = false, .error = res.ok ? "" : res.message};
}

std::string optionalLuaMonitorArg(lua_State* L) {
    if (lua_gettop(L) >= 1 && lua_isstring(L, 1))
        return std::string(lua_tostring(L, 1));
    return "";
}

int luaToggle(lua_State* L) {
    const auto res = toggleNotch(optionalLuaMonitorArg(L));
    if (!res.ok) {
        lua_pushnil(L);
        lua_pushstring(L, res.message.c_str());
        return 2;
    }
    lua_pushstring(L, res.message.c_str());
    return 1;
}

int luaHide(lua_State* L) {
    const auto res = setUserNotchEnabled(optionalLuaMonitorArg(L), true, /*requireFullscreen=*/true);
    if (!res.ok) {
        lua_pushnil(L);
        lua_pushstring(L, res.message.c_str());
        return 2;
    }
    lua_pushstring(L, res.message.c_str());
    return 1;
}

int luaShow(lua_State* L) {
    const auto res = setUserNotchEnabled(optionalLuaMonitorArg(L), false, /*requireFullscreen=*/false);
    if (!res.ok) {
        lua_pushnil(L);
        lua_pushstring(L, res.message.c_str());
        return 2;
    }
    lua_pushstring(L, res.message.c_str());
    return 1;
}

int luaStatus(lua_State* L) {
    const auto target = resolveTarget(optionalLuaMonitorArg(L));
    if (!target.monitor || !target.state) {
        lua_pushstring(L, "unsupported");
        return 1;
    }
    const bool hidden = isCurrentlyHidden(target.monitor, *target.state);
    lua_pushstring(L, hidden ? "hidden" : "shown");
    return 1;
}

} // namespace

APICALL EXPORT std::string PLUGIN_API_VERSION() {
    return HYPRLAND_API_VERSION;
}

APICALL EXPORT PLUGIN_DESCRIPTION_INFO PLUGIN_INIT(HANDLE handle) {
    g_handle = handle;

    const std::string runtimeHash = HyprlandAPI::getHyprlandVersion(handle).hash;
    if (runtimeHash != std::string(GIT_COMMIT_HASH)) {
        throw std::runtime_error(
            std::format("omarchy-notch ABI mismatch: compiled for Hyprland {}, running {}. Run 'omarchy-notch rebuild'.",
                        GIT_COMMIT_HASH, runtimeHash));
    }

    g_stateFilePath    = defaultStateFilePath();
    g_persistedEnabled = loadPersistedEnabled(g_stateFilePath);

    scanAllMonitors();

    g_hyprctlCmd = HyprlandAPI::registerHyprCtlCommand(
        g_handle,
        IPC::Socket1::SCommand{
            .name    = "notch",
            .match   = IPC::Socket1::COMMAND_MATCH_PREFIX,
            .handler = handleHyprctlCommand,
        });

    HyprlandAPI::addDispatcherV2(g_handle, "notch", handleDispatcher);

    HyprlandAPI::addLuaFunction(g_handle, "notch", "toggle", luaToggle);
    HyprlandAPI::addLuaFunction(g_handle, "notch", "hide", luaHide);
    HyprlandAPI::addLuaFunction(g_handle, "notch", "show", luaShow);
    HyprlandAPI::addLuaFunction(g_handle, "notch", "status", luaStatus);

    if (Event::bus()) {
        g_listeners.push_back(Event::bus()->m_events.monitor.newMon.listen([](PHLMONITOR mon) {
            if (ensureTwinModesForMonitor(mon))
                scheduleReconcile();
        }));

        g_listeners.push_back(Event::bus()->m_events.monitor.added.listen([](PHLMONITOR mon) {
            if (ensureTwinModesForMonitor(mon))
                scheduleReconcile();
        }));

        g_listeners.push_back(Event::bus()->m_events.monitor.destroyMon.listen([](PHLMONITOR mon) {
            (void)mon;
        }));

        g_listeners.push_back(Event::bus()->m_events.config.reloaded.listen([]() {
            scheduleReconcile();
        }));

        // Reconcile hardware mode (wantHidden = enabled && inFullscreen) on every
        // fullscreen or workspace transition without clearing the user's setting.
        g_listeners.push_back(Event::bus()->m_events.window.fullscreen.listen([](PHLWINDOW) {
            scheduleReconcile();
        }));

        g_listeners.push_back(Event::bus()->m_events.window.openLate.listen([](PHLWINDOW) {
            scheduleReconcile();
        }));

        g_listeners.push_back(Event::bus()->m_events.window.close.listen([](PHLWINDOW) {
            scheduleReconcile();
        }));

        g_listeners.push_back(Event::bus()->m_events.window.destroy.listen([](PHLWINDOWREF) {
            scheduleReconcile();
        }));

        g_listeners.push_back(Event::bus()->m_events.window.moveToWorkspace.listen([](PHLWINDOW, PHLWORKSPACE) {
            scheduleReconcile();
        }));

        g_listeners.push_back(Event::bus()->m_events.workspace.active.listen([](PHLWORKSPACE) {
            scheduleReconcile();
        }));

        g_listeners.push_back(Event::bus()->m_events.workspace.specialActive.listen([](PHLWORKSPACE, PHLMONITOR) {
            scheduleReconcile();
        }));
    }

    if (Config::monitorRuleMgr()) {
        g_listeners.push_back(Config::monitorRuleMgr()->m_events.stateReloaded.listen([]() {
            scheduleReconcile();
        }));
    }

    // Reconcile immediately in case Hyprland already has a fullscreen window active on reload.
    scheduleReconcile();

    return PLUGIN_DESCRIPTION_INFO{
        .name        = "omarchy-notch",
        .description = "Apple Silicon hardware notch-free fullscreen toggle for Hyprland",
        .author      = "IronsideXXVI",
        .version     = "1.0.0",
    };
}

APICALL EXPORT void PLUGIN_EXIT() {
    g_listeners.clear();

    if (g_handle) {
        if (g_hyprctlCmd) {
            HyprlandAPI::unregisterHyprCtlCommand(g_handle, g_hyprctlCmd);
            g_hyprctlCmd.reset();
        }
        HyprlandAPI::removeDispatcher(g_handle, "notch");
        HyprlandAPI::removeLuaFunction(g_handle, "notch", "toggle");
        HyprlandAPI::removeLuaFunction(g_handle, "notch", "hide");
        HyprlandAPI::removeLuaFunction(g_handle, "notch", "show");
        HyprlandAPI::removeLuaFunction(g_handle, "notch", "status");
    }

    g_trackedMonitors.clear();
    g_handle = nullptr;
}
