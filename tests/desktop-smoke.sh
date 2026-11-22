#!/usr/bin/env bash
set -Eeuo pipefail

if (( $# != 1 )) || [[ ! -x $1 ]]; then
	echo "Usage: dbus-run-session -- xvfb-run -a -s '-screen 0 1100x740x24 -nolisten tcp' $0 OPOSSUMWM" >&2
	exit 2
fi
wm=$(realpath "$1")
examples=$(realpath "$(dirname -- "$0")/../examples/desktop")
project=$(realpath "$(dirname -- "$0")/..")
log=$(mktemp -d "${TMPDIR:-/tmp}/opossumwm-desktop.XXXXXXXX")
export XDG_RUNTIME_DIR="$log/runtime" XDG_CONFIG_HOME="$log/config" XDG_DATA_HOME="$log/data"
mkdir -m 700 "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME"
export OPOSSUM_DESKTOP_QA="$log"
export NO_AT_BRIDGE=1 XDG_CURRENT_DESKTOP=opossumwm
unset WAYLAND_SOCKET
pids=()
cleanup() {
	local result=$? pid
	trap - EXIT
	for ((i=${#pids[@]}-1; i>=0; --i)); do
		pid=${pids[i]}
		kill "$pid" 2>/dev/null || true
		wait "$pid" 2>/dev/null || true
	done
	if (( result == 0 )); then
		rm -rf "$log"
	else
		echo "Test logs preserved in $log" >&2
		tail -n 20 "$log/wm.log" >&2 || true
	fi
	exit "$result"
}
trap cleanup EXIT

wait_log() {
	local path=$1 pattern=$2 min=${3:-1}
	for ((i=0; i<90; ++i)); do
		local count
		count=$(grep -Ec -- "$pattern" "$path" 2>/dev/null || true)
		if (( count >= min )); then return 0; fi
		sleep 0.08
	done
	echo "Expected $min occurrences of $pattern in $path" >&2
	tail -n 25 "$path" >&2 || true
	return 1
}

cat >"$log/terminal" <<'APP'
#!/bin/sh
printf '%s\n' "${DISPLAY:-}" >"$OPOSSUM_DESKTOP_QA/xdisplay"
exec env WAYLAND_DEBUG=client foot -c /dev/null -a proof.desktop -T 'Desktop smoke test' \
  -o colors-dark.background=253e5b sh -c 'while IFS= read -r line; do printf "%s\n" "$line" >>"$OPOSSUM_DESKTOP_QA/typed"; done' \
  2>"$OPOSSUM_DESKTOP_QA/foot.log"
APP
cat >"$log/launched" <<'APP'
#!/bin/sh
printf 'Launched from Rofi\n' >"$OPOSSUM_DESKTOP_QA/launch-result"
APP
chmod +x "$log/terminal" "$log/launched"
mkdir "$XDG_DATA_HOME/applications"
cat >"$XDG_DATA_HOME/applications/opossum-smoke.desktop" <<APP
[Desktop Entry]
Type=Application
Name=Opossum Smoke Test Item
Exec=$log/launched
Terminal=false
APP

weston -B x11 --renderer=pixman --shell=kiosk-shell.so --width=1100 --height=740 --idle-time=0 \
	--no-config --socket=opossum-qahost --log="$log/weston.log" >"$log/weston.stdout" 2>&1 &
pids+=("$!")
for ((i=0; i<90; ++i)); do
	[[ -S $XDG_RUNTIME_DIR/opossum-qahost ]] && break
	sleep 0.08
done
test -S "$XDG_RUNTIME_DIR/opossum-qahost"
flags=(--nested --verbose --no-animations)
if [[ ${OPOSSUM_TEST_XWAYLAND:-0} == 1 ]]; then flags+=(--xwayland); fi
if [[ ${OPOSSUM_TEST_PORTAL:-0} == 1 || ${OPOSSUM_TEST_XWAYLAND:-0} == 1 ]]; then
	cat >"$log/capture.toml" <<'TOML'
[[rules]]
app_id = "proof.capture"
width = 650
height = 420
x = 200
y = 100
[[rules]]
app_id = "proof.overlay"
width = 480
height = 330
x = 250
y = 140

[[rules]]
app_id = "OpossumSmoke"
width = 16000
height = 16000
x = 0
y = 0
TOML
	flags+=(--config "$log/capture.toml")
fi
WAYLAND_DISPLAY=opossum-qahost WLR_RENDERER=pixman "$wm" "${flags[@]}" \
	--startup "$log/terminal" >"$log/wm.stdout" 2>"$log/wm.log" &
wm_pid=$!
pids+=("$wm_pid")
wait_log "$log/wm.log" 'Mapped proof.desktop'
WAYLAND_DISPLAY=$(sed -n 's/^WAYLAND_DISPLAY=//p' "$log/wm.stdout")
export WAYLAND_DISPLAY
dbus-update-activation-environment WAYLAND_DISPLAY XDG_CURRENT_DESKTOP XDG_RUNTIME_DIR XDG_CONFIG_HOME
host_windows=$(xdotool search --onlyvisible --class weston)
window=${host_windows%%$'\n'*}
xdotool windowfocus "$window" mousemove --window "$window" 540 400

start_shared_window() {
	foot -c /dev/null -a proof.capture -T 'Shared window smoke test' -o colors-dark.background=253e5b \
		sh -c 'i=0; while :; do i=$((i+1)); printf "\rWindow update %03d" "$i"; sleep .12; done' &
	shared_pid=$!
	pids+=("$shared_pid")
}

choose_portal_source() {
	local previous=$1 name=$2
	wait_log "$log/wm.log" 'New layer surface rofi' "$((previous + 1))"
	sleep 0.15
	xdotool type --clearmodifiers "$name"
	xdotool key Return
}

start_window_share() {
	local ready_path=$1 previous
	previous=$(grep -c 'New layer surface rofi' "$log/wm.log" || true)
	python "$project/tests/portal-smoke.py" "$log/portal-stream" window "$ready_path" &
	portal_pid=$!
	pids+=("$portal_pid")
	choose_portal_source "$previous" 'Shared window smoke test'
	for ((i=0; i<140; ++i)); do
		[[ -e $ready_path ]] && return
		kill -0 "$portal_pid" 2>/dev/null || break
		sleep 0.1
	done
	echo 'Selected window did not begin sharing' >&2
	return 1
}

if [[ ${OPOSSUM_TEST_PORTAL:-0} == 1 ]]; then
	mkdir "$XDG_CONFIG_HOME/xdg-desktop-portal" "$XDG_CONFIG_HOME/xdg-desktop-portal-wlr"
	cp "$project/packaging/session/opossumwm-portals.conf" "$XDG_CONFIG_HOME/xdg-desktop-portal/"
	cp "$project/packaging/session/opossumwm-wlr.conf" "$XDG_CONFIG_HOME/xdg-desktop-portal-wlr/opossumwm"
	pipewire >"$log/pipewire.log" 2>&1 &
	pids+=("$!")
	for ((i=0; i<90; ++i)); do
		[[ -S $XDG_RUNTIME_DIR/pipewire-0 ]] && break
		sleep 0.08
	done
	test -S "$XDG_RUNTIME_DIR/pipewire-0"
	wireplumber >"$log/wireplumber.log" 2>&1 &
	pids+=("$!")
	if [[ -n ${OPOSSUM_TEST_PORTAL_BACKEND:-} ]]; then
		"$OPOSSUM_TEST_PORTAL_BACKEND" >"$log/portal-backend.log" 2>&1 &
		pids+=("$!")
		gdbus wait --session --timeout 5 org.freedesktop.impl.portal.desktop.wlr
	fi
	cc -Wall -Wextra -Werror "$project/tests/portal-stream.c" -o "$log/portal-stream" \
		$(pkg-config --cflags --libs libpipewire-0.3)
	for trial in 1 2; do
		previous=$(grep -c 'New layer surface rofi' "$log/wm.log" || true)
		python "$project/tests/portal-smoke.py" "$log/portal-stream" monitor &
		portal_pid=$!
		pids+=("$portal_pid")
		choose_portal_source "$previous" 'WL-1'
		wait_log "$log/foot.log" 'wl_keyboard#[0-9]+.enter\(' "$((trial + 1))"
		# Damage-driven monitor capture needs desktop updates while the consumer is connected.
		for ((i=0; i<115; ++i)); do
			if ! kill -0 "$portal_pid" 2>/dev/null; then break; fi
			xdotool type --delay 1 "Portal capture $trial $i"
			xdotool key Return
			sleep 0.15
		done
		wait "$portal_pid"
	done
	"$wm" --doctor >"$log/doctor.log"
	wait_log "$log/doctor.log" 'ScreenCast advertises monitors and windows'
	start_shared_window
	wait_log "$log/wm.log" 'Mapped proof.capture'
	foot -c /dev/null -a proof.overlay -T 'Unrelated window' -o colors-dark.background=a42149 sleep infinity &
	overlay_pid=$!
	pids+=("$overlay_pid")
	wait_log "$log/wm.log" 'Mapped proof.overlay'
	start_window_share "$log/window-shared"
	kill "$shared_pid"
	wait "$portal_pid"
	echo 'PASS: closing the selected window stops sharing'
	kill "$overlay_pid"
	wait "$overlay_pid" "$shared_pid" || true
fi

WAYLAND_DEBUG=client waybar -c "$examples/waybar.jsonc" >"$log/bar.log" 2>&1 &
bar_pid=$!
pids+=("$bar_pid")
wait_log "$log/bar.log" 'ext_workspace_handle_v1#[0-9]+.name\("9"\)'
wait_log "$log/foot.log" 'xdg_toplevel#[0-9]+.configure\(1084, 686,'
enter='wl_keyboard#[0-9]+.enter\('
leave='wl_keyboard#[0-9]+.leave\('
enters=$(grep -Ec "$enter" "$log/foot.log")
leaves=$(grep -Ec "$leave" "$log/foot.log" || true)
xdotool key super+shift+2
wait_log "$log/foot.log" "$leave" "$((leaves + 1))"
xdotool mousemove --window "$window" 52 18 click 1
wait_log "$log/bar.log" 'ext_workspace_handle_v1#[0-9]+.activate\('
wait_log "$log/foot.log" "$enter" "$((enters + 1))"
xdotool mousemove --window "$window" 540 400
xdotool key super+f
wait_log "$log/foot.log" 'xdg_toplevel#[0-9]+.configure\(1100, 740,'
xdotool key super+f
wait_log "$log/foot.log" 'xdg_toplevel#[0-9]+.configure\(1084, 686,' 2
echo 'PASS: Waybar lists nine workspaces, tiles respect the bar, clicking switches workspace, and fullscreen covers the bar'

enters=$(grep -Ec "$enter" "$log/foot.log")
leaves=$(grep -Ec "$leave" "$log/foot.log")
xdotool key super+d
wait_log "$log/foot.log" "$leave" "$((leaves + 1))"
xdotool type --clearmodifiers 'Opossum Smoke Test Item'
xdotool key Return
wait_log "$log/launch-result" '^Launched from Rofi$'
wait_log "$log/foot.log" "$enter" "$((enters + 1))"
xdotool type --clearmodifiers 'focus returned'
xdotool key Return
wait_log "$log/typed" '^focus returned$'
echo 'PASS: Rofi receives keyboard focus, launches an application, and restores focus'

# Select the existing terminal from an otherwise empty workspace.
enters=$(grep -Ec "$enter" "$log/foot.log")
xdotool key super+1
rofi_layers=$(grep -c 'New layer surface rofi' "$log/wm.log")
xdotool key alt+Tab
wait_log "$log/wm.log" 'New layer surface rofi' "$((rofi_layers + 1))"
sleep 0.2
xdotool type --clearmodifiers 'Desktop smoke test'
xdotool key Return
wait_log "$log/foot.log" "$enter" "$((enters + 1))"
echo 'PASS: Alt+Tab finds a hidden window and activates its workspace'

mako >"$log/mako.log" 2>&1 &
pids+=("$!")
for ((i=0; i<90; ++i)); do
	if gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus \
		--method org.freedesktop.DBus.NameHasOwner org.freedesktop.Notifications | grep -q true; then break; fi
	sleep 0.08
done
notify-send --expire-time=16000 'opossumWM smoke test' 'Mako notification on the overlay layer'
wait_log "$log/wm.log" 'New layer surface notifications'

swaybg -c '#183728' >"$log/swaybg.log" 2>&1 &
pids+=("$!")
wait_log "$log/wm.log" 'New layer surface wallpaper'
xdotool key super+1
sleep 0.35
grim -t ppm "$log/full.ppm"
python - "$log/full.ppm" <<'PY'
import sys
from pathlib import Path
magic, dimensions, depth, pixels = Path(sys.argv[1]).read_bytes().split(b"\n", 3)
assert (magic, dimensions, depth) == (b"P6", b"1100 740", b"255")
assert len(pixels) == 1100 * 740 * 3
pixel = lambda x, y: pixels[3 * (1100 * y + x):3 * (1100 * y + x + 1)]
assert pixel(490, 600) == bytes.fromhex("183728")
assert pixel(490, 12) != bytes.fromhex("183728"), "Waybar pixels were not captured"
assert pixel(1050, 65) != bytes.fromhex("183728"), "Notification pixels were not captured"
PY
WAYLAND_DEBUG=client slurp >"$log/region" 2>"$log/slurp.log" &
slurp_pid=$!
pids+=("$slurp_pid")
wait_log "$log/wm.log" 'New layer surface selection'
wait_log "$log/slurp.log" 'wl_pointer#[0-9]+.enter\('
xdotool mousemove --window "$window" 240 250 mousedown 1 sleep 0.15 \
	mousemove --window "$window" 650 500 sleep 0.15 mouseup 1
wait "$slurp_pid"
wait_log "$log/region" '^240,250 41[01]x25[01]$'
grim -g "$(cat "$log/region")" -t ppm "$log/region.ppm"
head -n 2 "$log/region.ppm" | grep -Eq '^41[01] 25[01]$'
echo 'PASS: Mako notifications, swaybg wallpaper, Grim output capture, and Slurp pointer-drag region capture'

kill "$bar_pid"
xdotool key super+2
wait_log "$log/foot.log" 'xdg_toplevel#[0-9]+.configure\(1084, 724,' 2

if [[ ${OPOSSUM_TEST_XWAYLAND:-0} == 1 ]]; then
	wait_log "$log/xdisplay" '^:[0-9]+$'
	DISPLAY="$(cat "$log/xdisplay")" xterm -class OpossumSmoke -T 'XWayland test' \
		-e sh -c 'IFS= read -r line; printf "%s\n" "$line" >"$OPOSSUM_DESKTOP_QA/x11-typed"; exec sleep infinity' \
		>"$log/xterm.log" 2>&1 &
	xterm_pid=$!
	pids+=("$xterm_pid")
	wait_log "$log/wm.log" 'Mapped OpossumSmoke'
	wait_log "$log/wm.log" 'Window layout: XWayland OpossumSmoke, mode floating, 1084x724 at 8,8'
	xdotool type --clearmodifiers 'XWayland keyboard delivery'
	xdotool key Return
	wait_log "$log/x11-typed" '^XWayland keyboard delivery$'
	xdotool key super+q
	wait "$xterm_pid"
	echo 'PASS: XWayland clamps an oversized floating XTerm to the outer gaps and delivers keyboard input'
fi

swayidle -w timeout 1 'touch "$OPOSSUM_DESKTOP_QA/idle"' \
	resume 'touch "$OPOSSUM_DESKTOP_QA/resumed"' >"$log/swayidle.log" 2>&1 &
idle_pid=$!
pids+=("$idle_pid")
for ((i=0; i<90; ++i)); do
	[[ -e $log/idle ]] && break
	sleep 0.08
done
test -e "$log/idle"
xdotool mousemove --window "$window" 540 400
for ((i=0; i<90; ++i)); do
	[[ -e $log/resumed ]] && break
	sleep 0.08
done
test -e "$log/resumed"
kill "$idle_pid"
echo 'PASS: Swayidle reports idle and resumes on pointer motion'

start_lock() {
	WAYLAND_DEBUG=client swaylock -c 23435a >"$log/lock.log" 2>&1 &
	lock_pid=$!
	pids+=("$lock_pid")
	wait_log "$log/lock.log" 'ext_session_lock_v1#[0-9]+\.locked\('
	wait_log "$log/lock.log" 'wl_keyboard#[0-9]+\.enter\('
}

if [[ -n ${OPOSSUM_TEST_LOCK_PASSWORD_FILE:-} ]]; then
	start_lock
	xdotool type --file "$OPOSSUM_TEST_LOCK_PASSWORD_FILE"
	xdotool key Return
	wait_log "$log/wm.log" 'Session unlocked'
	wait "$lock_pid"
	xdotool type 'unlocked normally'
	xdotool key Return
	wait_log "$log/typed" '^unlocked normally$'
	echo 'PASS: Swaylock authenticates through PAM and restores application focus'
fi

if [[ ${OPOSSUM_TEST_PORTAL:-0} == 1 ]]; then
	start_shared_window
	wait_log "$log/wm.log" 'Mapped proof.capture' 2
	xdotool key super+shift+2
	start_window_share "$log/hidden-window-shared"
fi
start_lock
if [[ ${OPOSSUM_TEST_PORTAL:-0} == 1 ]]; then
	wait "$portal_pid"
	echo 'PASS: a window on another workspace keeps sharing until the session locks'
fi
grim -t ppm "$log/locked.ppm"
xdotool mousemove --window "$window" 450 400 click 1 key super+shift+Escape
kill -0 "$wm_pid"
kill -KILL "$lock_pid"
wait "$lock_pid" 2>/dev/null || true
wait_log "$log/wm.log" 'session remains locked'
xdotool type 'must stay locked'
xdotool key Return
grim -t ppm "$log/blank.ppm"
if grep -q 'must stay locked' "$log/typed"; then exit 1; fi
python - "$log/locked.ppm" "$log/blank.ppm" <<'PY'
import sys
from pathlib import Path
locked, blank = [Path(path).read_bytes().split(b"\n", 3)[3] for path in sys.argv[1:]]
assert locked[:3] == bytes.fromhex("23435a")
assert not any(blank), "Desktop content appeared after the locker died"
PY
echo 'PASS: Swaylock receives the lock, hides the desktop, blocks shortcuts, and fails closed'

kill -TERM "$wm_pid"
wait "$wm_pid"
echo 'PASS: removing the panel restores the work area and the compositor shuts down cleanly'
