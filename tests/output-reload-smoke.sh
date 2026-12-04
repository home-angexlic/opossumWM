#!/usr/bin/env bash
# Run under xvfb-run; verifies actual compositor file watching without SIGHUP.
set -euo pipefail
wm=$(realpath "$1")
tmp=$(mktemp -d)
export XDG_RUNTIME_DIR="$tmp/runtime"
mkdir -m 700 "$XDG_RUNTIME_DIR"
unset WAYLAND_SOCKET
host= child=
cleanup() {
 for pid in "$child" "$host"; do if [[ -n $pid ]]; then kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; fi; done
 if [[ ${success:-0} == 1 ]]; then rm -rf "$tmp"; else echo "Logs: $tmp"; fi
}
trap cleanup EXIT
wait_for() {
 for ((i=0;i<80;i++)); do if eval "$1"; then return; fi; sleep .1; done
 cat "$tmp/wm.log"; return 1
}
weston -B x11 --renderer=pixman --shell=kiosk-shell.so --width=800 --height=600 --idle-time=0 --no-config --socket=reload-host --log="$tmp/weston.log" >"$tmp/host.log" 2>&1 &
host=$!
wait_for 'test -S "$XDG_RUNTIME_DIR/reload-host"'
printf '[outputs."WL-1"]\nscale=1.0\nx=0\ny=0\n' > "$tmp/config.toml"
WAYLAND_DISPLAY=reload-host WLR_RENDERER=pixman "$wm" --nested --config "$tmp/config.toml" >"$tmp/wm.log" 2>&1 &
child=$!
wait_for 'grep -q WAYLAND_DISPLAY= "$tmp/wm.log"'
socket=$(sed -n 's/^WAYLAND_DISPLAY=//p' "$tmp/wm.log" | head -1)
helper="$(dirname "$wm")/opossumwm-outputs"
export WAYLAND_DISPLAY="$socket"
printf '[outputs."WL-1"]\nscale=1.25\nx=0\ny=0\n' > "$tmp/config.toml"
wait_for 'grep -q "Applied monitor settings on WL-1: .*scale 1.250" "$tmp/wm.log"'
"$helper" > "$tmp/outputs"
grep -q '^scale = 1.250' "$tmp/outputs"
printf '[outputs."WL-1"]\nscale=1.0\nrotation=90\nx=0\ny=0\n' > "$tmp/config.toml"
wait_for 'grep -q "Applied monitor settings on WL-1: .*scale 1.000" "$tmp/wm.log"'
"$helper" > "$tmp/outputs"
grep -q '^rotation = 90' "$tmp/outputs"
printf '[outputs."WL-1"]\nscale=1.0\nx=0\ny=0\n' > "$tmp/config.toml"
wait_for 'test $(grep -c "Applied monitor settings on WL-1" "$tmp/wm.log") -eq 3'
"$helper" > "$tmp/outputs"
! grep -q '^rotation' "$tmp/outputs"
! grep -q 'Unable to commit a frame\|Monitor update failed' "$tmp/wm.log"
kill -0 "$child"
success=1
echo 'PASS: rendered output transactions reload scale and rotation in a live Wayland session'
