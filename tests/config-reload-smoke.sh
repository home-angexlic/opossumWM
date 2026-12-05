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
printf '[animations.workspace]\nstyle="fade"\n' > "$tmp/animations.toml"
printf 'include=["animations.toml"]\n[general]\ngaps_inner=8\n' > "$tmp/config.toml"
WAYLAND_DISPLAY=reload-host WLR_RENDERER=pixman "$wm" --nested --config "$tmp/config.toml" >"$tmp/wm.log" 2>&1 &
child=$!
wait_for 'grep -q WAYLAND_DISPLAY= "$tmp/wm.log"'
count() { grep -c 'Reloaded configuration' "$tmp/wm.log" || true; }
printf '[animations.workspace]\nstyle="slide"\nduration_ms=350\n' > "$tmp/animations.toml"
wait_for '[[ $(count) == 1 ]]'
printf 'include=["animations.toml"]\n[general]\ngaps_inner=16\n' > "$tmp/new.toml"
mv "$tmp/new.toml" "$tmp/config.toml"
wait_for '[[ $(count) == 2 ]]'
printf 'broken = [\n' > "$tmp/config.toml"
wait_for 'grep -q "previous settings are still active" "$tmp/wm.log"'
[[ $(count) == 2 ]]
printf 'include=["animations.toml"]\n' > "$tmp/config.toml"
wait_for '[[ $(count) == 3 ]]'
touch "$tmp/unrelated"
sleep .4
[[ $(count) == 3 ]]
rm "$tmp/config.toml"
sleep .4
[[ $(count) == 3 ]]
printf 'include=["animations.toml"]\n[general]\nreload_on_save=false\n' > "$tmp/config.toml"
wait_for '[[ $(count) == 4 ]]'
printf 'include=["animations.toml"]\n' > "$tmp/config.toml"
sleep .4
[[ $(count) == 4 ]]
kill -HUP "$child"
wait_for '[[ $(count) == 5 ]]'
printf '[animations.workspace]\nstyle="fade"\n' > "$tmp/animations.toml"
wait_for '[[ $(count) == 6 ]]'
# Verify the documented shortcut reloads without relying on the file watcher.
win=$(xdotool search --onlyvisible --class weston | tail -n1)
xdotool windowfocus "$win" key --clearmodifiers Super_L+Shift_L+r
wait_for '[[ $(count) == 7 ]]'
# Disabling the effect must apply even when a stale speed is below the active range.
printf '[decoration]\ngradient="horizontal"\ngradient_animate=false\ngradient_cycle_ms=1\n' > "$tmp/config.toml"
wait_for '[[ $(count) == 8 ]]'
printf '[decoration]\ngradient="horizontal"\ngradient_animate=true\ngradient_cycle_ms=1\n' > "$tmp/config.toml"
wait_for 'grep -q "gradient_cycle_ms: expected at least 500 while gradient_animate is true" "$tmp/wm.log"'
[[ $(count) == 8 ]]
kill -0 "$child"
success=1
echo 'PASS: save, include, manual shortcut, invalid recovery, and disabled gradient speed'
