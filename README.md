# Omarchy Notch

Hardware-native runtime notch toggle for Apple Silicon MacBooks running [Omarchy](https://omarchy.org) (Hyprland + `appledrm` 7.3+).

Toggle your built-in display instantly between:

- **Full panel** (e.g., `3024×1964@120Hz` on 14" MacBook Pro) — uses the area beside the camera notch, ideal for videos and everyday tiled desktops with the notch-aware Omarchy bar.
- **Notch-free** (e.g., `3024×1890@120Hz`, exact `16:10`) — resizes the real display scanout flush below the notch and leaves the notch band completely off / pitch black in hardware, so true fullscreen apps, tiled windows, screenshots, and pointer movement never get stuck behind the notch.

## Highlights

- **True hardware pixel-off black strip** — uses Apple DCP's native notch-free twin scanout timing (`dst_y = notch_rows`), turning off the notch rows in hardware rather than faking it with a software overlay.
- **Zero flicker, zero modeset** — switches via the kernel's `apple_connector_mode_fastset()` path; the CRTC stays active and the display never blanks.
- **Zero root privileges at runtime** — runs entirely in user space via a lightweight Hyprland C++ plugin (`omarchy-notch-hypr.so`) + Omarchy shell plugin (`ironsidexxvi.notch`) + `omarchy-notch` CLI.
- **Works everywhere (fullscreen or not)** — every app, fullscreen window, tiled workspace, screenshot, screen recording, and touch input sees the real resized display.
- **Automatic Omarchy bar adaptation** — `omarchy.bar` automatically collapses its notch floor and re-centers the clock in notch-free mode, then restores notch-aware layout in full mode.
- **Preserves 10-bit XDR/HDR & ProMotion VRR** — keeps `bitdepth=10`, `cm=hdr`, `vrr`, scale, and multi-monitor layout intact.
- **Config-reload safe** — `hyprctl reload` preserves notch-free mode when active, and `hypr/notch.lua` checks Hyprland ABI compatibility before loading.

## Installation

```bash
./tools/install.sh                # Build & install Hyprland plugin, CLI, loader, and shell plugin
./tools/install.sh --bar          # Also place the Display Notch widget on the right side of the bar
./tools/install.sh --keybind      # Also add SUPER + ALT + N to ~/.config/hypr/bindings.lua
```

To uninstall cleanly:

```bash
omarchy-notch uninstall
```

## Usage

```bash
omarchy-notch toggle           # Switch between full and notch-free display
omarchy-notch hide             # Resize screen below notch (aliases: crop, notch-free)
omarchy-notch show             # Restore full panel including notch area (alias: full)
omarchy-notch status           # Human-readable display & notch status
omarchy-notch status --json    # Machine-readable JSON status
omarchy-notch doctor           # Verify kernel, Hyprland ABI, loader, and shell plugin health
omarchy-notch rebuild          # Rebuild & reload Hyprland plugin after a Hyprland upgrade
```

Hyprland IPC & Lua interfaces:

- `hyprctl notch <toggle|hide|show|status> [monitor]`
- `hyprctl -j notch status [monitor]`
- `hl.plugin.notch.toggle()`, `hl.plugin.notch.hide()`, `hl.plugin.notch.show()`, `hl.plugin.notch.status()`
- `omarchy-shell ironsidexxvi.notch <toggle|hide|show|status|ping>`

Suggested keybinding (`~/.config/hypr/bindings.lua`):

```lua
o.bind("SUPER + ALT + N", "Toggle display notch", "omarchy-notch toggle")
```

## Development & Verification

See [SPEC.md](SPEC.md) for the complete technical specification and [AGENTS.md](AGENTS.md) for invariants and verification commands:

```bash
# C++ Hyprland plugin & unit tests
cmake -S hypr-plugin -B hypr-plugin/build -DCMAKE_BUILD_TYPE=Release
cmake --build hypr-plugin/build
ctest --test-dir hypr-plugin/build --output-on-failure

# JS model & CLI tests
node --test tests/*.test.js
bash tests/cli.test.sh

# Omarchy shell plugin validation & preview renders
omarchy plugin validate .
omarchy agent look plugin .
omarchy agent look plugin . --set notchHidden=true
```

## License

MIT — see [LICENSE](LICENSE).
