#!/usr/bin/env bash
# Real rendered frames for each workspace style, including hot reload.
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
weston -B x11 --renderer=pixman --shell=kiosk-shell.so --width=800 --height=600 --idle-time=0 --no-config --socket=animation-host --log="$tmp/weston.log" >"$tmp/host.log" 2>&1 &
host=$!
wait_for 'test -S "$XDG_RUNTIME_DIR/animation-host"'
printf '[colors]\nbackground=cc4422\n' > "$tmp/foot.ini"
cat > "$tmp/start" <<SCRIPT
#!/bin/sh
exec foot -c "$tmp/foot.ini" --app-id=workspace.proof sh -c 'sleep 1000'
SCRIPT
chmod +x "$tmp/start"
write_config() {
 cat > "$tmp/config.toml" <<TOML
[theme]
background="#101010"
[animations.window]
duration_ms=0
[animations.workspace]
style="$1"
duration_ms=1000
easing="linear"
initial_opacity=0.0
TOML
}
write_config workspace-sweep
WAYLAND_DISPLAY=animation-host WLR_RENDERER=pixman "$wm" --nested --verbose --config "$tmp/config.toml" --startup "$tmp/start" >"$tmp/wm.log" 2>&1 &
child=$!
wait_for 'grep -q "Mapped workspace.proof" "$tmp/wm.log"'
socket=$(sed -n 's/^WAYLAND_DISPLAY=//p' "$tmp/wm.log" | head -1)
window=$(xdotool search --onlyvisible --class 'weston' | head -1)
xdotool windowfocus "$window"
sleep .3
snap() { WAYLAND_DISPLAY="$socket" grim "$tmp/$1.png"; }
snap settled
for style in workspace-sweep workspace-lift workspace-crossfade workspace-focus; do
 before=$(grep -c 'Reloaded configuration' "$tmp/wm.log" || true)
 write_config "$style"
 wait_for '[[ $(grep -c "Reloaded configuration" "$tmp/wm.log" || true) -gt $before ]]'
 xdotool key super+2
 sleep .3
 snap "$style-out"
 sleep .9
 snap empty
 xdotool key super+1
 sleep .3
 snap "$style-in"
 sleep .9
 snap "$style-settled"
done
python - "$tmp" <<'PY'
import sys
from pathlib import Path
from PIL import Image, ImageChops
p=Path(sys.argv[1])
settled=Image.open(p/'settled.png').convert('RGB')
empty=Image.open(p/'empty.png').convert('RGB')
for style in ['workspace-sweep','workspace-lift','workspace-crossfade','workspace-focus']:
 for direction in ['in','out']:
  frame=Image.open(p/f'{style}-{direction}.png').convert('RGB')
  assert ImageChops.difference(frame,settled).getbbox(), (style,direction,'no transition')
  assert ImageChops.difference(frame,empty).getbbox(), (style,direction,'instant switch')
 final=Image.open(p/f'{style}-settled.png').convert('RGB')
 assert ImageChops.difference(final,settled).getbbox() is None, (style,'did not settle')
# Distinct movement axes and monitor-centered scaling must produce distinct frames.
for a,b in [('workspace-sweep','workspace-lift'),('workspace-crossfade','workspace-focus')]:
 assert ImageChops.difference(Image.open(p/f'{a}-in.png'),Image.open(p/f'{b}-in.png')).getbbox()
print('PASS: all four workspace styles render distinct intermediate frames, settle, and reload live')
PY
success=1
