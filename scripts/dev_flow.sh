#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT_DIR"

ACTION="${1:-start}"

if [[ -z "${XDG_RUNTIME_DIR:-}" || ! -d "${XDG_RUNTIME_DIR:-}" ]]; then
  export XDG_RUNTIME_DIR="/tmp/xdg-runtime-$UID"
  mkdir -p "$XDG_RUNTIME_DIR"
  chmod 700 "$XDG_RUNTIME_DIR" || true
fi

export XM_BRIDGE_JSON="${XM_BRIDGE_JSON:-$ROOT_DIR/web-runtime/snapshot.json}"
export XM_BRIDGE_REFRESH_MS="${XM_BRIDGE_REFRESH_MS:-40}"
export XM_BRIDGE_HTTP_ENABLED="${XM_BRIDGE_HTTP_ENABLED:-1}"
export XM_BRIDGE_HTTP_PORT="${XM_BRIDGE_HTTP_PORT:-8087}"
export XM_BRIDGE_SOCKET="${XM_BRIDGE_SOCKET:-/tmp/xm_hypr_shell_bridge.sock}"
export XM_BRIDGE_STREAM_SOCKET="${XM_BRIDGE_STREAM_SOCKET:-/tmp/xm_hypr_shell_bridge_stream.sock}"
export XM_QUICKSHELL_STATE="${XM_QUICKSHELL_STATE:-${XDG_STATE_HOME:-$HOME/.local/state}/xm-hypr-shell/quickshell-state.json}"

BRIDGE_PID_FILE="/tmp/xm_bridge.pid"
BRIDGE_LOG="/tmp/xm_bridge.log"
QS_LOG="/tmp/xm_quickshell.log"
QS_PATH="$ROOT_DIR/quickshell/shell.qml"

need_cmd() {
  if ! command -v "$1" >/dev/null 2>&1; then
    echo "[xm] missing command: $1"
    exit 1
  fi
}

print_status() {
  echo "[xm] quickshell instances"
  quickshell list --all || true
  echo
  echo "[xm] processes"
  ps -eo pid,ppid,etimes,cmd | rg "xm_bridge|quickshell" || true
}

stop_all() {
  quickshell kill --path "$QS_PATH" >/dev/null 2>&1 || true
  pkill -f 'quickshell --path .*/xm-hypr-shell/quickshell/shell.qml' >/dev/null 2>&1 || true
  pkill -f '/xm-hypr-shell/build/xm_bridge' >/dev/null 2>&1 || true
  rm -f "$BRIDGE_PID_FILE"
}

start_all() {
  need_cmd quickshell
  need_cmd rg

  cmake --build build -j >/dev/null
  stop_all

  echo "[xm] starting xm_bridge"
  setsid nohup "$ROOT_DIR/build/xm_bridge" >"$BRIDGE_LOG" 2>&1 < /dev/null &
  echo $! > "$BRIDGE_PID_FILE"

  sleep 0.4

  echo "[xm] starting quickshell"
  quickshell --path "$QS_PATH" --daemonize --no-duplicate >"$QS_LOG" 2>&1

  sleep 0.6
  print_status
}

show_logs() {
  echo "[xm] bridge log"
  sed -n '1,120p' "$BRIDGE_LOG" 2>/dev/null || true
  echo
  echo "[xm] quickshell log"
  sed -n '1,120p' "$QS_LOG" 2>/dev/null || true
}

case "$ACTION" in
  start)
    start_all
    ;;
  stop)
    stop_all
    print_status
    ;;
  restart)
    start_all
    ;;
  status)
    print_status
    ;;
  logs)
    show_logs
    ;;
  *)
    echo "usage: $0 {start|stop|restart|status|logs}"
    exit 1
    ;;
esac
