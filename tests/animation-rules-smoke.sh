#!/usr/bin/env bash
set -Eeuo pipefail
wm=$(realpath "${1:?Usage: xvfb-run ... animation-rules-smoke.sh OPOSSUMWM}")
log=$(mktemp -d)
mkdir -m700 "$log/run"
export XDG_RUNTIME_DIR="$log/run" XDG_CONFIG_HOME="$log/config"
pids=()
cleanup() {
    local result=$?
    trap - EXIT
    kill "${pids[@]}" 2>/dev/null || true
    if (( result == 0 )); then rm -rf "$log"; else echo "Animation logs saved in $log" >&2; fi
    exit "$result"
}
trap cleanup EXIT
wait_for() {
    for ((i=0; i<100; ++i)); do if "$@"; then return; fi; sleep .05; done
    return 1
}
cat >"$log/config.toml" <<'TOML'
[theme]
background = "#010203"
[decoration]
border_size = 0
shadows = false
[animations.window]
style = "scale"
duration_ms = 1000
[animations.workspace]
style = "slide-fade"
duration_ms = 600
[[rules]]
app_id = "proof.disabled"
floating = true
width = 400
height = 240
x = 100
y = 100
[rules.animations]
enabled = false
[[rules]]
app_id = "proof.enabled"
floating = true
width = 400
height = 240
x = 100
y = 100
[rules.animations.window_close]
duration_ms = 1400
TOML
weston -B x11 --renderer=pixman --shell=kiosk-shell.so --width=1100 --height=740 --idle-time=0 --no-config --socket=host >"$log/weston" 2>&1 &
pids+=($!)
wait_for test -S "$XDG_RUNTIME_DIR/host"
WAYLAND_DISPLAY=host WLR_RENDERER=pixman "$wm" --nested --verbose --config "$log/config.toml" >"$log/wm.out" 2>"$log/wm.log" &
pids+=($!)
wait_for grep -q '^WAYLAND_DISPLAY=' "$log/wm.out"
export WAYLAND_DISPLAY
WAYLAND_DISPLAY=$(sed -n 's/^WAYLAND_DISPLAY=//p' "$log/wm.out")
check_pixel() {
    grim -t ppm "$log/check.ppm"
    python - "$log/check.ppm" "$1" "$2" "$3" <<'PY'
from pathlib import Path
import sys
_, size, _, raw = Path(sys.argv[1]).read_bytes().split(b'\n', 3)
width, height = map(int, size.split())
x, y = int(sys.argv[2]), int(sys.argv[3])
offset = 3 * (y * width + x)
assert raw[offset:offset+3].hex() == sys.argv[4], raw[offset:offset+3].hex()
PY
}
for app in disabled enabled; do
    foot -c /dev/null -a "proof.$app" -o colors-dark.background=dd3300 sleep infinity >"$log/$app.log" 2>&1 &
    client=$!
    pids+=("$client")
    wait_for grep -q "Mapped proof.$app" "$log/wm.log"
    sleep .06
    if [[ $app == disabled ]]; then check_pixel 110 200 dd3300; else check_pixel 110 200 010203; fi
    sleep 1.1
    check_pixel 110 200 dd3300
    kill "$client"
    wait "$client" || true
    sleep .1
    if [[ $app == disabled ]]; then
        if grep -q 'Retained .*animation event 1$' "$log/wm.log"; then exit 1; fi
        check_pixel 300 220 010203
    else
        wait_for grep -q 'Retained .*animation event 1$' "$log/wm.log"
        check_pixel 300 220 dd3300
        sleep 1.5
        check_pixel 300 220 010203
    fi
done
echo 'PASS: per-app effects disable opening and closing, while another app retains both animations'
