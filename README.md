# Omarchy Notch

Hardware-native fullscreen notch & Dynamic Island toggle for Apple Silicon MacBooks running [Omarchy](https://omarchy.org) (Hyprland + Linux 7.3+ `appledrm`).

On the normal desktop (whenever the cutout-aware Omarchy top bar is showing), your display stays at its native full resolution. When you enter **true fullscreen** (`Super+F`), you can toggle instantly between:

- **Full panel** (e.g., `3024×1964@120Hz` on 14" MacBook Pro, `3024×1986` on 14" PROLED XDR) — ideal for videos and games.
- **Notch-free (`16:10`)** (e.g., `3024×1890@120Hz`) — resizes the real display scanout flush below the notch or Dynamic Island and leaves the cutout band completely off / pitch black in hardware, so fullscreen app headers, tab bars, and toolbars never hide behind the camera housing.

Your toggle preference persists across fullscreen transitions and reboots: exiting fullscreen (back to tiled or switching workspaces) seamlessly returns to the full panel while keeping your preference enabled, and re-entering fullscreen automatically re-engages notch-free mode without toggling again.

## Supported Devices & Automatic Sizing

`omarchy-notch` **never hardcodes resolutions or cutout heights**. On every machine it detects the exact hardware scanout band (`notch_rows`) automatically in order:

1. Kernel `appledrm` sysfs `/sys/class/drm/card*-eDP-*/cutout_geometry` (covers both notches and Dynamic Islands, including future panels).
2. Device-tree `/proc/device-tree/.../apple,notch-height`.
3. Omarchy's platform cutout catalog (`/usr/share/omarchy-platform/display-cutouts.json` from `omarchy-mac`, deriving the exact `16:10` hardware band when kernel `notch` fastset support is present).

Supported Apple Silicon MacBooks (Linux 7.3+ `appledrm`):
- 14" & 16" MacBook Pro with notch (M1–M5: `3024×1964` → `3024×1890`, `3456×2234` → `3456×2160`)
- 14" & 16" MacBook Pro with Dynamic Island / PROLED XDR (`3024×1986` → `3024×1890`, `3472×2266` → `3472×2170`)
- 13" & 15" MacBook Air with notch (`2560×1664` → `2560×1600`, `2880×1864` → `2880×1800`)

**Unsupported hardware safety:** On x86 machines, Intel Macs, Mac mini/Studio, Touch Bar / non-cutout MacBooks, or kernels without `appledrm` 7.3+ runtime notch support, the plugin stays completely idle — zero mode changes, zero notifications, zero crashes (`omarchy-notch status` exits with code `3`).

## Highlights

- **Fullscreen-only, sticky preference** — toggleable only while in true fullscreen; automatically engages whenever you enter fullscreen if enabled, and restores the full panel whenever the bar is visible (persisted in `~/.local/state/omarchy-notch/state.json`).
- **True hardware pixel-off black strip** — uses Apple DCP's native notch-free twin scanout timing (`dst_y = notch_rows`), turning off the cutout rows in hardware rather than faking it with a software overlay.
- **Zero flicker, zero modeset** — switches via the kernel's `apple_connector_mode_fastset()` path; the CRTC stays active and the display never blanks.
- **Zero root privileges at runtime** — runs entirely in user space via a lightweight Hyprland C++ plugin (`omarchy-notch-hypr.so`) + headless Omarchy shell service (`ironsidexxvi.notch`) + `omarchy-notch` CLI.
- **Preserves 10-bit XDR/HDR & ProMotion VRR** — keeps `bitdepth=10`, `cm=hdr`/`dp3`, `vrr`, scale, and multi-monitor layout intact.
- **Self-healing across Hyprland upgrades** — `hypr/notch.lua` checks Hyprland ABI compatibility before loading and automatically triggers `omarchy-notch rebuild` using staged sources in `~/.local/share/omarchy-notch/src/` (even if you delete the cloned repo).

## Prerequisites

- [Omarchy](https://omarchy.org) on an Apple Silicon MacBook with Linux 7.3+ (`appledrm` exposing `/sys/class/drm/card*-eDP-*/notch`) and Hyprland 0.57+
- Build & CLI tools (usually already installed on Omarchy):
  ```bash
  sudo pacman -S --needed cmake base-devel pkgconf jq hyprland aquamarine libdrm lua
  ```

## Installation

```bash
git clone https://github.com/IronsideXXVI/omarchy-notch.git
cd omarchy-notch
./tools/install.sh --keybind      # Build & install plugin, CLI, loader, shell service, and SUPER + ALT + N binding
```

*(Omit `--keybind` if you prefer to configure your own shortcut in `~/.config/hypr/bindings.lua`. You can safely remove the cloned directory afterward — `omarchy-notch rebuild` and `omarchy-notch uninstall` are self-contained.)*

To uninstall cleanly (including removing the `--keybind` entry if added):

```bash
omarchy-notch uninstall
```

## Usage

```bash
omarchy-notch toggle           # Toggle notch-free mode (only in true fullscreen)
omarchy-notch hide             # Enable notch-free mode in fullscreen (aliases: crop, notch-free)
omarchy-notch show             # Restore full panel mode (alias: full)
omarchy-notch status           # Human-readable display, fullscreen, & notch status
omarchy-notch status --json    # Machine-readable JSON status
omarchy-notch doctor           # Verify kernel, Hyprland ABI, loader, and shell service health
omarchy-notch rebuild          # Rebuild & reload Hyprland plugin after a Hyprland upgrade
```

Hyprland IPC & Lua interfaces:

- `hyprctl notch <toggle|hide|show|status> [monitor]`
- `hyprctl -j notch status [monitor]`
- `hl.plugin.notch.toggle()`, `hl.plugin.notch.hide()`, `hl.plugin.notch.show()`, `hl.plugin.notch.status()`
- `omarchy-shell ironsidexxvi.notch <toggle|hide|show|status|ping>`

Keybinding (`~/.config/hypr/bindings.lua`):

```lua
o.bind("SUPER + ALT + N", "Toggle display notch", "omarchy-notch toggle")
```

## Development & Verification

See [SPEC.md](SPEC.md) for the technical architecture and [AGENTS.md](AGENTS.md) for invariants and verification commands:

```bash
# C++ Hyprland plugin & unit tests
cmake -S hypr-plugin -B hypr-plugin/build -DCMAKE_BUILD_TYPE=Release
cmake --build hypr-plugin/build
ctest --test-dir hypr-plugin/build --output-on-failure

# JS model & CLI tests
node --test tests/*.test.js
bash tests/cli.test.sh

# Omarchy shell service validation
omarchy plugin validate .
```

## License

MIT — see [LICENSE](LICENSE).
