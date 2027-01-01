# Omarchy Notch — Agent & Dev Guide

Start by reading [`SPEC.md`](SPEC.md) in full before writing code. It documents the verified kernel (`appledrm` 7.3+), Aquamarine `0.16.0`, Hyprland `0.57.2`, and Omarchy shell mechanics, including the exact traps to avoid.

## Git & Branching Workflow

- Long-lived branches: `dev` (default active integration branch) and `prod` (stable release branch).
- Start new work on a branch off `dev` (`feat/<name>`, `fix/<name>`, `chore/<name>`), push as you go, and open a PR targeting `dev`.
- Promote verified releases from `dev` -> `prod` only after explicit user confirmation.
- Never commit build artifacts (`build/`, `*.so`, `*.o`), temporary preview screenshots (`*.png` except `preview.png`), or secrets.

## Dev vs. Installed Copies

- Make all edits in this repository (`~/Projects/omarchy-notch`), never directly in `~/.config/omarchy/plugins/ironsidexxvi.notch` or `~/.local/share/omarchy-notch/`.
- **Do not symlink** `~/.config/omarchy/plugins/ironsidexxvi.notch` to this repository. `omarchy plugin validate` rejects symlinks, which breaks `omarchy plugin update`.
- Follow the `omarchy` and `omarchy-make-plugin` skills for all Omarchy shell QML, i18n, UI safety, and Hyprland config interactions.
- **Never edit anything under `/usr/share/omarchy/`**.

## Key Invariants

1. **No root at runtime:** Normal `toggle` / `hide` / `show` / `status` must never invoke `sudo` or `pkexec`, and must never write `/sys/class/drm/.../notch`.
2. **No Hyprland `modeline` string for switching:** Hyprland 0.57.2's `Parser.cpp` truncates floating-point MHz clocks into `uint32_t` before multiplying by 1000, which fails `appledrm`'s exact-clock `dcp_notch_mode_known()` check. Always construct the exact `drmModeModeInfo` in C++ (`clock` preserved in kHz) inside `hypr-plugin/`.
3. **Zero hardcoding of resolutions or notch/island heights:** Always read `notch_rows` dynamically from sysfs (`cutout_geometry`) / device-tree (`apple,notch-height`) / Omarchy's `/usr/share/omarchy-platform/display-cutouts.json` (16:10 hardware band fallback, gated behind kernel `notch` sysfs) and derive the twin mode from the monitor's live `SOutputMode::modeInfo`.
4. **Preserve display capabilities:** Never drop `bitdepth=10`, `cm=hdr`/`dp3`/`edid`, `vrr`, transform, or multi-monitor positions. Preserve and restore user scale cleanly without triggering Hyprland's invalid-scale warning toast.
5. **Qt 6.12 & QML UI safety:** Qualify `qs.Commons` (`Commons.Translations`, etc.), keep all user-facing strings in `i18n/en.json`, and neutralize markup (`Model.sanitizePlainText`) before passing dynamic strings to shared sinks (OSD / notifications).
6. **Non-Apple / non-cutout safety:** On machines without a supported Apple notch or Dynamic Island panel, the plugin and CLI must degrade gracefully (clear status message, zero crashes, zero monitor changes, zero notifications).

## Verification Commands

Run before opening a PR (once implemented):

```bash
# 1. Build C++ Hyprland plugin & run C++ unit tests
cmake -S hypr-plugin -B hypr-plugin/build -DCMAKE_BUILD_TYPE=Release
cmake --build hypr-plugin/build
ctest --test-dir hypr-plugin/build --output-on-failure

# 2. Run JS/CLI unit tests
node --test tests/*.test.js
bash tests/cli.test.sh

# 3. Validate Omarchy shell service plugin
omarchy plugin validate .

# 4. Validate Hyprland config if any ~/.config/hypr/*.lua file was touched
hyprctl reload && hyprctl configerrors
```
