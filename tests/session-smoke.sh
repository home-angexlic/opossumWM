#!/usr/bin/env bash
set -Eeuo pipefail

if (( $# != 1 )) || [[ ! -x $1 ]]; then
	echo "Usage: dbus-run-session -- xvfb-run -a -s '-screen 0 1100x740x24 -nolisten tcp' $0 INSTALLED_OPOSSUMWM" >&2
	exit 2
fi
wm=$(realpath "$1")
log=$(mktemp -d "${TMPDIR:-/tmp}/opossumwm-session.XXXXXXXX")
export XDG_RUNTIME_DIR="$log/runtime" XDG_CONFIG_HOME="$log/config"
export XDG_DATA_HOME="$log/data" XDG_CACHE_HOME="$log/cache"
export PATH="$(dirname "$wm"):$PATH" NO_AT_BRIDGE=1
mkdir -m 700 "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_CACHE_HOME"
unset WAYLAND_SOCKET OPOSSUMWM_TERMINAL
pids=()
cleanup() {
	local result=$?
	trap - EXIT
	local i pid
	for ((i=${#pids[@]}-1; i>=0; --i)); do
		pid=${pids[i]}
		kill "$pid" 2>/dev/null || true
		wait "$pid" 2>/dev/null || true
	done
	if ((result == 0)); then
		rm -rf "$log"
	else
		echo "Session test logs saved in $log" >&2
	fi
	exit "$result"
}
trap cleanup EXIT

wait_log() {
	local path=$1 pattern=$2
	for ((i=0; i<125; ++i)); do
		if grep -Eq -- "$pattern" "$path" 2>/dev/null; then return; fi
		sleep .06
	done
	echo "Missing $pattern in $path" >&2
	return 1
}

cat >"$log/keyboard.toml" <<'TOML'
[keyboard]
layout = "us,ru"
repeat_rate = 37
repeat_delay = 310

[keys]
"Super+Shift+F9" = "keyboard-next"
TOML
"$wm" --doctor --config "$log/keyboard.toml" >"$log/doctor.log"
wait_log "$log/doctor.log" '^\[ok\] Monospace font'
mkdir "$log/no-fonts"
printf '<fontconfig><dir>%s</dir></fontconfig>\n' "$log/no-fonts" >"$log/fonts.conf"
if FONTCONFIG_FILE="$log/fonts.conf" "$wm" --doctor --config "$log/keyboard.toml" >"$log/doctor-no-fonts.log"; then
	echo 'Doctor accepted a Foot setup without fonts' >&2
	exit 1
fi
wait_log "$log/doctor-no-fonts.log" 'pacman -S --needed ttf-dejavu'
echo 'PASS: doctor detects the missing Foot font without starting a compositor'

weston -B x11 --renderer=pixman --shell=kiosk-shell.so --width=1100 --height=740 --idle-time=0 \
	--no-config --socket=session-test-host --log="$log/weston.log" &
pids+=("$!")
for ((i=0; i<125; ++i)); do
	if [[ -S $XDG_RUNTIME_DIR/session-test-host ]]; then break; fi
	sleep .06
done
test -S "$XDG_RUNTIME_DIR/session-test-host"
WAYLAND_DISPLAY=session-test-host WAYLAND_DEBUG=client WLR_RENDERER=pixman \
	"$wm" --nested --desktop --verbose --config "$log/keyboard.toml" >"$log/stdout" 2>"$log/wm.log" &
wm_pid=$!
pids+=("$wm_pid")
wait_log "$log/wm.log" 'Mapped foot'
wait_log "$log/wm.log" 'New layer surface waybar'
wait_log "$log/wm.log" 'wl_keyboard#[0-9]+.repeat_info\(37, 310\)'
export WAYLAND_DISPLAY
WAYLAND_DISPLAY=$(sed -n 's/^WAYLAND_DISPLAY=//p' "$log/stdout")
host_windows=$(xdotool search --onlyvisible --class weston)
window=${host_windows%%$'\n'*}
assert_centered() {
	local name=$1
	for ((i=0; i<40; ++i)); do
		grim -t ppm "$log/$name.ppm"
		if python - "$log/$name.ppm" <<'PY'
import sys
from pathlib import Path

magic, size, maximum, pixels = Path(sys.argv[1]).read_bytes().split(b"\n", 3)
width, height = map(int, size.split())
assert magic == b"P6" and maximum == b"255"
color = bytes.fromhex("182131")
points = [divmod(i // 3, width) for i in range(0, len(pixels), 3) if pixels[i:i+3] == color]
if len(points) < 1000:
    sys.exit(1)
ys, xs = zip(*points)
assert abs((min(xs) + max(xs) + 1) / 2 - width / 2) <= 3
assert abs((min(ys) + max(ys) + 1) / 2 - height / 2) <= 24
PY
		then return; fi
		sleep .08
	done
	echo "$name was not centered in the work area" >&2
	return 1
}

xdotool windowfocus "$window" mousemove --window "$window" 540 410
xdotool key super+shift+F9
wait_log "$log/wm.log" 'Keyboard layout: Russian'
wait_log "$log/wm.log" 'wl_keyboard#[0-9]+.modifiers\([0-9]+, [0-9]+, [0-9]+, [0-9]+, 1\)'
xdotool key super+d
wait_log "$log/wm.log" 'New layer surface launcher'
assert_centered fuzzel-russian
xdotool key Escape
xdotool key super+shift+F9
wait_log "$log/wm.log" 'Keyboard layout: English'
echo 'PASS: default session starts Foot and Waybar, and clients receive the configured keyboard group and repeat'

xdotool mousemove --window "$window" 22 18 click 1
assert_centered fuzzel
xdotool key Escape
if command -v wofi >/dev/null; then
	mkdir "$log/wofi-only"
	ln -s "$(command -v wofi)" "$log/wofi-only/wofi"
	if command -v bwrap >/dev/null; then
		ln -s "$(command -v bwrap)" "$log/wofi-only/bwrap"
	fi
	PATH="$log/wofi-only" "$wm" --launcher >"$log/wofi.log" 2>&1 &
	wofi_pid=$!
	pids+=("$wofi_pid")
	wait_log "$log/wm.log" 'New layer surface wofi'
	assert_centered wofi
	xdotool key Escape
	wait "$wofi_pid" || test "$?" -eq 1
	echo 'PASS: the Wofi fallback opens at the center as an overlay'
fi
echo 'PASS: the Waybar Applications button opens the centered Fuzzel overlay'

cp "$log/keyboard.toml" "$log/initial.toml"
sed -i 's/repeat_rate = 37/repeat_rate = 45/' "$log/keyboard.toml"
cat >>"$log/keyboard.toml" <<'TOML'

[outputs."WL-1"]
scale = 1.25
TOML
kill -HUP "$wm_pid"
wait_log "$log/wm.log" 'Reloaded configuration'
wait_log "$log/wm.log" 'wl_keyboard#[0-9]+.repeat_info\(45, 310\)'
for ((i=0; i<100; ++i)); do
	wayland-info >"$log/scaled"
	if grep -Eq 'logical_(width|size).*880' "$log/scaled"; then break; fi
	sleep .06
done
wait_log "$log/scaled" 'logical_(width|size).*880'
mv "$log/initial.toml" "$log/keyboard.toml"
kill -HUP "$wm_pid"
for ((i=0; i<100; ++i)); do
	wayland-info >"$log/unscaled"
	if grep -Eq 'logical_(width|size).*1100' "$log/unscaled"; then break; fi
	sleep .06
done
wait_log "$log/unscaled" 'logical_(width|size).*1100'
echo 'PASS: monitor scale and keyboard repeat update live, and scale returns to 1 when removed'
kill -TERM "$wm_pid"
wait "$wm_pid"
