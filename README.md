# xm-hypr-shell

Toy project for Hyprland desktop customization:
- interactive background runtime (scaffold)
- pet visibility state machine (background/overlay)
- occlusion-based auto pop-out with hysteresis
- optional QuickShell extension hook for post-click sub-interactions

## Build

```bash
cmake -S . -B build
cmake --build build -j
```

## Test

```bash
ctest --test-dir build --output-on-failure
```

## Run demo

```bash
./build/shell_pet
```

## Dev flow

```bash
./scripts/dev_flow.sh start
```

Common commands:

```bash
./scripts/dev_flow.sh start
./scripts/dev_flow.sh stop
./scripts/dev_flow.sh restart
./scripts/dev_flow.sh status
./scripts/dev_flow.sh logs
```

This flow always tries to kill stale `xm_bridge` / `quickshell` instances for this project before relaunching, so development restarts stay single-instance and predictable.

Then open `http://127.0.0.1:8087` if you want the web runtime.

This starts:
- `xm_bridge`: runs as a single-process local hub
- Unix domain socket broadcast bus for native subscribers
- localhost HTTP runtime serving `web-runtime/`
- SSE stream at `/events` for browser subscribers
- optional JSON mirror at `web-runtime/snapshot.json` for compatibility/debugging

Quick verify:

```bash
XM_BRIDGE_REFRESH_MS=80 ./build/xm_bridge
curl -N http://127.0.0.1:8087/events
```

## Compatibility entrypoints

```bash
./scripts/run_quickshell.sh
./scripts/run_web_runtime.sh
```

Both commands now forward to `./scripts/dev_flow.sh start`.

## Feature flags

- `XM_ENABLE_VULKAN=ON`: use Vulkan backend compile path (currently stub backend name + interface).
- `XM_ENABLE_QUICKSHELL=ON`: compile with QuickShell integration switch.
- `XM_ENABLE_WAYLAND=ON`: compile with real Wayland layer-shell runtime (default ON when `wayland-client` is found).
- `XM_QUICKSHELL_ENABLE=1`: runtime opt-in for QuickShell extension in fail-open mode.
- `XM_DEBUG_WAYLAND=1`: print Wayland runtime init failure points.
- `XM_RUN_FOREVER=1`: keep process running instead of short demo loop.
- `XM_FORCE_OVERLAY=1`: force pet into overlay mode for visibility debugging.
- `XM_FORCE_DEMO_SNAPSHOT=1`: ignore live `hyprctl` clients and use built-in demo snapshot.
- `XM_VISUAL_DEBUG=1`: draw high-alpha debug background tint.
- `XM_BG_LAYER=bottom|top`: temporarily move `xm-bg` out of background layer for visibility checks.
- `XM_BG_OPAQUE=1`: make background fully opaque for debug confirmation.
- `XM_PET_PIN_MONITOR_ID=<id>`: hard-pin pet overlay to a monitor id.
- `XM_BRIDGE_JSON=<path>`: compatibility JSON mirror output path (default `web-runtime/snapshot.json`).
- `XM_BRIDGE_JSON_ENABLED=0|1`: enable/disable JSON mirror writes (default `1`).
- `XM_BRIDGE_REFRESH_MS=<ms>`: bridge refresh interval in ms (default `40`).
- `XM_BRIDGE_SOCKET=<path>`: Unix `SOCK_SEQPACKET` path for native subscriber broadcast (default `/tmp/xm_hypr_shell_bridge.sock`).
- `XM_BRIDGE_STREAM_SOCKET=<path>`: Unix `SOCK_STREAM` compatibility path for QuickShell / line-delimited subscribers (default `/tmp/xm_hypr_shell_bridge_stream.sock`).
- `XM_BRIDGE_SOCKET_ENABLED=0|1`: enable/disable Unix broadcast bus (default `1`).
- `XM_BRIDGE_STREAM_SOCKET_ENABLED=0|1`: enable/disable Unix stream compatibility socket (default `1`).
- `XM_BRIDGE_HTTP_ENABLED=0|1`: enable/disable localhost HTTP + SSE runtime (default `1`).
- `XM_BRIDGE_HTTP_PORT=<port>`: localhost HTTP port (default `8087`).
- `XM_SHOW_PROJECTION_DEBUG=1`: show monitor-local window projection rectangles in QuickShell background surfaces. Default off.

Example:

```bash
cmake -S . -B build -DXM_ENABLE_VULKAN=ON -DXM_ENABLE_QUICKSHELL=ON
cmake --build build -j
XM_QUICKSHELL_ENABLE=1 ./build/shell_pet
```

## Notes

- If running under Hyprland (`HYPRLAND_INSTANCE_SIGNATURE` is present), the app tries `hyprctl -j` snapshots first.
- If snapshot data is unavailable, demo fallback snapshots are used.
- Layer-shell protocol client code is vendored in `third_party/protocols/` (`wlr-layer-shell` + generated `xdg-shell` support symbols).
- Runtime now creates per-output layers for multi-monitor sessions.
- Default background fill is fully transparent (won't cover app windows unless debug env flags are set).
- Only one pet instance exists globally; it is always shown in overlay on one monitor at a time.
- Overlay marker color changes when desktop is visible to make state transitions obvious.
- In current always-overlay mode, escape behavior is disabled and overlay position is clamped to monitor bounds.
- Mouse interactions on pet overlay:
  - Hover: color + shape change
  - Left drag: move pet (clamped inside monitor bounds)
  - Left click: emits `left-click` interaction hook
  - Right click: toggles alternate style and emits `right-click` interaction hook
