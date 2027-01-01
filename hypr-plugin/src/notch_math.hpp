#pragma once

#include <xf86drmMode.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace OmarchyNotch {

struct CutoutGeometry {
    uint32_t panelWidth   = 0;
    uint32_t panelHeight  = 0;
    uint32_t x            = 0;
    uint32_t y            = 0;
    uint32_t width        = 0;
    uint32_t height       = 0;
    uint32_t topRadius    = 0;
    uint32_t bottomRadius = 0;
    uint32_t notchRows    = 0;
};

struct PlatformCutoutPanel {
    std::string connector;
    uint32_t    width  = 0;
    uint32_t    height = 0;
    uint32_t    top    = 0;
};

struct NotchDetectionResult {
    bool        supported   = false;
    uint32_t    notchRows   = 0;
    uint32_t    panelWidth  = 0;
    uint32_t    panelHeight = 0;
    std::string source;
    std::string reason;
};

inline bool parseStrictUint32(std::string_view token, uint32_t& out) {
    if (token.empty())
        return false;

    uint64_t value = 0;
    for (unsigned char ch : token) {
        if (!std::isdigit(ch))
            return false;
        value = value * 10u + static_cast<uint64_t>(ch - '0');
        if (value > std::numeric_limits<uint32_t>::max())
            return false;
    }

    out = static_cast<uint32_t>(value);
    return true;
}

inline std::optional<CutoutGeometry> parseCutoutGeometry(std::string_view line) {
    std::array<uint32_t, 9> fields{};
    size_t                  count = 0;
    size_t                  pos   = 0;

    while (pos < line.size()) {
        while (pos < line.size() && std::isspace(static_cast<unsigned char>(line[pos])))
            ++pos;
        if (pos >= line.size())
            break;

        size_t start = pos;
        while (pos < line.size() && !std::isspace(static_cast<unsigned char>(line[pos])))
            ++pos;

        if (count >= fields.size())
            return std::nullopt;

        if (!parseStrictUint32(line.substr(start, pos - start), fields[count]))
            return std::nullopt;

        ++count;
    }

    if (count != fields.size())
        return std::nullopt;

    CutoutGeometry geom{
        .panelWidth   = fields[0],
        .panelHeight  = fields[1],
        .x            = fields[2],
        .y            = fields[3],
        .width        = fields[4],
        .height       = fields[5],
        .topRadius    = fields[6],
        .bottomRadius = fields[7],
        .notchRows    = fields[8],
    };

    if (geom.panelWidth == 0 || geom.panelHeight == 0)
        return std::nullopt;
    if (geom.notchRows == 0 || geom.notchRows >= geom.panelHeight)
        return std::nullopt;

    return geom;
}

inline std::optional<uint32_t> readBigEndianUint32File(const std::filesystem::path& filePath) {
    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs.is_open())
        return std::nullopt;

    std::array<unsigned char, 4> bytes{};
    ifs.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (ifs.gcount() != 4)
        return std::nullopt;

    return (static_cast<uint32_t>(bytes[0]) << 24) |
           (static_cast<uint32_t>(bytes[1]) << 16) |
           (static_cast<uint32_t>(bytes[2]) << 8)  |
           static_cast<uint32_t>(bytes[3]);
}

inline std::optional<std::string> readTextFile(const std::filesystem::path& filePath) {
    std::ifstream ifs(filePath);
    if (!ifs.is_open())
        return std::nullopt;

    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

inline bool isValidConnectorName(std::string_view name) {
    if (name.empty())
        return false;
    for (unsigned char ch : name) {
        if (!(std::isalnum(ch) || ch == '-' || ch == '_'))
            return false;
    }
    return true;
}

inline std::optional<std::filesystem::path> findDrmConnectorDir(const std::string& connectorName, const std::filesystem::path& sysRoot = "/sys") {
    if (!isValidConnectorName(connectorName))
        return std::nullopt;

    const auto drmDir = sysRoot / "class" / "drm";
    std::error_code ec;
    if (!std::filesystem::exists(drmDir, ec) || !std::filesystem::is_directory(drmDir, ec))
        return std::nullopt;

    const std::string suffix = "-" + connectorName;
    std::vector<std::filesystem::path> matches;

    for (const auto& entry : std::filesystem::directory_iterator(drmDir, ec)) {
        if (ec)
            break;
        const std::string fname = entry.path().filename().string();
        if (fname.rfind("card", 0) != 0)
            continue;
        if (fname.size() <= suffix.size())
            continue;
        if (fname.compare(fname.size() - suffix.size(), suffix.size(), suffix) != 0)
            continue;
        // Ensure characters between "card" and "-" are digits (e.g. card1-eDP-1)
        bool digitsOnly = true;
        const size_t dashPos = fname.size() - suffix.size();
        if (dashPos <= 4)
            continue;
        for (size_t i = 4; i < dashPos; ++i) {
            if (!std::isdigit(static_cast<unsigned char>(fname[i]))) {
                digitsOnly = false;
                break;
            }
        }
        if (digitsOnly)
            matches.push_back(entry.path());
    }

    if (matches.empty())
        return std::nullopt;

    std::sort(matches.begin(), matches.end());
    return matches.front();
}

inline std::optional<uint32_t> readDeviceTreeNotchHeight(const std::filesystem::path& procRoot = "/proc") {
    const auto dtRoot = procRoot / "device-tree";
    std::error_code ec;
    if (!std::filesystem::exists(dtRoot, ec))
        return std::nullopt;

    // 1. Follow /proc/device-tree/aliases/dcp if present
    const auto aliasPath = dtRoot / "aliases" / "dcp";
    if (auto rawAlias = readTextFile(aliasPath); rawAlias.has_value()) {
        std::string alias = *rawAlias;
        while (!alias.empty() && (alias.back() == '\0' || alias.back() == '\n' || alias.back() == '\r'))
            alias.pop_back();
        if (!alias.empty()) {
            std::string rel = alias;
            while (!rel.empty() && rel.front() == '/')
                rel.erase(rel.begin());
            if (!rel.empty()) {
                const auto notchFile = dtRoot / rel / "apple,notch-height";
                if (auto rows = readBigEndianUint32File(notchFile); rows.has_value() && *rows > 0)
                    return rows;
            }
        }
    }

    // 2. Fallback: scan /proc/device-tree/soc/dcp*/apple,notch-height
    const auto socDir = dtRoot / "soc";
    if (std::filesystem::exists(socDir, ec) && std::filesystem::is_directory(socDir, ec)) {
        std::vector<std::filesystem::path> dcpDirs;
        for (const auto& entry : std::filesystem::directory_iterator(socDir, ec)) {
            if (ec)
                break;
            const std::string fname = entry.path().filename().string();
            if (fname.rfind("dcp", 0) == 0)
                dcpDirs.push_back(entry.path());
        }
        std::sort(dcpDirs.begin(), dcpDirs.end());
        for (const auto& dir : dcpDirs) {
            if (auto rows = readBigEndianUint32File(dir / "apple,notch-height"); rows.has_value() && *rows > 0)
                return rows;
        }
    }

    return std::nullopt;
}

inline std::vector<PlatformCutoutPanel> parseDisplayCutoutsJson(std::string_view jsonText) {
    std::vector<PlatformCutoutPanel> panels;

    const size_t panelsKey = jsonText.find("\"panels\"");
    if (panelsKey == std::string_view::npos)
        return panels;

    const size_t arrStart = jsonText.find('[', panelsKey + 8);
    if (arrStart == std::string_view::npos)
        return panels;

    size_t pos = arrStart + 1;

    auto skipWs = [&](size_t& p) {
        while (p < jsonText.size() && std::isspace(static_cast<unsigned char>(jsonText[p])))
            ++p;
    };

    auto parseString = [&](size_t& p, std::string& out) -> bool {
        skipWs(p);
        if (p >= jsonText.size() || jsonText[p] != '"')
            return false;
        ++p;
        out.clear();
        while (p < jsonText.size()) {
            char c = jsonText[p++];
            if (c == '\\') {
                if (p >= jsonText.size())
                    return false;
                char esc = jsonText[p++];
                switch (esc) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    default:   out.push_back(esc); break;
                }
                continue;
            }
            if (c == '"')
                return true;
            out.push_back(c);
        }
        return false;
    };

    auto skipValue = [&](size_t& p) -> bool {
        skipWs(p);
        if (p >= jsonText.size())
            return false;
        char c = jsonText[p];
        if (c == '"') {
            std::string dummy;
            return parseString(p, dummy);
        }
        if (c == '{' || c == '[') {
            char open  = c;
            char close = (c == '{') ? '}' : ']';
            int  depth = 0;
            bool inStr = false;
            while (p < jsonText.size()) {
                char cur = jsonText[p++];
                if (inStr) {
                    if (cur == '\\' && p < jsonText.size())
                        ++p;
                    else if (cur == '"')
                        inStr = false;
                    continue;
                }
                if (cur == '"') {
                    inStr = true;
                } else if (cur == open) {
                    ++depth;
                } else if (cur == close) {
                    --depth;
                    if (depth == 0)
                        return true;
                }
            }
            return false;
        }
        size_t start = p;
        while (p < jsonText.size() && jsonText[p] != ',' && jsonText[p] != '}' && jsonText[p] != ']' &&
               !std::isspace(static_cast<unsigned char>(jsonText[p]))) {
            ++p;
        }
        return p > start;
    };

    while (pos < jsonText.size()) {
        skipWs(pos);
        if (pos >= jsonText.size() || jsonText[pos] == ']')
            break;
        if (jsonText[pos] == ',') {
            ++pos;
            continue;
        }
        if (jsonText[pos] != '{') {
            if (!skipValue(pos))
                break;
            continue;
        }

        ++pos; // consume '{'
        PlatformCutoutPanel panel;
        bool                validObj = true;

        while (pos < jsonText.size()) {
            skipWs(pos);
            if (pos >= jsonText.size()) {
                validObj = false;
                break;
            }
            if (jsonText[pos] == '}') {
                ++pos;
                break;
            }
            if (jsonText[pos] == ',') {
                ++pos;
                continue;
            }

            std::string key;
            if (!parseString(pos, key)) {
                validObj = false;
                break;
            }
            skipWs(pos);
            if (pos >= jsonText.size() || jsonText[pos] != ':') {
                validObj = false;
                break;
            }
            ++pos;
            skipWs(pos);

            if (key == "connector") {
                if (!parseString(pos, panel.connector)) {
                    validObj = false;
                    break;
                }
            } else if (key == "width" || key == "height" || key == "top") {
                size_t start = pos;
                while (pos < jsonText.size() && jsonText[pos] != ',' && jsonText[pos] != '}' &&
                       !std::isspace(static_cast<unsigned char>(jsonText[pos]))) {
                    ++pos;
                }
                uint32_t val = 0;
                if (!parseStrictUint32(jsonText.substr(start, pos - start), val)) {
                    validObj = false;
                    // Skip remainder of object safely
                    int depth = 1;
                    bool inStr = false;
                    while (pos < jsonText.size() && depth > 0) {
                        char cur = jsonText[pos++];
                        if (inStr) {
                            if (cur == '\\' && pos < jsonText.size())
                                ++pos;
                            else if (cur == '"')
                                inStr = false;
                        } else if (cur == '"') {
                            inStr = true;
                        } else if (cur == '{') {
                            ++depth;
                        } else if (cur == '}') {
                            --depth;
                        }
                    }
                    break;
                }
                if (key == "width")
                    panel.width = val;
                else if (key == "height")
                    panel.height = val;
                else
                    panel.top = val;
            } else {
                if (!skipValue(pos)) {
                    validObj = false;
                    break;
                }
            }
        }

        if (validObj && !panel.connector.empty() && panel.width > 0 && panel.height > 0 &&
            panel.top > 0 && panel.top < panel.height) {
            panels.push_back(std::move(panel));
        }
    }

    return panels;
}

// Omarchy's /usr/share/omarchy-platform/display-cutouts.json records each panel's
// physical top-bar cutout clearance (`top`, e.g. 64 on 14"/16" Mini-LED Pro, 56 on
// Air, 96 on PROLED XDR Island Pro). Apple DCP's hardware notch-free scanout twin is
// always the exact 16:10 region below the notch/island (e.g. 74 on 14"/16" Pro, 64
// on 13"/15" Air, 96 on 14"/16" Island Pro). Derive that exact band when a panel is
// 16:10 below the cutout, falling back to `top` otherwise.
inline uint32_t deriveHardwareNotchRowsFromPanel(const PlatformCutoutPanel& panel) {
    if (panel.width == 0 || panel.height == 0 || panel.top == 0 || panel.top >= panel.height)
        return 0;

    if ((static_cast<uint64_t>(panel.width) * 10u) % 16u == 0u) {
        const uint32_t sixteenTenHeight = static_cast<uint32_t>((static_cast<uint64_t>(panel.width) * 10u) / 16u);
        if (panel.height > sixteenTenHeight) {
            const uint32_t bandRows = panel.height - sixteenTenHeight;
            if (bandRows >= panel.top && bandRows < panel.height)
                return bandRows;
        }
    }

    return panel.top;
}

inline std::optional<PlatformCutoutPanel> matchPlatformCutoutPanel(
    const std::string&           connectorName,
    uint32_t                     panelWidth,
    uint32_t                     panelHeight,
    const std::filesystem::path& cutoutsJsonPath = "/usr/share/omarchy-platform/display-cutouts.json") {
    if (!isValidConnectorName(connectorName) || panelWidth == 0 || panelHeight == 0)
        return std::nullopt;

    auto content = readTextFile(cutoutsJsonPath);
    if (!content.has_value())
        return std::nullopt;

    const auto panels = parseDisplayCutoutsJson(*content);
    for (const auto& panel : panels) {
        if (connectorName.rfind(panel.connector, 0) != 0)
            continue;
        const int64_t dw = std::abs(static_cast<int64_t>(panelWidth) - static_cast<int64_t>(panel.width));
        const int64_t dh = std::abs(static_cast<int64_t>(panelHeight) - static_cast<int64_t>(panel.height));
        if (dw <= 4 && dh <= 4)
            return panel;
    }

    return std::nullopt;
}

inline NotchDetectionResult detectNotchRows(
    const std::string&           connectorName,
    const std::filesystem::path& sysRoot         = "/sys",
    const std::filesystem::path& procRoot        = "/proc",
    const std::filesystem::path& cutoutsJsonPath = "/usr/share/omarchy-platform/display-cutouts.json",
    uint32_t                     hintPanelWidth  = 0,
    uint32_t                     hintPanelHeight = 0) {
    NotchDetectionResult result;

    if (!isValidConnectorName(connectorName)) {
        result.reason = "invalid_connector";
        return result;
    }

    const auto connectorDir = findDrmConnectorDir(connectorName, sysRoot);
    if (!connectorDir.has_value()) {
        result.reason = "unsupported_kernel_or_panel";
        return result;
    }

    // Require Linux 7.3+ appledrm notch sysfs attribute to guarantee kernel fastset twin support.
    std::error_code ec;
    const auto notchAttr = *connectorDir / "notch";
    if (!std::filesystem::exists(notchAttr, ec)) {
        result.reason = "unsupported_kernel_or_panel";
        return result;
    }

    // Priority 1: world-readable cutout_geometry sysfs attribute (notches & Dynamic Islands)
    const auto cutoutFile = *connectorDir / "cutout_geometry";
    if (auto content = readTextFile(cutoutFile); content.has_value()) {
        if (auto geom = parseCutoutGeometry(*content); geom.has_value()) {
            result.supported   = true;
            result.notchRows   = geom->notchRows;
            result.panelWidth  = geom->panelWidth;
            result.panelHeight = geom->panelHeight;
            result.source      = "sysfs_cutout_geometry";
            return result;
        }
    }

    // Priority 2: device-tree apple,notch-height
    if (auto dtRows = readDeviceTreeNotchHeight(procRoot); dtRows.has_value()) {
        result.supported = true;
        result.notchRows = *dtRows;
        result.source    = "device_tree";
        return result;
    }

    // Priority 3: Omarchy platform cutout catalog (/usr/share/omarchy-platform/display-cutouts.json)
    // Only consulted after confirming kernel appledrm notch sysfs support above.
    if (auto panel = matchPlatformCutoutPanel(connectorName, hintPanelWidth, hintPanelHeight, cutoutsJsonPath);
        panel.has_value()) {
        const uint32_t derivedRows = deriveHardwareNotchRowsFromPanel(*panel);
        if (derivedRows > 0 && derivedRows < panel->height) {
            result.supported   = true;
            result.notchRows   = derivedRows;
            result.panelWidth  = panel->width;
            result.panelHeight = panel->height;
            result.source      = "platform_display_cutouts";
            return result;
        }
    }

    result.reason = "notch_geometry_unavailable";
    return result;
}

inline std::optional<drmModeModeInfo> makeNotchFreeTwin(const drmModeModeInfo& fullMode, uint32_t notchRows) {
    if (notchRows == 0)
        return std::nullopt;
    if (fullMode.vdisplay <= notchRows)
        return std::nullopt;
    if (fullMode.vsync_start < fullMode.vdisplay || fullMode.vsync_start <= notchRows)
        return std::nullopt;
    if (fullMode.vsync_end < fullMode.vsync_start || fullMode.vtotal < fullMode.vsync_end)
        return std::nullopt;

    drmModeModeInfo twin = fullMode;
    twin.vdisplay        = static_cast<uint16_t>(fullMode.vdisplay - notchRows);
    twin.vsync_start     = static_cast<uint16_t>(fullMode.vsync_start - notchRows);
    twin.type &= ~DRM_MODE_TYPE_PREFERRED;

    std::memset(twin.name, 0, sizeof(twin.name));
    std::snprintf(twin.name, sizeof(twin.name), "%ux%u",
                  static_cast<unsigned>(twin.hdisplay),
                  static_cast<unsigned>(twin.vdisplay));

    return twin;
}

inline bool isNotchTwinOf(const drmModeModeInfo& fullMode, const drmModeModeInfo& candidate, uint32_t notchRows) {
    if (notchRows == 0)
        return false;
    if (fullMode.vdisplay <= notchRows || fullMode.vsync_start <= notchRows)
        return false;

    return candidate.clock       == fullMode.clock &&
           candidate.hdisplay    == fullMode.hdisplay &&
           candidate.hsync_start == fullMode.hsync_start &&
           candidate.hsync_end   == fullMode.hsync_end &&
           candidate.htotal      == fullMode.htotal &&
           candidate.hskew       == fullMode.hskew &&
           candidate.vdisplay    == static_cast<uint16_t>(fullMode.vdisplay - notchRows) &&
           candidate.vsync_start == static_cast<uint16_t>(fullMode.vsync_start - notchRows) &&
           candidate.vsync_end   == fullMode.vsync_end &&
           candidate.vtotal      == fullMode.vtotal &&
           candidate.vscan       == fullMode.vscan &&
           candidate.flags       == fullMode.flags;
}

inline float computeCleanScale(float requestedScale, int width, int height) {
    if (width <= 0 || height <= 0 || !std::isfinite(requestedScale) || requestedScale <= 0.0f)
        return 1.0f;

    const int64_t scaledW = static_cast<int64_t>(width) * 120;
    const int64_t scaledH = static_cast<int64_t>(height) * 120;

    const int targetK = std::clamp(static_cast<int>(std::lround(static_cast<double>(requestedScale) * 120.0)), 12, 1200);

    if (scaledW % targetK == 0 && scaledH % targetK == 0)
        return static_cast<float>(static_cast<double>(targetK) / 120.0);

    int bestK    = 120; // 1.0 always divides width*120 and height*120
    int bestDiff = std::abs(targetK - 120);

    for (int k = 12; k <= 1200; ++k) {
        if (scaledW % k != 0 || scaledH % k != 0)
            continue;
        const int diff = std::abs(targetK - k);
        if (diff < bestDiff) {
            bestDiff = diff;
            bestK    = k;
        }
    }

    return static_cast<float>(static_cast<double>(bestK) / 120.0);
}

inline std::filesystem::path defaultStateFilePath() {
    if (const char* xdgState = std::getenv("XDG_STATE_HOME"); xdgState && xdgState[0] != '\0')
        return std::filesystem::path(xdgState) / "omarchy-notch" / "state.json";
    if (const char* home = std::getenv("HOME"); home && home[0] != '\0')
        return std::filesystem::path(home) / ".local" / "state" / "omarchy-notch" / "state.json";
    return {};
}

inline bool loadPersistedEnabled(const std::filesystem::path& statePath) {
    if (statePath.empty())
        return false;
    auto content = readTextFile(statePath);
    if (!content.has_value())
        return false;

    // Minimal, strict parser for {"enabled":true} / {"enabled":false}
    const std::string& s = *content;
    const size_t keyPos = s.find("\"enabled\"");
    if (keyPos == std::string::npos)
        return false;
    const size_t colonPos = s.find(':', keyPos + 9);
    if (colonPos == std::string::npos)
        return false;

    size_t valPos = colonPos + 1;
    while (valPos < s.size() && std::isspace(static_cast<unsigned char>(s[valPos])))
        ++valPos;

    return s.compare(valPos, 4, "true") == 0;
}

inline bool savePersistedEnabled(const std::filesystem::path& statePath, bool enabled) {
    if (statePath.empty())
        return false;

    std::error_code ec;
    const auto parent = statePath.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec)
            return false;
    }

    const auto tmpPath = statePath.string() + ".tmp";
    {
        std::ofstream ofs(tmpPath, std::ios::trunc);
        if (!ofs.is_open())
            return false;
        ofs << (enabled ? "{\"enabled\":true}\n" : "{\"enabled\":false}\n");
        ofs.flush();
        if (!ofs.good())
            return false;
    }

    std::filesystem::rename(tmpPath, statePath, ec);
    if (ec) {
        std::filesystem::remove(tmpPath, ec);
        return false;
    }
    return true;
}

} // namespace OmarchyNotch
