#!/usr/bin/env bash
# Real rendered frames for each workspace style, including hot reload.
set -euo pipefail
wm=$(realpath "$1")
tmp=$(mktemp -d)
export XDG_RUNTIME_DIR="$tmp/runtime"
mkdir -m 700 "$XDG_RUNTIME_DIR"
unset WAYLAND_SOCKET
host= child= parent=
host_flags=()
wm_flags=()
if [[ ${OPOSSUM_TEST_TWO_OUTPUTS:-0} == 1 ]]; then host_flags=(--width=1600); wm_flags=(--outputs 2); fi
cleanup() {
 for pid in "$child" "$parent" "$host"; do if [[ -n $pid ]]; then kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; fi; done
 if [[ ${success:-0} == 1 && ${OPOSSUM_KEEP_TEST_FRAMES:-0} != 1 ]]; then rm -rf "$tmp"; else echo "Logs: $tmp"; fi
}
trap cleanup EXIT
wait_for() {
 for ((i=0;i<80;i++)); do if eval "$1"; then return; fi; sleep .1; done
 cat "$tmp/wm.log"; return 1
}
weston -B x11 --renderer=pixman --shell=kiosk-shell.so --width=800 --height=600 "${host_flags[@]}" --idle-time=0 --no-config --socket=animation-host --log="$tmp/weston.log" >"$tmp/host.log" 2>&1 &
host=$!
wait_for 'test -S "$XDG_RUNTIME_DIR/animation-host"'
printf '[colors-dark]\nbackground=cc4422\n' > "$tmp/foot.ini"
printf '[colors-dark]\nbackground=2244cc\n' > "$tmp/second.ini"
cat > "$tmp/start" <<SCRIPT
#!/bin/sh
foot -c "$tmp/second.ini" --app-id=workspace.second sh -c 'sleep 1000' &
exec foot -c "$tmp/foot.ini" --app-id=workspace.proof sh -c 'sleep 1000'
SCRIPT
if [[ ${OPOSSUM_TEST_TWO_OUTPUTS:-0} == 1 ]]; then
 printf '[colors-dark]\nbackground=228844\n' > "$tmp/guard.ini"
 sed -i "2a foot -c \"$tmp/guard.ini\" --app-id=workspace.guard sh -c 'sleep 1000' &" "$tmp/start"
fi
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
[[rules]]
app_id="workspace.second"
workspace=2
output="WL-1"
[[rules]]
app_id="workspace.proof"
output="WL-1"
[[rules]]
app_id="workspace.guard"
output="WL-2"
[keys]
"Alt+1"="workspace:1"
"Alt+2"="workspace:2"
TOML
}
write_config workspace-sweep
parent_socket=animation-host
if [[ ${OPOSSUM_TEST_TWO_OUTPUTS:-0} == 1 ]]; then
 printf '[general]\ngaps_inner=0\ngaps_outer=0\n' > "$tmp/parent.toml"
 WAYLAND_DISPLAY=animation-host WLR_RENDERER=pixman "$wm" --nested --no-animations --no-decorations --no-shadows --config "$tmp/parent.toml" >"$tmp/parent.log" 2>&1 &
 parent=$!
 wait_for 'grep -q "^WAYLAND_DISPLAY=" "$tmp/parent.log"'
 parent_socket=$(sed -n 's/^WAYLAND_DISPLAY=//p' "$tmp/parent.log" | head -1)
fi
WAYLAND_DISPLAY="$parent_socket" WLR_RENDERER=pixman "$wm" --nested "${wm_flags[@]}" --verbose --config "$tmp/config.toml" --startup "$tmp/start" >"$tmp/wm.log" 2>&1 &
child=$!
wait_for 'grep -q "Mapped workspace.proof" "$tmp/wm.log"'
wait_for 'grep -q "Mapped workspace.second" "$tmp/wm.log"'
socket=$(sed -n 's/^WAYLAND_DISPLAY=//p' "$tmp/wm.log" | head -1)
window=$(xdotool search --onlyvisible --class 'weston' | head -1)
xdotool windowfocus "$window"
xdotool mousemove --window "$window" 400 300 click 1
sleep .3
snap() {
 WAYLAND_DISPLAY="$socket" timeout 5 grim -o WL-1 "$tmp/$1.png"
 if [[ ${OPOSSUM_TEST_TWO_OUTPUTS:-0} == 1 ]]; then
  WAYLAND_DISPLAY="$socket" timeout 5 grim -o WL-2 "$tmp/$1-guard.png"
 fi
}
snap settled
xdotool key alt+2
sleep 1.2
snap second
xdotool key alt+1
sleep 1.2
for style in workspace-sweep workspace-lift workspace-crossfade workspace-focus workspace-push workspace-cover; do
 before=$(grep -c 'Reloaded configuration' "$tmp/wm.log" || true)
 write_config "$style"
 wait_for '[[ $(grep -c "Reloaded configuration" "$tmp/wm.log" || true) -gt $before ]]'
 xdotool key alt+2
 sleep .3
 snap "$style-out"
 sleep .9
 snap empty
 xdotool key alt+1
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
empty=Image.open(p/'second.png').convert('RGB')
for style in ['workspace-sweep','workspace-lift','workspace-crossfade','workspace-focus','workspace-push','workspace-cover']:
 for direction in ['in','out']:
  frame=Image.open(p/f'{style}-{direction}.png').convert('RGB')
  assert ImageChops.difference(frame,settled).getbbox(), (style,direction,'no transition')
  assert ImageChops.difference(frame,empty).getbbox(), (style,direction,'instant switch')
 final=Image.open(p/f'{style}-settled.png').convert('RGB')
 assert ImageChops.difference(final,settled).getbbox() is None, (style,'did not settle')
# Distinct movement axes and monitor-centered scaling must produce distinct frames.
for a,b in [('workspace-sweep','workspace-lift'),('workspace-crossfade','workspace-focus'),('workspace-push','workspace-cover')]:
 assert ImageChops.difference(Image.open(p/f'{a}-in.png'),Image.open(p/f'{b}-in.png')).getbbox()
for guard in p.glob('*-guard.png'):
 assert ImageChops.difference(Image.open(guard).convert('RGB'),Image.open(p/'settled-guard.png').convert('RGB')).getbbox() is None, (guard.name,'transition leaked to other monitor')
# Push and cover travel without overlapping translucent desktops.
for style in ['workspace-push','workspace-cover']:
 image=Image.open(p/f'{style}-in.png').convert('RGB')
 row=[image.getpixel((x,300)) for x in range(20,780)]
 assert (204,68,34) in row and (34,68,204) in row, (style,'missing opaque desktop regions')
print('PASS: all six workspace styles render distinct intermediate frames, settle, and reload live')
PY
# Interrupt repeatedly, then reload midway through a transition. Live windows
# must return and old snapshots must not remain after the final switch.
xdotool key alt+2
sleep .1
xdotool key alt+1
sleep .1
xdotool key alt+2
sleep .1
write_config workspace-push
sleep .3
xdotool key alt+1
sleep 1.2
snap rapid-final
python - "$tmp" <<'PYRAPID'
from PIL import Image, ImageChops
from pathlib import Path
import sys
p=Path(sys.argv[1])
assert ImageChops.difference(Image.open(p/'rapid-final.png'),Image.open(p/'settled.png')).getbbox() is None
print('PASS: rapid switching and reload restore live windows')
PYRAPID
success=1
