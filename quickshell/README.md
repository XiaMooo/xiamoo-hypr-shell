# QuickShell Unified Scaffold

This directory is the new shell-unification entry.

## Goal

- Keep C++ core runtime (`pet-core`, `hypr-bridge`) independent.
- Move shell-facing UX composition to QuickShell/QML.
- Keep integration fail-open: no hard dependency from core to QuickShell.

## Current scaffold

- `shell.qml`: `ShellRoot + Variants + PanelWindow + WlrLayershell` per-screen surfaces.
- `components/PetLayer.qml`: renders per-monitor client slices and single-pet visibility mapping.
- `scripts/snapshot.js`: snapshot parse/normalize + monitor intersection helper.

## Run

```bash
./scripts/run_quickshell.sh
```

Required:

- `quickshell` installed and in `$PATH`
- Hyprland session for live `hyprctl -j` snapshot

## Next increments

1. Split background/overlay into dedicated surfaces and explicit z-policy.
2. Introduce global single-pet routing across per-monitor surfaces.
3. Move drag/click/obstacle interaction into QML + C++ IPC command path.
4. Merge bar/notification/launcher modules into the same shell entry.
