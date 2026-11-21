#!/usr/bin/env bash
set -Eeuo pipefail

if (( $# != 1 )) || [[ ! -x $1 ]]; then
	echo "Usage: xvfb-run -a -s '-screen 0 1100x740x24 -nolisten tcp' $0 OPOSSUMWM" >&2
	exit 2
fi
wm=$(realpath "$1")
log=$(mktemp -d "${TMPDIR:-/tmp}/opossumwm-test.XXXXXXXX")
runtime="$log/runtime"
mkdir -m 700 "$runtime"
export XDG_RUNTIME_DIR="$runtime" OPOSSUM_QA="$log"
unset WAYLAND_SOCKET
host_pid=
wm_pid=
demo_pid=
cleanup() {
	local status=$?
	trap - EXIT
	local pid
	for pid in "$demo_pid" "$wm_pid" "$host_pid"; do
		if [[ -n $pid ]]; then
			kill "$pid" 2>/dev/null || true
			wait "$pid" || true
		fi
	done
	rm -rf "$runtime"
	if (( status == 0 )); then
		rm -rf "$log"
	else
		echo "Test logs preserved in $log" >&2
	fi
	exit "$status"
}
trap cleanup EXIT

wait_log() {
	local file=$1 pattern=$2
	for (( attempt=0; attempt<60; attempt++ )); do
		if [[ -f $file ]] && grep -Eq "$pattern" "$file"; then return 0; fi
		sleep 0.1
	done
	echo "Timed out waiting for $pattern in $file" >&2
	tail -35 "$file" >&2 || true
	return 1
}

wait_count() {
	local file=$1 pattern=$2 threshold=$3 count
	for (( attempt=0; attempt<60; attempt++ )); do
		count=$(grep -Ec "$pattern" "$file" || true)
		if (( count >= threshold )); then return 0; fi
		sleep 0.1
	done
	echo "Timed out waiting for $threshold matches of $pattern in $file" >&2
	return 1
}

env -u WAYLAND_DISPLAY -u WAYLAND_SOCKET "$wm" >"$log/missing-parent.stdout" 2>"$log/missing-parent.log" && exit 1
grep -q 'needs a parent Wayland session' "$log/missing-parent.log"
"$wm" --nested --tty >"$log/bad-args.log" 2>&1 && exit 1
grep -q '^Usage:' "$log/bad-args.log"
weston -B x11 --renderer=pixman --shell=kiosk-shell.so --width=1100 --height=740 \
	--idle-time=0 --no-config --socket=opossum-qahost --log="$log/weston.log" \
	>"$log/weston.stdout" 2>&1 &
host_pid=$!
for (( attempt=0; attempt<60; attempt++ )); do
	[[ -S $runtime/opossum-qahost ]] && break
	sleep 0.1
done
test -S "$runtime/opossum-qahost"
export WAYLAND_DISPLAY=opossum-qahost

cat >"$runtime/first" <<'TERMINAL'
#!/bin/sh
exec env WAYLAND_DEBUG=client foot -c /dev/null -a proof.first -T Alpha -w 500x310 	-o colors-dark.background=253e5b sh -c 'printf "Alpha\n"; IFS= read -r line; printf "%s\n" "$line" > "$OPOSSUM_QA/alpha.input"; exec sleep infinity' 	2>"$OPOSSUM_QA/alpha.log"
TERMINAL
cat >"$runtime/second" <<'TERMINAL'
#!/bin/sh
exec env WAYLAND_DEBUG=client foot -c /dev/null -a proof.second -T Beta -w 500x310 	-o colors-dark.background=254b3d sh -c 'printf "Beta\n"; IFS= read -r line; printf "%s\n" "$line" > "$OPOSSUM_QA/beta.input"; exec sleep infinity' 	2>"$OPOSSUM_QA/beta.log"
TERMINAL
chmod +x "$runtime/first" "$runtime/second"
export OPOSSUMWM_TERMINAL="$runtime/second"

WLR_RENDERER=pixman "$wm" --nested --verbose --startup "$runtime/first" 	>"$log/opossum.stdout" 2>"$log/opossum.log" &
wm_pid=$!
wait_log "$log/opossum.stdout" '^WAYLAND_DISPLAY='
wait_log "$log/opossum.log" 'Mapped proof.first'
socket=$(sed -n 's/^WAYLAND_DISPLAY=//p' "$log/opossum.stdout")
test "$socket" != "$WAYLAND_DISPLAY"
test -S "$runtime/$socket"
WAYLAND_DISPLAY="$socket" wayland-info >"$log/wayland-info.log"
grep -Eq "interface: 'xdg_wm_base'.*version: *5" "$log/wayland-info.log"
grep -q "capabilities: pointer keyboard" "$log/wayland-info.log"
grep -q 'wl_data_device_manager' "$log/wayland-info.log"
grep -q 'width: 1100 px, height: 740 px' "$log/wayland-info.log"

host_windows=$(xdotool search --onlyvisible --class 'weston')
host_window=${host_windows%%$'\n'*}
xdotool windowfocus "$host_window"
xdotool mousemove --window "$host_window" 510 345
xdotool click 1
xdotool type --clearmodifiers alpha
xdotool key Return
wait_log "$log/alpha.input" '^alpha$'
wait_log "$log/alpha.log" 'wl_pointer#[0-9]+.button\('
xdotool key super+Return
wait_log "$log/opossum.log" 'Mapped proof.second'
wait_log "$log/beta.log" 'wl_keyboard#[0-9]+.enter\('

# Move to the exposed strip of Alpha and click to raise it above Beta.
xdotool mousemove --window "$host_window" 265 330
xdotool click 1
wait_count "$log/alpha.log" 'wl_keyboard#[0-9]+.enter\(' 2
xdotool key super+Tab
wait_count "$log/beta.log" 'wl_keyboard#[0-9]+.enter\(' 2
xdotool type --clearmodifiers beta
xdotool key Return
wait_log "$log/beta.input" '^beta$'
if grep -Eq 'wl_keyboard#[0-9]+.key\([^,]+, [^,]+, (15|16), ' "$log/beta.log"; then
	echo "A compositor binding was delivered to Beta" >&2
	exit 1
fi
sleep 0.3
xwd -silent -id "$host_window" -out "$log/nested.xwd"
python - "$log/nested.xwd" <<'PYTEST'
import struct
import sys
from pathlib import Path

data = Path(sys.argv[1]).read_bytes()
header = struct.unpack_from(">25I", data)
header_size, width, height = header[0], header[4], header[5]
byte_order, bits_per_pixel, row_bytes = header[7], header[11], header[12]
assert bits_per_pixel == 32 and header[14:17] == (0xFF0000, 0xFF00, 0xFF)
pixel_data = header_size + 12 * header[19]
pixel = struct.Struct("<I" if byte_order == 0 else ">I")

# Sample both Foot backgrounds through the parent X window.
colors = {0x253E5B: 0, 0x254B3D: 0}
for y in range(0, height, 4):
    for x in range(0, width, 4):
        rgb = pixel.unpack_from(data, pixel_data + row_bytes * y + x * 4)[0] & 0xFFFFFF
        if rgb in colors:
            colors[rgb] += 1
assert all(count > 100 for count in colors.values()), colors
PYTEST
xdotool key super+q
wait_log "$log/beta.log" 'xdg_toplevel#[0-9]+.close\('
wait_count "$log/alpha.log" 'wl_keyboard#[0-9]+.enter\(' 3
echo "PASS: nested startup, parent resize, two rendered Foot clients, keyboard and pointer input, focus and close"

WAYLAND_DISPLAY="$socket" WAYLAND_DEBUG=client weston-eventdemo \
	>"$log/eventdemo.stdout" 2>"$log/eventdemo.log" &
demo_pid=$!
wait_log "$log/eventdemo.log" 'wl_surface#[0-9]+.attach\(wl_buffer'
sleep 0.4
xdotool mousemove --window "$host_window" 500 210
xdotool click 3
wait_log "$log/eventdemo.log" 'xdg_popup#[0-9]+.configure\('
wait_log "$log/eventdemo.log" 'xdg_popup#[0-9]+.grab\('
sleep 0.3
xdotool mousemove --window "$host_window" 90 90
xdotool click 1
wait_log "$log/eventdemo.log" 'xdg_popup#[0-9]+.popup_done\('
xdotool key super+q
wait_log "$log/eventdemo.log" 'xdg_toplevel#[0-9]+.close\('
wait "$demo_pid"
demo_pid=
echo "PASS: Weston titlebar menu configured, grabbed and dismissed through xdg_popup"

timeout 5 env WAYLAND_DISPLAY="$socket" wl-copy 'opossumWM clipboard' 2>"$log/wl-copy.log"
copied=$(timeout 5 env WAYLAND_DISPLAY="$socket" wl-paste --no-newline)
test "$copied" == 'opossumWM clipboard'
echo "PASS: standard Wayland clipboard round-trip"

xdotool key super+shift+Escape
for (( attempt=0; attempt<60; attempt++ )); do
	[[ ! -S $runtime/$socket ]] && break
	sleep 0.1
done
test ! -S "$runtime/$socket"
wait "$wm_pid"
wm_pid=
echo "PASS: exit shortcut, clean process exit and socket removal"

WLR_RENDERER=pixman "$wm" --nested >"$log/signal.stdout" 2>"$log/signal.log" &
wm_pid=$!
wait_log "$log/signal.stdout" '^WAYLAND_DISPLAY='
socket=$(sed -n 's/^WAYLAND_DISPLAY=//p' "$log/signal.stdout")
kill -TERM "$wm_pid"
wait "$wm_pid"
wm_pid=
test ! -S "$runtime/$socket"
echo "PASS: SIGTERM exits and removes the socket"

WLR_RENDERER=pixman "$wm" --nested >"$log/disconnect.stdout" 2>"$log/disconnect.log" &
wm_pid=$!
wait_log "$log/disconnect.stdout" '^WAYLAND_DISPLAY='
socket=$(sed -n 's/^WAYLAND_DISPLAY=//p' "$log/disconnect.stdout")
kill -TERM "$host_pid"
wait "$host_pid"
host_pid=
if wait "$wm_pid"; then
	echo "Parent disconnect should return a failure status" >&2
	exit 1
else
	test "$?" -eq 1
fi
wm_pid=
test ! -S "$runtime/$socket"
wait_log "$log/disconnect.log" 'display backend disconnected'
echo "PASS: parent disconnect is reported and the nested socket is removed"
