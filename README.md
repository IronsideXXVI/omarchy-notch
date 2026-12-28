# Omarchy Notch

Hardware-native runtime notch toggle for Apple Silicon MacBooks running [Omarchy](https://omarchy.org) (Hyprland + `appledrm` 7.3+).

Toggle your built-in display instantly between:

- **Full panel** (e.g., `3024×1964@120Hz` on 14" MacBook Pro) — uses the area beside the camera notch, ideal for videos and everyday tiled desktops with the notch-aware Omarchy bar.
- **Notch-free** (e.g., `3024×1890@120Hz`, exact `16:10`) — resizes the real display scanout flush below the notch and leaves the notch band completely off / pitch black in hardware, so true fullscreen apps, tiled windows, screenshots, and pointer movement never get stuck behind the notch.

## Highlights

- **True hardware pixel-off black strip** — uses Apple DCP's native notch-free twin scanout timing (`dst_y = notch_rows`), turning off the notch rows in hardware rather than faking it with a software overlay.
- **Zero flicker, zero modeset** — switches via the kernel's `apple_connector_mode_fastset()` path; the CRTC stays active and the display never blanks.
- **Zero root privileges at runtime** — runs entirely in user space via a lightweight Hyprland C++ plugin + Omarchy shell plugin (`ironsidexxvi.notch`) + `omarchy-notch` CLI.
- **Works everywhere (fullscreen or not)** — every app, fullscreen window, tiled workspace, screenshot, screen recording, and touch input sees the real resized display.
- **Automatic Omarchy bar adaptation** — `omarchy.bar` automatically collapses its notch floor and re-centers the clock in notch-free mode, then restores notch-aware layout in full mode.
- **Preserves 10-bit XDR/HDR & ProMotion VRR** — keeps `bitdepth=10`, `cm=hdr`, `vrr`, scale, and multi-monitor layout intact.

## Project Status

Currently at the architecture & specification stage. See [SPEC.md](SPEC.md) for the complete technical specification and [AGENTS.md](AGENTS.md) for development and verification guidelines.

## Planned Usage

```bash
omarchy-notch toggle           # Switch between full and notch-free display
omarchy-notch hide             # Resize screen below notch (notch strip off)
omarchy-notch show             # Restore full panel including notch area
omarchy-notch status --json    # Machine-readable display & notch status
omarchy-notch doctor           # Verify kernel, Hyprland ABI, and plugin health
omarchy-notch rebuild          # Rebuild Hyprland plugin after a Hyprland upgrade
```

Suggested keybinding (`~/.config/hypr/bindings.lua`):

```lua
o.bind("SUPER + ALT + N", "Toggle display notch", "omarchy-notch toggle")
```

## License

MIT — see [LICENSE](LICENSE).
