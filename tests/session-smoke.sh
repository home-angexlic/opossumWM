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
mkdir -p "$log/bin"
cat >"$log/bin/wpctl" <<'MOCK'
#!/bin/sh
printf '%s\n' "$*" >>"$XDG_RUNTIME_DIR/media-keys.log"
MOCK
chmod +x "$log/bin/wpctl"
export PATH="$log/bin:$PATH"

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
	local path=$1 pattern=$2 count=${3:-1}
	for ((i=0; i<125; ++i)); do
		if [[ -f $path ]] && (( $(grep -Ec -- "$pattern" "$path" || true) >= count )); then return; fi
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
xdotool windowfocus "$window" mousemove --window "$window" 540 410
xdotool key super+shift+F9
wait_log "$log/wm.log" 'Keyboard layout: Russian'
wait_log "$log/wm.log" 'wl_keyboard#[0-9]+.modifiers\([0-9]+, [0-9]+, [0-9]+, [0-9]+, 1\)'
leave='wl_keyboard#[0-9]+.leave\('
leaves=$(grep -Ec "$leave" "$log/wm.log" || true)
xdotool key super+d
wait_log "$log/wm.log" 'New layer surface rofi'
wait_log "$log/wm.log" "$leave" "$((leaves + 1))"
xdotool key Escape
xdotool key super+shift+F9
wait_log "$log/wm.log" 'Keyboard layout: English'
echo 'PASS: default session starts Foot and Waybar, and clients receive the configured keyboard group and repeat'
xdotool key XF86AudioRaiseVolume XF86AudioLowerVolume XF86AudioMute
wait_log "$XDG_RUNTIME_DIR/media-keys.log" '^set-volume -l 1.0 @DEFAULT_AUDIO_SINK@ 5%\+$'
wait_log "$XDG_RUNTIME_DIR/media-keys.log" '^set-volume @DEFAULT_AUDIO_SINK@ 5%-$'
wait_log "$XDG_RUNTIME_DIR/media-keys.log" '^set-mute @DEFAULT_AUDIO_SINK@ toggle$'
echo 'PASS: media keys invoke volume up, down and mute without Super'


xdotool mousemove --window "$window" 8 18 click 1
wait_log "$log/wm.log" 'New layer surface rofi' 2
xdotool key Escape
echo 'PASS: the Waybar Applications button opens Rofi'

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

"$wm" --list-outputs >"$log/outputs.toml"
grep -q '^\[outputs\."WL-1"\]' "$log/outputs.toml"
"$wm" --check-config --config "$log/outputs.toml"
echo 'PASS: monitor discovery returns valid copyable TOML'

for selection in regular primary; do
	flags=()
	if [[ $selection == primary ]]; then flags+=(--primary); fi
	printf '%s' "persistent $selection" | wl-copy --foreground "${flags[@]}" >"$log/copy.log" 2>&1 &
	copy=$!
	pids+=("$copy")
	# The original owner is replaced only after the persistence helper has read its content.
	for ((i=0; i<100; ++i)); do
		if ! kill -0 "$copy" 2>/dev/null; then break; fi
		sleep .06
	done
	if kill -0 "$copy" 2>/dev/null; then
		echo 'Clipboard persistence did not take ownership' >&2
		exit 1
	fi
	wait "$copy"
	test "$(timeout 4 wl-paste --no-newline "${flags[@]}")" = "persistent $selection"
done
echo 'PASS: regular and primary clipboard survive their original owners exiting'

kill -TERM "$wm_pid"
wait "$wm_pid"
