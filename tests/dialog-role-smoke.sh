#!/bin/bash
set -euo pipefail
wm=$(realpath "${1:?Usage: dialog-role-smoke.sh OPOSSUMWM}")
client=$(realpath "$(dirname "$0")/dialog-role-client.py")
log=$(mktemp -d);echo "$log";mkdir -m700 "$log/run"
export ROLE_QA="$log"
export XDG_RUNTIME_DIR="$log/run" XDG_CONFIG_HOME="$log/config"
pids=();trap 'kill "${pids[@]}" 2>/dev/null || true' EXIT
wait_for(){ for ((i=0;i<100;i++)); do if "$@";then return;fi;sleep .05;done;return 1; }
weston -B x11 --renderer=pixman --shell=kiosk-shell.so --width=1100 --height=740 --idle-time=0 --no-config --socket=host >"$log/host" 2>&1 & pids+=($!)
wait_for test -S "$XDG_RUNTIME_DIR/host"
WAYLAND_DISPLAY=host WLR_RENDERER=pixman "$wm" --nested --xwayland --startup 'printenv DISPLAY > "$ROLE_QA/display"' --no-animations --verbose >"$log/out" 2>"$log/wm" & pids+=($!)
wait_for grep -q '^WAYLAND_DISPLAY=' "$log/out"
export WAYLAND_DISPLAY=$(sed -n 's/^WAYLAND_DISPLAY=//p' "$log/out")
WAYLAND_DEBUG=client GDK_BACKEND=wayland python "$client" >"$log/app" 2>&1
# GTK4 creates an xdg-dialog object for the normal window, too.
grep -q get_xdg_dialog "$log/app"
grep -q 'mode tiled, 1084x724' "$log/wm"
grep -q 'mode floating' "$log/wm"
echo 'PASS: GTK4 dialog object does not float a main window; modal child floats'

special=$(realpath "$(dirname "$0")/special-dialog-client.py")
GDK_BACKEND=wayland python "$special" auth >"$log/auth" 2>&1
grep -q 'polkit-gnome-authentication-agent-1, mode floating' "$log/wm"
wait_for test -s "$log/display"
DISPLAY=$(cat "$log/display") GDK_BACKEND=x11 python "$special" steam >"$log/steam" 2>&1
grep -qi 'steam, mode floating' "$log/wm"
echo 'PASS: standalone authentication prompts and fixed-size Steam updaters float without transient hints'
