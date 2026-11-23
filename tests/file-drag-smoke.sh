#!/bin/bash
set -euo pipefail
wm=$(realpath "${1:?Usage: file-drag-smoke.sh OPOSSUMWM}")
client=$(realpath "$(dirname "$0")/file-drag-client.py")
log=$(mktemp -d)
echo "$log"
mkdir -m700 "$log/run"
export XDG_RUNTIME_DIR="$log/run" XDG_CONFIG_HOME="$log/config" DND_QA="$log"
pids=()
trap 'kill "${pids[@]}" 2>/dev/null || true' EXIT
wait_for() { for ((i=0;i<100;++i)); do if "$@"; then return; fi; sleep .06; done; return 1; }
weston -B x11 --renderer=pixman --shell=kiosk-shell.so --width=1100 --height=740 --idle-time=0 --no-config --socket=host >"$log/weston" 2>&1 &
pids+=($!)
wait_for test -S "$XDG_RUNTIME_DIR/host"
cat >"$log/config.toml" <<'TOML'
[[rules]]
title = "DnD source"
floating = true
width = 300
height = 200
x = 50
y = 100
[[rules]]
title = "DnD target"
floating = true
width = 300
height = 200
x = 550
y = 100
TOML
WAYLAND_DISPLAY=host WLR_RENDERER=pixman "$wm" --nested --no-animations --verbose --config "$log/config.toml" >"$log/wm.out" 2>"$log/wm.log" &
pids+=($!)
wait_for grep -q '^WAYLAND_DISPLAY=' "$log/wm.out"
export WAYLAND_DISPLAY
WAYLAND_DISPLAY=$(sed -n 's/^WAYLAND_DISPLAY=//p' "$log/wm.out")
WAYLAND_DEBUG=client GDK_BACKEND=wayland python "$client" source >"$log/source" 2>&1 &
pids+=($!)
WAYLAND_DEBUG=client GDK_BACKEND=wayland python "$client" target >"$log/target" 2>&1 &
pids+=($!)
wait_for grep -q 'at 50,100' "$log/wm.log"
wait_for grep -q 'at 550,100' "$log/wm.log"
sleep .5
win=$(xdotool search --onlyvisible --class weston | head -n1)
xdotool windowfocus "$win" mousemove --window "$win" 200 200 mousedown 1 sleep .1
for x in 220 260 350 450 550 650 700; do xdotool mousemove --window "$win" "$x" 200; sleep .08; done
xdotool mouseup 1
wait_for test -s "$log/received"
grep -Fxq "file://$log/sample.zip" "$log/received"
echo 'PASS: separate Wayland apps transfer a ZIP file URI through drag-and-drop'
