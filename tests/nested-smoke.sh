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
export XDG_CONFIG_HOME="$log/config"
unset WAYLAND_SOCKET
host_pid=
wm_pid=
demo_pid=
multi_pid=
bar_pid=
cleanup() {
	local status=$?
	trap - EXIT
	local pid
	for pid in "$bar_pid" "$multi_pid" "$demo_pid" "$wm_pid" "$host_pid"; do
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

after_key() {
	local file=$1 pattern=$2 key=$3 before
	before=$(grep -Ec "$pattern" "$file" || true)
	xdotool key "$key"
	wait_count "$file" "$pattern" "$((before + 1))"
}

# This suite asserts the window manager's settled geometry and exact client colors.
plain_flags=(--no-animations --no-decorations --no-shadows --inactive-opacity 1)

env -u WAYLAND_DISPLAY -u WAYLAND_SOCKET "$wm" --nested >"$log/missing-parent.stdout" 2>"$log/missing-parent.log" && exit 1
grep -q 'A nested session needs a Wayland desktop' "$log/missing-parent.log"
"$wm" --nested --tty >"$log/bad-args.log" 2>&1 && exit 1
grep -q '^Usage:' "$log/bad-args.log"
env -u WAYLAND_DISPLAY -u DISPLAY "$wm" --check-config >"$log/check-default.log"
test ! -e "$XDG_CONFIG_HOME"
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

WLR_RENDERER=pixman "$wm" --no-animations --no-shadows --inactive-opacity 1 --nested --verbose --startup "$runtime/first" 	>"$log/opossum.stdout" 2>"$log/opossum.log" &
wm_pid=$!
wait_log "$log/opossum.stdout" '^WAYLAND_DISPLAY='
wait_log "$log/opossum.log" 'Mapped proof.first'
wait_log "$log/alpha.log" 'zxdg_toplevel_decoration_v1#[0-9]+.configure\(2\)'
cmp "$(dirname -- "$0")/../examples/config.toml" "$XDG_CONFIG_HOME/opossumwm/config.toml"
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

# Hover the left-hand tile to focus Alpha without a button press.
xdotool mousemove --window "$host_window" 265 330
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
gap_pixel = lambda x: pixel.unpack_from(data, pixel_data + row_bytes * 300 + x * 4)[0] & 0xFFFFFF
assert gap_pixel(7) != gap_pixel(0), "Default tiled window is missing its outline"
PYTEST
# The left and right tiles are 538 logical pixels wide at this output size.
configure='xdg_toplevel#[0-9]+.configure'
enter='wl_keyboard#[0-9]+.enter\('
leave='wl_keyboard#[0-9]+.leave\('
wait_log "$log/beta.log" "$configure\(538, 724,"
after_key "$log/alpha.log" "$enter" super+Left
after_key "$log/beta.log" "$enter" super+Right
after_key "$log/alpha.log" "$configure\(591, 724," super+ctrl+Right
after_key "$log/beta.log" "$configure\(591, 724," super+shift+Left
after_key "$log/alpha.log" "$configure\(591, 724," super+shift+Right

after_key "$log/alpha.log" "$enter" super+shift+2
after_key "$log/beta.log" "$enter" super+2
wait_log "$log/beta.log" "$configure\(1084, 724,"
after_key "$log/alpha.log" "$enter" super+1
after_key "$log/beta.log" "$enter" super+2
after_key "$log/beta.log" "$leave" super+shift+1
after_key "$log/beta.log" "$enter" super+1

after_key "$log/beta.log" "$configure\(538, 724," super+ctrl+Left
after_key "$log/beta.log" "$configure\(485, 724," super+space
after_key "$log/beta.log" "$configure\(591, 724," super+shift+Return
after_key "$log/beta.log" "$configure\(1084, 358," super+i
after_key "$log/beta.log" "$configure\(591, 724," super+o
after_key "$log/beta.log" "$configure\(1084, 358," super+o
after_key "$log/beta.log" "$configure\(591, 724," super+i
after_key "$log/alpha.log" "$enter" super+Right
after_key "$log/beta.log" "$configure\(485, 724," super+shift+Return
after_key "$log/beta.log" "$enter" super+Right
echo "PASS: hover focus, promotion to master, and adjustable master tile count"
after_key "$log/beta.log" "$configure\(1084, 724," super+space
after_key "$log/beta.log" "$configure\(538, 724," super+space
after_key "$log/beta.log" "$configure\(1100, 740," super+f
after_key "$log/beta.log" "$configure\(538, 724," super+f
after_key "$log/beta.log" "$configure\(1084, 724," super+m
after_key "$log/beta.log" "$configure\(538, 724," super+m

float_geometry=$(sed -nE 's/.*xdg_surface#[0-9]+.set_window_geometry\(-?[0-9]+, -?[0-9]+, ([0-9]+), ([0-9]+)\).*/\1 \2/p' "$log/beta.log" | sed -n '1p')
read -r float_width float_height <<< "$float_geometry"
after_key "$log/beta.log" "$configure\($float_width, $float_height," super+v
after_key "$log/beta.log" "$configure\($((float_width + 24)), $float_height," super+ctrl+Right

xdotool mousemove --window "$host_window" 560 390
xdotool keydown Super_L mousedown 1 sleep 0.15 mousemove --window "$host_window" 640 420 sleep 0.15 mouseup 1 keyup Super_L
expected_width=$((float_width + 24 + 40))
expected_height=$((float_height + 30))
before=$(grep -Ec "$configure\($expected_width, $expected_height," "$log/beta.log" || true)
xdotool keydown Super_L mousedown 3 sleep 0.15 mousemove --window "$host_window" 680 450 sleep 0.15 mouseup 3 keyup Super_L
wait_count "$log/beta.log" "$configure\($expected_width, $expected_height," "$((before + 1))"

after_key "$log/alpha.log" "$enter" super+shift+s
after_key "$log/beta.log" "$enter" super+s
after_key "$log/alpha.log" "$enter" super+s
after_key "$log/beta.log" "$enter" super+s
echo "PASS: tiling layouts, directional focus, keyboard tile swap and resize, workspaces, fullscreen, maximize, floating drag and scratchpad"

xdotool key super+q
wait_log "$log/beta.log" 'xdg_toplevel#[0-9]+.close\('
wait_count "$log/alpha.log" 'wl_keyboard#[0-9]+.enter\(' 3
echo "PASS: nested startup, parent resize, two rendered Foot clients, keyboard and pointer input, focus and close"

WAYLAND_DISPLAY="$socket" WAYLAND_DEBUG=client weston-eventdemo \
	>"$log/eventdemo.stdout" 2>"$log/eventdemo.log" &
demo_pid=$!
wait_log "$log/eventdemo.log" 'wl_surface#[0-9]+.attach\(wl_buffer'
sleep 0.4
xdotool mousemove --window "$host_window" 800 20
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

# The parent puts the two child host windows in the upper and lower right tiles.
# Use different bindings in the child so the parent passes them through.
cat >"$log/multi.toml" <<'TOML'
[keys]
"Alt+1" = "workspace:1"
"Alt+2" = "workspace:2"
"Alt+3" = "workspace:3"
"Alt+4" = "workspace:4"
"Alt+Shift+4" = "send:4"
"Alt+comma" = "focus-monitor-prev"
"Alt+period" = "focus-monitor-next"

[mouse]
"Alt+left" = "drag"

[[rules]]
app_id = "proof.migration"
output = "disconnected-test-output"

[[rules]]
app_id = "proof.other-output"
output = "WL-2"
TOML
WAYLAND_DISPLAY="$socket" WLR_RENDERER=pixman "$wm" "${plain_flags[@]}" --nested --outputs 2 \
	--config "$log/multi.toml" --verbose \
	>"$log/multi.stdout" 2>"$log/multi.log" &
multi_pid=$!
wait_log "$log/multi.stdout" '^WAYLAND_DISPLAY='
multi_socket=$(sed -n 's/^WAYLAND_DISPLAY=//p' "$log/multi.stdout")
WAYLAND_DISPLAY="$multi_socket" wayland-info >"$log/multi-before.log"
test "$(grep -c "interface: 'wl_output'" "$log/multi-before.log")" -eq 2

cat >"$log/bar.jsonc" <<'JSON'
{"layer":"top","height":32,"modules-left":["ext/workspaces"],
 "ext/workspaces":{"format":"{name}","on-click":"activate","all-outputs":false,"sort-by-id":true}}
JSON
cat >"$log/bar.css" <<'CSS'
* { padding: 0; margin: 0; }
#workspaces button { min-width: 32px; }
CSS
WAYLAND_DISPLAY="$multi_socket" WAYLAND_DEBUG=client waybar -c "$log/bar.jsonc" -s "$log/bar.css" \
	>"$log/multi-bar.log" 2>&1 &
bar_pid=$!
wait_count "$log/multi-bar.log" 'ext_workspace_group_handle_v1#[0-9]+.workspace_enter\(' 18
test "$(sed -nE 's/.*ext_workspace_group_handle_v1#[0-9]+.output_enter\((wl_output#[0-9]+)\).*/\1/p' \
	"$log/multi-bar.log" | sort -u | wc -l)" -eq 2

# The nested backend reports absolute motion after entering a different host
# window. Move within the destination window before clicking or typing.
point_in_host() {
	xdotool mousemove --window "$host_window" "$(($1 + 5))" "$2" sleep 0.05 \
		mousemove --window "$host_window" "$1" "$2"
}

point_in_host 800 180
xdotool click 1
WAYLAND_DISPLAY="$multi_socket" WAYLAND_DEBUG=client foot -c /dev/null -a proof.migration \
	-o colors-dark.background=253e5b 2>"$log/migration.log" &
wait_log "$log/migration.log" 'wl_surface#[0-9]+.enter\(wl_output'
wait_log "$log/migration.log" "$enter"

point_in_host 800 550
xdotool click 1 key alt+3
point_in_host 800 180
WAYLAND_DISPLAY="$multi_socket" WAYLAND_DEBUG=client foot -c /dev/null -a proof.other-output \
	-o colors-dark.background=254b3d 2>"$log/other-output.log" &
wait_log "$log/other-output.log" "$enter"

output_color() {
	local output=$1 color=$2 expected=$3
	for (( attempt=0; attempt<20; attempt++ )); do
		WAYLAND_DISPLAY="$multi_socket" grim -o "$output" -t ppm "$log/$output.ppm"
		if python - "$log/$output.ppm" "$color" "$expected" <<'PYTEST'
import sys
from pathlib import Path
image = Path(sys.argv[1]).read_bytes().split(b"\n", 3)[3]
present = image.count(bytes.fromhex(sys.argv[2])) > 100
raise SystemExit(present != (sys.argv[3] == "present"))
PYTEST
		then return 0; fi
		sleep 0.1
	done
	echo "Expected color $color to be $expected on $output" >&2
	return 1
}

output_color WL-1 253e5b present
output_color WL-2 254b3d present
after_key "$log/migration.log" "$enter" alt+comma
after_key "$log/other-output.log" "$enter" alt+period
after_key "$log/other-output.log" "$leave" alt+2
output_color WL-1 253e5b present
output_color WL-2 254b3d absent
after_key "$log/other-output.log" "$enter" alt+3
output_color WL-2 254b3d present
echo "PASS: output rules, fallback for a missing output, and keyboard monitor focus"
point_in_host 800 180
xdotool click 1 key alt+2
output_color WL-1 253e5b absent
output_color WL-2 254b3d present
after_key "$log/migration.log" "$enter" alt+1

# Click workspace 1 on the lower monitor. The upper monitor keeps its workspace
# and keyboard focus. Click workspace 3 on the lower monitor to bring it back.
leaves=$(grep -Ec "$leave" "$log/migration.log" || true)
point_in_host 570 390
xdotool click 1
wait_log "$log/multi-bar.log" 'ext_workspace_handle_v1#[0-9]+.activate\('
output_color WL-2 254b3d absent
output_color WL-1 253e5b present
test "$(grep -Ec "$leave" "$log/migration.log" || true)" -eq "$leaves"
point_in_host 634 390
xdotool click 1
output_color WL-2 254b3d present

xdotool key alt+shift+4
output_color WL-1 253e5b absent
output_color WL-2 254b3d present
point_in_host 800 180
after_key "$log/migration.log" "$enter" alt+4
output_color WL-1 253e5b present
output_color WL-2 254b3d present
echo "PASS: independent monitor workspaces, local Waybar clicks, window sending and focus restoration"

# The nested host grabs its own output window while the mouse is held.
# Verify carrying and releasing a tile across workspaces on that output.
point_in_host 800 180
before=$(grep -Ec "$configure\(3[0-9][0-9], 2[0-9][0-9]," "$log/migration.log" || true)
retiled=$(grep -Ec "$configure\(522, 310," "$log/migration.log" || true)
xdotool keydown Alt_L mousedown 1 sleep 0.15 mousemove --window "$host_window" 720 180 \
	key 2 sleep 0.2 mouseup 1 keyup Alt_L
wait_count "$log/migration.log" "$configure\(3[0-9][0-9], 2[0-9][0-9]," "$((before + 1))"
wait_count "$log/migration.log" "$configure\(522, 310," "$((retiled + 1))"
output_color WL-1 253e5b present
xdotool key alt+4
output_color WL-1 253e5b absent
xdotool key alt+2
output_color WL-1 253e5b present
point_in_host 720 180
xdotool keydown Alt_L mousedown 1 sleep 0.15 key 4 sleep 0.2 mouseup 1 keyup Alt_L
output_color WL-1 253e5b present
xdotool key alt+2
output_color WL-1 253e5b absent
xdotool key alt+4
output_color WL-1 253e5b present
echo "PASS: a tile shrinks while grabbed, follows a workspace switch and retiles on release"

migrating_surface=$(sed -nE 's/.*get_xdg_surface\(new id xdg_surface#[0-9]+, (wl_surface#[0-9]+)\).*/\1/p' "$log/migration.log" | sed -n '1p')
test -n "$migrating_surface"
migration_enter="$migrating_surface.enter\(wl_output"
wait_log "$log/migration.log" "$migration_enter"
enters=$(grep -Ec "$migration_enter" "$log/migration.log")
point_in_host 800 180
xdotool click 1
xdotool key super+q
for (( attempt=0; attempt<60; attempt++ )); do
	WAYLAND_DISPLAY="$multi_socket" wayland-info >"$log/multi-after.log"
	if [[ $(grep -c "interface: 'wl_output'" "$log/multi-after.log") -eq 1 ]]; then break; fi
	sleep 0.1
done
test "$(grep -c "interface: 'wl_output'" "$log/multi-after.log")" -eq 1
wait_count "$log/migration.log" "$migration_enter" "$((enters + 1))"
wait_log "$log/multi-bar.log" 'ext_workspace_group_handle_v1#[0-9]+.removed\('
output_color WL-2 253e5b present
output_color WL-2 254b3d present
xdotool key super+q
wait "$multi_pid"
multi_pid=
wait "$bar_pid" || true
bar_pid=
echo "PASS: closing one output migrates its visible windows to the surviving active workspace"

timeout 5 env WAYLAND_DISPLAY="$socket" wl-copy 'opossumWM clipboard' 2>"$log/wl-copy.log"
copied=$(timeout 5 env WAYLAND_DISPLAY="$socket" wl-paste --no-newline)
test "$copied" == 'opossumWM clipboard'
timeout 5 env WAYLAND_DISPLAY="$socket" wl-copy --primary 'opossumWM selection' 2>"$log/wl-copy-primary.log"
primary=$(timeout 5 env WAYLAND_DISPLAY="$socket" wl-paste --primary --no-newline)
test "$primary" = 'opossumWM selection'
echo "PASS: standard and primary Wayland clipboard round-trips"

xdotool key super+shift+Escape
for (( attempt=0; attempt<60; attempt++ )); do
	[[ ! -S $runtime/$socket ]] && break
	sleep 0.1
done
test ! -S "$runtime/$socket"
wait "$wm_pid"
wm_pid=
echo "PASS: exit shortcut, clean process exit and socket removal"

WLR_RENDERER=pixman "$wm" "${plain_flags[@]}" --nested >"$log/signal.stdout" 2>"$log/signal.log" &
wm_pid=$!
wait_log "$log/signal.stdout" '^WAYLAND_DISPLAY='
socket=$(sed -n 's/^WAYLAND_DISPLAY=//p' "$log/signal.stdout")
kill -TERM "$wm_pid"
wait "$wm_pid"
wm_pid=
test ! -S "$runtime/$socket"
echo "PASS: SIGTERM exits and removes the socket"

# Sample live Pixman frames while the client opens, changes workspaces, resizes,
# and disconnects. A long linear timeline keeps intermediate pixels observable.
capture_matches() {
	local mode=$1 x=$2 y=$3
	xwd -silent -id "$host_window" -out "$log/effects.xwd"
	python - "$log/effects.xwd" "$mode" "$x" "$y" <<'PYFRAME'
import struct
import sys
from pathlib import Path

data = Path(sys.argv[1]).read_bytes()
mode, x, y = sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
header = struct.unpack_from(">25I", data)
assert header[11] == 32 and header[14:17] == (0xFF0000, 0xFF00, 0xFF)
offset = header[0] + 12 * header[19]
reader = struct.Struct("<I" if header[7] == 0 else ">I")

def rgb(px, py):
    value = reader.unpack_from(data, offset + header[12] * py + 4 * px)[0]
    return tuple(value >> shift & 0xFF for shift in (16, 8, 0))

background = rgb(0, 0)
target = (0x25, 0x3E, 0x5B)
sample = rgb(x, y)

def is_border(color):
    return color[0] > 100 and color[1] > 130 and color[2] > 210

if mode == "fade-from-white":
    matches = all(lo + 2 < value < 253 for lo, value in zip(background, sample))
elif mode == "fade":
    matches = all(lo + 2 < value < hi - 2 for lo, value, hi in zip(background, sample, target))
elif mode == "solid":
    matches = sample == target
elif mode == "background":
    matches = sample == background
elif mode == "warm-border":
    matches = sample[0] > 230 and 145 < sample[1] < 210 and 100 < sample[2] < 150
elif mode == "moving-border":
    matches = any(is_border(rgb(px, y)) for px in range(30, 250))
elif mode == "floating-shadow":
    positions = [px for px in range(260, 340) if is_border(rgb(px, y))]
    matches = bool(positions) and rgb(positions[0] - 4, y)[2] < background[2] - 2
elif mode.startswith("#"):
    matches = "#" + "".join(f"{value:02x}" for value in sample) == mode
else:
    matches = False
sys.exit(0 if matches else 1)
PYFRAME
}

wait_for_frame() {
	for (( attempt=0; attempt<70; attempt++ )); do
		if capture_matches "$@"; then return 0; fi
		sleep 0.035
	done
	echo "Could not observe $1 at ($2, $3) on the nested output" >&2
	return 1
}

rm -f "$log/alpha.input" "$log/alpha.log"
cat >"$log/effects.toml" <<'TOML'
[decoration]
border_size = 2
[animations]
duration_ms = 1600
easing = "linear"
[animations.window_open]
style = "fade"
[animations.workspace]
style = "workspace-sweep"
duration_ms = 1600
easing = "linear"
TOML
sed 's/foot -c/foot --maximized -c/' "$runtime/second" >"$runtime/second-maximized"
chmod +x "$runtime/second-maximized"
OPOSSUMWM_TERMINAL="$runtime/second-maximized" WAYLAND_DEBUG=client WLR_RENDERER=pixman \
	"$wm" --nested --verbose --inactive-opacity 1 --config "$log/effects.toml" --startup "$runtime/first" >"$log/effects.stdout" 2>"$log/effects.log" &
wm_pid=$!
wait_log "$log/effects.log" 'Mapped proof.first'
# The opening override fades in place, including pixels next to the top gap.
wait_for_frame fade-from-white 300 10
xdotool windowfocus "$host_window"
xdotool mousemove --window "$host_window" 425 245
xdotool type --clearmodifiers during-animation
xdotool key Return
wait_log "$log/alpha.input" '^during-animation$'
capture_matches fade 300 345
wait_for_frame solid 300 345

# Opening a tile restores an existing maximized window to the layout. Its old
# buffer stays available until the shrink animation finishes.
after_key "$log/alpha.log" "$configure\(1084, 724," super+m
split_before=$(grep -Ec "$configure\(538, 724," "$log/alpha.log" || true)
xdotool key super+Return
wait_log "$log/effects.log" 'Wayland proof.second, mode tiled'
wait_log "$log/beta.log" 'xdg_toplevel#[0-9]+.set_maximized\('
test "$(grep -Ec "$configure\(538, 724," "$log/alpha.log" || true)" -eq "$split_before"
wait_count "$log/alpha.log" "$configure\(538, 724," "$((split_before + 1))"
wait_for_frame solid 300 345
wait_for_frame '#254b3d' 810 345
xdotool mousemove --window "$host_window" 900 345 sleep 0.15 keydown Super_L mousedown 1 \
	sleep 0.2 mousemove --window "$host_window" 260 345 sleep 0.2 mouseup 1 keyup Super_L
wait_for_frame solid 810 345
wait_for_frame '#254b3d' 300 345
xdotool mousemove --window "$host_window" 250 345 sleep 0.15 click 1
xdotool key super+q
wait_for_frame solid 300 345
echo "PASS: opening another window animates the existing tile, and dropping a tile reorders the split"

# Workspace sweeps move and fade independently of window effects.
xdotool key super+2
wait_for_frame fade 300 345
wait_for_frame background 300 345
xdotool key super+1
wait_for_frame fade 300 345
wait_for_frame solid 1070 345
xdotool key super+v
wait_for_frame moving-border 300 345
wait_for_frame floating-shadow 300 345

# A closed client no longer participates in input, while its retained frame fades.
xdotool key super+q
wait_log "$log/alpha.log" 'xdg_toplevel#[0-9]+.close\('
wait_for_frame fade 550 345
wait_for_frame background 550 345
sleep 0.2
frames=$(grep -Ec -- ' -> wl_surface#[0-9]+.frame\(' "$log/effects.log")
sleep 0.4
test "$frames" -eq "$(grep -Ec -- ' -> wl_surface#[0-9]+.frame\(' "$log/effects.log")"
xdotool key super+shift+Escape
wait "$wm_pid"
wm_pid=
echo "PASS: animation pixels, responsive typing, workspace slide, resize, floating shadow, close fade and idle frame scheduling"

rm -f "$log/alpha.log"
cat >"$log/paired.toml" <<'TOML'
[animations]
duration_ms = 1600
easing = "linear"
[animations.window]
style = "scale"
[animations.workspace]
style = "workspace-crossfade"
duration_ms = 1600
easing = "linear"
TOML
WLR_RENDERER=pixman "$wm" --nested --verbose --config "$log/paired.toml" \
	--startup "$runtime/first" >"$log/scale.stdout" 2>"$log/scale.log" &
wm_pid=$!
wait_log "$log/scale.log" 'Mapped proof.first'
wait_for_frame fade 550 345
capture_matches background 24 345
xdotool mousemove --window "$host_window" 550 345 click 1
wait_log "$log/alpha.log" 'wl_pointer#[0-9]+.button\('
wait_for_frame solid 24 345
xdotool key super+2
wait_for_frame fade 700 400
wait_for_frame background 700 400
xdotool key super+1
wait_for_frame solid 24 345
xdotool key super+q
wait_for_frame background 24 345
capture_matches fade 700 400
wait_for_frame background 700 400
xdotool key super+shift+Escape
wait "$wm_pid"
wm_pid=
echo "PASS: matched scale-in and scale-out, independent workspace fade, and scaled pointer input"

cat >"$log/config.toml" <<'TOML'
include = ["theme.toml", "rules.toml"]
[animations]
enabled = false
[keys]
"Super+U" = 'exec:printf "custom key\n" >>"$OPOSSUM_QA/bindings.log"'
[mouse]
"Alt+middle" = 'exec:printf "custom button\n" >>"$OPOSSUM_QA/bindings.log"'
TOML
cat >"$log/rules.toml" <<'TOML'
[[rules]]
app_id = "proof.*"
workspace = 2
width = 500
height = 310
x = 220
y = 170
TOML
cat >"$log/theme.toml" <<'TOML'
[theme]
background = "#102030"
accent = [0.0, 1.0, 0.0, 1.0]
[decoration]
border_size = 4
TOML
env -u WAYLAND_DISPLAY -u DISPLAY "$wm" --check-config --config "$log/config.toml"
test ! -e "$log/bindings.log"
rm -f "$log/alpha.log"
WLR_RENDERER=pixman "$wm" --nested --verbose --config "$log/config.toml" --startup "$runtime/first" \
	>"$log/config.stdout" 2>"$log/config.log" &
wm_pid=$!
wait_log "$log/config.log" 'Mapped proof.first'
wait_for_frame '#102030' 300 345
xdotool windowfocus "$host_window"
xdotool key super+2
wait_log "$log/alpha.log" "$configure\(500, 310,"
wait_log "$log/alpha.log" "$enter"
wait_for_frame '#00ff00' 217 230
xdotool key super+u
wait_log "$log/bindings.log" '^custom key$'
xdotool mousemove --window "$host_window" 330 260
xdotool keydown Alt_L click 2 keyup Alt_L
wait_log "$log/bindings.log" '^custom button$'

cat >"$log/new-theme.toml" <<'TOML'
[theme]
background = "#203040"
accent = "#FF0000FF"
[decoration]
border_size = 4
TOML
mv "$log/new-theme.toml" "$log/theme.toml"
kill -HUP "$wm_pid"
wait_count "$log/config.log" 'Reloaded configuration' 1
wait_for_frame '#ff0000' 217 230
wait_for_frame '#203040' 30 345

cp "$log/theme.toml" "$log/enabled-theme.toml"
printf '\n[general]\ngaps_outer = -1\n' >>"$log/theme.toml"
if "$wm" --check-config --config "$log/config.toml" >"$log/check-invalid.log" 2>&1; then
	echo "Configuration validation accepted a negative gap" >&2
	exit 1
fi
wait_log "$log/check-invalid.log" 'theme.toml:[0-9]+: gaps_outer:'
xdotool key super+shift+r
wait_log "$log/config.log" 'Configuration reload failed'
capture_matches '#ff0000' 217 230
xdotool key super+u
wait_count "$log/bindings.log" '^custom key$' 2

# A mapped floating window releases its shadow and border when effects are off.
cat >"$log/theme.toml" <<'TOML'
[theme]
background = "#203040"
[decoration]
enabled = false
shadows = false
TOML
kill -HUP "$wm_pid"
wait_count "$log/config.log" 'Reloaded configuration' 2
wait_for_frame '#203040' 217 230
mv "$log/enabled-theme.toml" "$log/theme.toml"
kill -HUP "$wm_pid"
wait_count "$log/config.log" 'Reloaded configuration' 3
wait_for_frame '#ff0000' 217 230
cat >>"$log/theme.toml" <<'TOML'
gradient = "horizontal"
shadows = false
active_border_end = "#0000FF"
TOML
kill -HUP "$wm_pid"
wait_count "$log/config.log" 'Reloaded configuration' 4
wait_for_frame '#ff0000' 217 230
wait_for_frame '#0000ff' 721 230
sed -i 's/gradient = "horizontal"/gradient = "vertical"/' "$log/theme.toml"
kill -HUP "$wm_pid"
wait_count "$log/config.log" 'Reloaded configuration' 5
wait_for_frame '#ff0000' 320 167
wait_for_frame '#0000ff' 320 471
printf '\nborder = false\ntitlebar = true\n' >>"$log/rules.toml"
kill -HUP "$wm_pid"
wait_count "$log/config.log" 'Reloaded configuration' 6
wait_for_frame '#203040' 217 230
wait_log "$log/alpha.log" 'zxdg_toplevel_decoration_v1#[0-9]+.configure\(1\)'
echo "PASS: gradient colors and directions reload, with per-app border and title bar overrides"
xdotool key super+shift+Escape
wait "$wm_pid"
wm_pid=
echo "PASS: TOML includes, validation, initial window rules, bindings, and live removal and restoration of effects"

cat >"$log/fullscreen-rule.toml" <<'TOML'
[[rules]]
app_id = "proof.fullscreen"
allow_fullscreen = false
TOML
WLR_RENDERER=pixman "$wm" "${plain_flags[@]}" --nested --config "$log/fullscreen-rule.toml" \
	--startup 'exec env WAYLAND_DEBUG=client foot -c /dev/null --fullscreen -a proof.fullscreen 2>"$OPOSSUM_QA/fullscreen-app.log"' \
	>"$log/fullscreen-rule.stdout" 2>"$log/fullscreen-rule.log" &
wm_pid=$!
wait_log "$log/fullscreen-app.log" ' -> xdg_toplevel#[0-9]+.set_fullscreen\('
wait_log "$log/fullscreen-app.log" "$configure\(1084, 724,"
after_key "$log/fullscreen-app.log" "$configure\(1100, 740," super+f
after_key "$log/fullscreen-app.log" "$configure\(1084, 724," super+f
xdotool key super+shift+Escape
wait "$wm_pid"
wm_pid=
echo "PASS: a window rule blocks the app's fullscreen request and Super+F still toggles fullscreen"

cat >"$log/graphite.toml" <<'TOML'
[theme]
preset = "graphite"
[general]
gaps_single = 4
gaps_outer = 16
gaps_inner = 12
TOML
OPOSSUMWM_TERMINAL="$runtime/second" WLR_RENDERER=pixman "$wm" --nested --verbose \
	--config "$log/graphite.toml" --startup "$runtime/first" >"$log/graphite.stdout" 2>"$log/graphite.log" &
wm_pid=$!
wait_log "$log/graphite.log" 'mode tiled, 1092x732 at 4,4'
wait_for_frame warm-border 250 2
wait_for_frame solid 500 345
xdotool key super+Return
wait_log "$log/graphite.log" 'mode tiled, 528x708 at 556,16'
wait_for_frame background 500 8
wait_for_frame '#254b3d' 810 345
xdotool mousemove --window "$host_window" 400 345 sleep 0.1 \
	keydown Super_L mousedown 3 sleep 0.12 mousemove --window "$host_window" 500 345 \
	sleep 0.12 mouseup 3 keyup Super_L
wait_log "$log/alpha.log" "$configure\(628, 708,"
wait_log "$log/beta.log" "$configure\(428, 708,"
xdotool mousemove --window "$host_window" 850 345 sleep 0.1 click 1
xdotool key super+q
wait_for_frame solid 500 8
sed -i 's/gaps_single = 4/gaps_single = 24/' "$log/graphite.toml"
kill -HUP "$wm_pid"
wait_log "$log/graphite.log" 'Reloaded configuration'
wait_for_frame background 500 8
xdotool key super+shift+Escape
wait "$wm_pid"
wm_pid=
echo "PASS: Graphite outlines render, tiled gaps adapt, and the single-window gap reloads"

WLR_RENDERER=pixman "$wm" "${plain_flags[@]}" --nested >"$log/disconnect.stdout" 2>"$log/disconnect.log" &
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
