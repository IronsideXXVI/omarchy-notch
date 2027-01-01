#include "notch_math.hpp"

#include <cassert>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace OmarchyNotch;

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                                   \
    do {                                                                                              \
        if (!(cond)) {                                                                                \
            std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "]: " << #cond << "\n";           \
            ++g_failures;                                                                             \
        }                                                                                             \
    } while (0)

drmModeModeInfo makeSampleM4Pro14Mode() {
    drmModeModeInfo mode{};
    mode.clock       = 804560;
    mode.hdisplay    = 3024;
    mode.hsync_start = 3032;
    mode.hsync_end   = 3064;
    mode.htotal      = 3104;
    mode.hskew       = 0;
    mode.vdisplay    = 1964;
    mode.vsync_start = 2066;
    mode.vsync_end   = 2074;
    mode.vtotal      = 2160;
    mode.vscan       = 0;
    mode.vrefresh    = 120;
    mode.flags       = 0;
    mode.type        = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
    std::snprintf(mode.name, sizeof(mode.name), "3024x1964");
    return mode;
}

void testParseCutoutGeometry() {
    // 14-inch M4 MacBook Pro
    {
        auto g = parseCutoutGeometry("3024 1964 1328 0 368 63 0 20 74\n");
        CHECK(g.has_value());
        CHECK(g->panelWidth == 3024);
        CHECK(g->panelHeight == 1964);
        CHECK(g->x == 1328);
        CHECK(g->y == 0);
        CHECK(g->width == 368);
        CHECK(g->height == 63);
        CHECK(g->topRadius == 0);
        CHECK(g->bottomRadius == 20);
        CHECK(g->notchRows == 74);
    }

    // 16-inch MacBook Pro
    {
        auto g = parseCutoutGeometry("3456 2234 1544 0 368 63 0 20 74");
        CHECK(g.has_value());
        CHECK(g->panelWidth == 3456);
        CHECK(g->panelHeight == 2234);
        CHECK(g->notchRows == 74);
    }

    // 13-inch MacBook Air (M2/M3/M4)
    {
        auto g = parseCutoutGeometry("2560 1664 1096 0 368 56 0 18 64");
        CHECK(g.has_value());
        CHECK(g->panelWidth == 2560);
        CHECK(g->panelHeight == 1664);
        CHECK(g->notchRows == 64);
    }

    // 15-inch MacBook Air
    {
        auto g = parseCutoutGeometry("2880 1864 1256 0 368 56 0 18 64");
        CHECK(g.has_value());
        CHECK(g->panelWidth == 2880);
        CHECK(g->panelHeight == 1864);
        CHECK(g->notchRows == 64);
    }

    // 14-inch PROLED XDR MacBook Pro with Dynamic Island (y > 0, topRadius > 0)
    {
        auto g = parseCutoutGeometry("3024 1986 1352 16 320 64 32 32 96\n");
        CHECK(g.has_value());
        CHECK(g->panelWidth == 3024);
        CHECK(g->panelHeight == 1986);
        CHECK(g->y == 16);
        CHECK(g->topRadius == 32);
        CHECK(g->bottomRadius == 32);
        CHECK(g->notchRows == 96);
    }

    // 16-inch PROLED XDR MacBook Pro with Dynamic Island
    {
        auto g = parseCutoutGeometry("3472 2266 1576 16 320 64 32 32 96");
        CHECK(g.has_value());
        CHECK(g->panelWidth == 3472);
        CHECK(g->panelHeight == 2266);
        CHECK(g->notchRows == 96);
    }

    // Malformed / edge cases
    CHECK(!parseCutoutGeometry("").has_value());
    CHECK(!parseCutoutGeometry("3024 1964 1328 0 368 63 0 20").has_value());
    CHECK(!parseCutoutGeometry("3024 1964 1328 0 368 63 0 20 74 99").has_value());
    CHECK(!parseCutoutGeometry("3024 1964 -1 0 368 63 0 20 74").has_value());
    CHECK(!parseCutoutGeometry("3024 1964 abc 0 368 63 0 20 74").has_value());
    CHECK(!parseCutoutGeometry("3024 1964 1328 0 368 63 0 20 0").has_value());
    CHECK(!parseCutoutGeometry("3024 1964 1328 0 368 63 0 20 1964").has_value());
    CHECK(!parseCutoutGeometry("3024 1964 1328 0 368 63 0 20 2000").has_value());
    CHECK(!parseCutoutGeometry("0 1964 1328 0 368 63 0 20 74").has_value());
}

void testMakeNotchFreeTwinAndComparison() {
    const auto full = makeSampleM4Pro14Mode();
    const auto twinOpt = makeNotchFreeTwin(full, 74);
    CHECK(twinOpt.has_value());
    const auto& twin = *twinOpt;

    CHECK(twin.clock == 804560);
    CHECK(twin.hdisplay == 3024);
    CHECK(twin.hsync_start == 3032);
    CHECK(twin.hsync_end == 3064);
    CHECK(twin.htotal == 3104);
    CHECK(twin.hskew == 0);
    CHECK(twin.vdisplay == 1890);
    CHECK(twin.vsync_start == 1992);
    CHECK(twin.vsync_end == 2074);
    CHECK(twin.vtotal == 2160);
    CHECK(twin.vscan == 0);
    CHECK(twin.vrefresh == 120);
    CHECK(twin.flags == 0);
    CHECK((twin.type & DRM_MODE_TYPE_PREFERRED) == 0);
    CHECK((twin.type & DRM_MODE_TYPE_DRIVER) != 0);
    CHECK(std::string(twin.name) == "3024x1890");

    // Exact twin check must pass
    CHECK(isNotchTwinOf(full, twin, 74));

    // Off-by-1 kHz clock MUST fail (matches appledrm dcp_notch_mode_known)
    auto badClock = twin;
    badClock.clock = 804559;
    CHECK(!isNotchTwinOf(full, badClock, 74));

    // Truncated Hyprland Parser.cpp clock (804000) MUST fail
    auto truncatedClock = twin;
    truncatedClock.clock = 804000;
    CHECK(!isNotchTwinOf(full, truncatedClock, 74));

    // Wrong vsync_start MUST fail
    auto badVsync = twin;
    badVsync.vsync_start = full.vsync_start;
    CHECK(!isNotchTwinOf(full, badVsync, 74));

    // Wrong notchRows MUST fail
    CHECK(!isNotchTwinOf(full, twin, 64));
    CHECK(!isNotchTwinOf(full, full, 74));

    // Invalid inputs to makeNotchFreeTwin
    CHECK(!makeNotchFreeTwin(full, 0).has_value());
    CHECK(!makeNotchFreeTwin(full, 1964).has_value());
    CHECK(!makeNotchFreeTwin(full, 2500).has_value());
}

void testComputeCleanScale() {
    auto verifyClean = [](float req, int w, int h) {
        const float clean = computeCleanScale(req, w, h);
        const int   k     = static_cast<int>(std::lround(static_cast<double>(clean) * 120.0));
        CHECK(k >= 12 && k <= 1200);
        CHECK((static_cast<int64_t>(w) * 120) % k == 0);
        CHECK((static_cast<int64_t>(h) * 120) % k == 0);
        return clean;
    };

    // Exact scales on 3024x1964
    CHECK(std::fabs(verifyClean(1.0f, 3024, 1964) - 1.0f) < 1e-4f);
    CHECK(std::fabs(verifyClean(2.0f, 3024, 1964) - 2.0f) < 1e-4f);
    // Fractional scales on 3024x1964 still produce valid exact divisors
    verifyClean(1.5f, 3024, 1964);
    verifyClean(1.6f, 3024, 1964);
    verifyClean(2.5f, 3024, 1964);

    // Scales on 3024x1890 (16:10)
    CHECK(std::fabs(verifyClean(1.0f, 3024, 1890) - 1.0f) < 1e-4f);
    CHECK(std::fabs(verifyClean(1.5f, 3024, 1890) - 1.5f) < 1e-4f);
    CHECK(std::fabs(verifyClean(2.0f, 3024, 1890) - 2.0f) < 1e-4f);

    // 1.6 on 3024x1890 -> nearest exact 120th is 189/120 = 1.575 (1920x1200)
    const float s16 = verifyClean(1.6f, 3024, 1890);
    CHECK(std::fabs(s16 - 1.575f) < 1e-4f);

    // 2.5 on 3024x1890 -> clean valid divisor
    verifyClean(2.5f, 3024, 1890);

    // Invalid inputs fall back safely to 1.0
    CHECK(std::fabs(computeCleanScale(0.0f, 3024, 1890) - 1.0f) < 1e-4f);
    CHECK(std::fabs(computeCleanScale(-2.0f, 3024, 1890) - 1.0f) < 1e-4f);
    CHECK(std::fabs(computeCleanScale(2.0f, 0, 1890) - 1.0f) < 1e-4f);
}

void testDetectNotchRowsMockSysfs() {
    namespace fs = std::filesystem;
    const auto tmpRoot = fs::temp_directory_path() / "omarchy-notch-test-sysfs";
    fs::remove_all(tmpRoot);

    // 1. Sysfs cutout_geometry + notch present
    {
        const auto sysRoot  = tmpRoot / "case1" / "sys";
        const auto procRoot = tmpRoot / "case1" / "proc";
        const auto connDir  = sysRoot / "class" / "drm" / "card1-eDP-1";
        fs::create_directories(connDir);
        {
            std::ofstream(connDir / "notch") << "shown\n";
            std::ofstream(connDir / "cutout_geometry") << "3024 1964 1328 0 368 63 0 20 74\n";
        }
        auto res = detectNotchRows("eDP-1", sysRoot, procRoot);
        CHECK(res.supported);
        CHECK(res.notchRows == 74);
        CHECK(res.panelWidth == 3024);
        CHECK(res.panelHeight == 1964);
        CHECK(res.source == "sysfs_cutout_geometry");
    }

    // 2. Device-tree fallback when cutout_geometry is absent, but notch sysfs exists
    {
        const auto sysRoot  = tmpRoot / "case2" / "sys";
        const auto procRoot = tmpRoot / "case2" / "proc";
        const auto connDir  = sysRoot / "class" / "drm" / "card1-eDP-1";
        const auto aliasDir = procRoot / "device-tree" / "aliases";
        const auto dcpDir   = procRoot / "device-tree" / "soc" / "dcp@231c00000";
        fs::create_directories(connDir);
        fs::create_directories(aliasDir);
        fs::create_directories(dcpDir);
        {
            std::ofstream(connDir / "notch") << "shown\n";
            std::ofstream aliasFile(aliasDir / "dcp", std::ios::binary);
            const char aliasStr[] = "/soc/dcp@231c00000";
            aliasFile.write(aliasStr, sizeof(aliasStr)); // includes NUL

            std::ofstream dtFile(dcpDir / "apple,notch-height", std::ios::binary);
            const unsigned char be64[4] = {0x00, 0x00, 0x00, 0x40}; // 64
            dtFile.write(reinterpret_cast<const char*>(be64), 4);
        }
        auto res = detectNotchRows("eDP-1", sysRoot, procRoot);
        CHECK(res.supported);
        CHECK(res.notchRows == 64);
        CHECK(res.source == "device_tree");
    }

    // 3. Non-Apple / missing notch sysfs MUST NOT claim support
    {
        const auto sysRoot  = tmpRoot / "case3" / "sys";
        const auto procRoot = tmpRoot / "case3" / "proc";
        const auto connDir  = sysRoot / "class" / "drm" / "card0-eDP-1";
        fs::create_directories(connDir);
        auto res = detectNotchRows("eDP-1", sysRoot, procRoot);
        CHECK(!res.supported);
        CHECK(res.reason == "unsupported_kernel_or_panel");
    }

    // 4. Invalid connector name rejected
    {
        auto res = detectNotchRows("../etc/passwd", tmpRoot / "case1" / "sys", tmpRoot / "case1" / "proc");
        CHECK(!res.supported);
        CHECK(res.reason == "invalid_connector");
    }

    // 5. Omarchy /usr/share/omarchy-platform/display-cutouts.json Priority 3 fallback
    //    (covers all 6 MacBook notch + Dynamic Island panels when cutout_geometry & DT are absent)
    {
        const auto sysRoot     = tmpRoot / "case5" / "sys";
        const auto procRoot    = tmpRoot / "case5" / "proc";
        const auto connDir     = sysRoot / "class" / "drm" / "card1-eDP-1";
        const auto cutoutsPath = tmpRoot / "case5" / "display-cutouts.json";
        fs::create_directories(connDir);
        {
            std::ofstream(connDir / "notch") << "shown\n";
            std::ofstream(cutoutsPath) << R"({
              "panels": [
                { "connector": "eDP", "width": 3024, "height": 1964, "top": 64 },
                { "connector": "eDP", "width": 3024, "height": 1986, "top": 96 },
                { "connector": "eDP", "width": 3456, "height": 2234, "top": 64 },
                { "connector": "eDP", "width": 3472, "height": 2266, "top": 96 },
                { "connector": "eDP", "width": 2560, "height": 1664, "top": 56, "cutoutWidth": 320 },
                { "connector": "eDP", "width": 2880, "height": 1864, "top": 56 }
              ]
            })";
        }

        // 14" Pro notch: top=64 -> hardware 16:10 band = 74
        {
            auto res = detectNotchRows("eDP-1", sysRoot, procRoot, cutoutsPath, 3024, 1964);
            CHECK(res.supported);
            CHECK(res.notchRows == 74);
            CHECK(res.source == "platform_display_cutouts");
        }

        // 14" PROLED XDR Island: top=96 -> hardware 16:10 band = 96
        {
            auto res = detectNotchRows("eDP-1", sysRoot, procRoot, cutoutsPath, 3024, 1986);
            CHECK(res.supported);
            CHECK(res.notchRows == 96);
            CHECK(res.panelWidth == 3024);
            CHECK(res.panelHeight == 1986);
            CHECK(res.source == "platform_display_cutouts");
        }

        // 16" Pro notch: top=64 -> hardware 16:10 band = 74
        {
            auto res = detectNotchRows("eDP-1", sysRoot, procRoot, cutoutsPath, 3456, 2234);
            CHECK(res.supported);
            CHECK(res.notchRows == 74);
        }

        // 16" PROLED XDR Island: top=96 -> hardware 16:10 band = 96
        {
            auto res = detectNotchRows("eDP-1", sysRoot, procRoot, cutoutsPath, 3472, 2266);
            CHECK(res.supported);
            CHECK(res.notchRows == 96);
        }

        // 13" Air notch (with extra cutoutWidth field): top=56 -> hardware 16:10 band = 64
        {
            auto res = detectNotchRows("eDP-1", sysRoot, procRoot, cutoutsPath, 2560, 1664);
            CHECK(res.supported);
            CHECK(res.notchRows == 64);
        }

        // 15" Air notch: top=56 -> hardware 16:10 band = 64
        {
            auto res = detectNotchRows("eDP-1", sysRoot, procRoot, cutoutsPath, 2880, 1864);
            CHECK(res.supported);
            CHECK(res.notchRows == 64);
        }

        // External connector MUST NOT match eDP panel entries
        {
            auto matched = matchPlatformCutoutPanel("DP-1", 3024, 1964, cutoutsPath);
            CHECK(!matched.has_value());
        }

        // Without kernel notch sysfs, display-cutouts.json MUST NOT falsely claim support
        {
            const auto nonAppleSys = tmpRoot / "case3" / "sys";
            auto res = detectNotchRows("eDP-1", nonAppleSys, procRoot, cutoutsPath, 3024, 1964);
            CHECK(!res.supported);
            CHECK(res.reason == "unsupported_kernel_or_panel");
        }
    }

    fs::remove_all(tmpRoot);
}

void testStatePersistence() {
    namespace fs = std::filesystem;
    const auto tmpRoot   = fs::temp_directory_path() / "omarchy-notch-test-state";
    const auto stateFile = tmpRoot / "state.json";
    fs::remove_all(tmpRoot);

    CHECK(!loadPersistedEnabled(stateFile));
    CHECK(savePersistedEnabled(stateFile, true));
    CHECK(loadPersistedEnabled(stateFile));
    CHECK(savePersistedEnabled(stateFile, false));
    CHECK(!loadPersistedEnabled(stateFile));

    // Malformed content safely returns false
    {
        std::ofstream(stateFile) << "not json at all\n";
    }
    CHECK(!loadPersistedEnabled(stateFile));

    fs::remove_all(tmpRoot);
}

} // namespace

int main() {
    testParseCutoutGeometry();
    testMakeNotchFreeTwinAndComparison();
    testComputeCleanScale();
    testDetectNotchRowsMockSysfs();
    testStatePersistence();

    if (g_failures > 0) {
        std::cerr << g_failures << " test assertion(s) failed.\n";
        return 1;
    }

    std::cout << "All notch_math tests passed.\n";
    return 0;
}
