#!/usr/bin/env bash
set -Eeuo pipefail
wm=$(realpath "${1:?Usage: xvfb-run ... pointer-smoke.sh OPOSSUMWM CLIENT}")
client=$(realpath "${2:?Missing pointer test client}")
log=$(mktemp -d)
mkdir -m700 "$log/run"
export XDG_RUNTIME_DIR="$log/run" XDG_CONFIG_HOME="$log/config"
pids=()
cleanup() {
    local result=$?
    trap - EXIT
    kill "${pids[@]}" 2>/dev/null || true
    if (( result == 0 )); then rm -rf "$log"; else echo "Pointer logs saved in $log" >&2; fi
    exit "$result"
}
trap cleanup EXIT
wait_for() {
    for ((i=0; i<100; ++i)); do if "$@"; then return; fi; sleep .06; done
    return 1
}
weston -B x11 --renderer=pixman --shell=kiosk-shell.so --width=1100 --height=740 --idle-time=0 --no-config --socket=host >"$log/weston" 2>&1 &
pids+=($!)
wait_for test -S "$XDG_RUNTIME_DIR/host"
cat >"$log/config.toml" <<'TOML'
[general]
focus = "click"
[[rules]]
app_id = "repair.focus"
dialog = true
floating = true
width = 200
height = 100
x = 10
y = 10
TOML
WAYLAND_DISPLAY=host WLR_RENDERER=pixman "$wm" --config "$log/config.toml" --nested --verbose --no-animations >"$log/wm.out" 2>"$log/wm.log" &
pids+=($!)
wait_for grep -q '^WAYLAND_DISPLAY=' "$log/wm.out"
export WAYLAND_DISPLAY
WAYLAND_DISPLAY=$(sed -n 's/^WAYLAND_DISPLAY=//p' "$log/wm.out")
win=$(xdotool search --onlyvisible --class weston | head -n1)
xdotool windowfocus "$win" mousemove --window "$win" 400 300
for kind in lock confine; do
    flags=()
    if [[ $kind == confine ]]; then flags+=(--confine); fi
    "$client" "${flags[@]}" >"$log/$kind.log" 2>&1 &
    app=$!
    pids+=("$app")
    sleep .2
    xdotool mousemove --window "$win" 401 301
    word=locked
    if [[ $kind == confine ]]; then word=confined; fi
    wait_for grep -qx "$word" "$log/$kind.log"
    if [[ $kind == lock ]]; then
        before=$(grep -c '^absolute ' "$log/$kind.log" || true)
        relative_before=$(grep -c '^relative ' "$log/$kind.log" || true)
        xdotool mousemove --window "$win" 700 350 sleep .15
        test "$(grep -c '^absolute ' "$log/$kind.log" || true)" -eq "$before"
        test "$(grep -c '^relative ' "$log/$kind.log" || true)" -gt "$relative_before"
    fi
    if [[ $kind == lock ]]; then
        foot -c /dev/null -a repair.focus sleep infinity >"$log/focus.log" 2>&1 &
        focus_app=$!; pids+=("$focus_app")
        wait_for grep -q 'Mapped repair.focus' "$log/wm.log"
        wait_for grep -qx unlocked "$log/$kind.log"
        raw_before=$(grep -c '^relative ' "$log/$kind.log" || true)
        xdotool mousemove --window "$win" 720 380 sleep .15
        test "$(grep -c '^relative ' "$log/$kind.log" || true)" -eq "$raw_before"
        kill "$focus_app"; wait "$focus_app" || true
        sleep .15
        echo 'PASS: keyboard focus loss releases game capture and blocks raw motion to the old game'
    fi
    kill -USR1 "$app"
    if [[ $kind == lock ]]; then
        wait_for grep -q '^absolute 100.000 50.000$' "$log/$kind.log"
        echo 'PASS: releasing pointer lock restores the scaled surface cursor hint'
    else
        wait_for grep -Eq '^absolute 39.9[0-9]+ 39.9[0-9]+$' "$log/$kind.log"
        echo 'PASS: shrinking a confinement region moves the cursor inside the new region'
    fi
    kill "$app"
    wait "$app" || true
    xdotool mousemove --window "$win" 400 300 sleep .1
done
