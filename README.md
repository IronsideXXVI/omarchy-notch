# Omarchy Notch

Hardware-native fullscreen notch toggle for Apple Silicon MacBooks running [Omarchy](https://omarchy.org) (Hyprland + `appledrm` 7.3+).

On the normal desktop (whenever the notch-aware Omarchy top bar is showing), your display stays at its native full resolution. When you enter **true fullscreen** (`Super+F`), you can toggle instantly between:

- **Full panel** (e.g., `3024×1964@120Hz` on 14" MacBook Pro) — ideal for videos and games.
- **Notch-free** (e.g., `3024×1890@120Hz`, exact `16:10`) — resizes the real display scanout flush below the notch and leaves the notch band completely off / pitch black in hardware, so fullscreen app headers, tab bars, and toolbars never hide behind the camera notch.

Your toggle setting stays active across fullscreen transitions and reboots: leaving fullscreen (back to tiled or switching workspaces) seamlessly returns to the normal full panel while keeping the setting enabled, and re-entering fullscreen automatically re-engages notch-free mode without toggling again.

## Highlights

- **Fullscreen-only, sticky preference** — toggleable only while in true fullscreen; automatically engages whenever you enter fullscreen if enabled, and returns to normal full panel whenever the bar is showing (persisted in `~/.local/state/omarchy-notch/state.json`).
- **True hardware pixel-off black strip** — uses Apple DCP's native notch-free twin scanout timing (`dst_y = notch_rows`), turning off the notch rows in hardware rather than faking it with a software overlay.
- **Zero flicker, zero modeset** — switches via the kernel's `apple_connector_mode_fastset()` path; the CRTC stays active and the display never blanks.
- **Zero root privileges at runtime** — runs entirely in user space via a lightweight Hyprland C++ plugin (`omarchy-notch-hypr.so`) + headless Omarchy shell service (`ironsidexxvi.notch`) + `omarchy-notch` CLI.
- **Preserves 10-bit XDR/HDR & ProMotion VRR** — keeps `bitdepth=10`, `cm=hdr`, `vrr`, scale, and multi-monitor layout intact.
- **Config-reload safe** — `hyprctl reload` preserves notch-free mode while in fullscreen, and `hypr/notch.lua` checks Hyprland ABI compatibility before loading.

## Installation

```bash
./tools/install.sh --keybind      # Build & install plugin, CLI, loader, shell service, and SUPER + ALT + N binding
```

To uninstall cleanly:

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
