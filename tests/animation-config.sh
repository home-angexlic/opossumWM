#!/usr/bin/env bash
set -Eeuo pipefail
wm=$(realpath "${1:?Usage: animation-config.sh OPOSSUMWM}")
log=$(mktemp -d)
trap 'rm -rf "$log"' EXIT
for style in slide fade zoom pop scale slide-fade slide-zoom expand; do
    printf '[animations.window]\nstyle = "%s"\neasing = [0.16, 1.0, 0.3, 1.0]\n' "$style" >"$log/config.toml"
    "$wm" --check-config --config "$log/config.toml"
done
for style in slide fade zoom pop scale slide-fade slide-zoom; do
    printf '[animations.workspace]\nstyle = "%s"\n' "$style" >"$log/config.toml"
    "$wm" --check-config --config "$log/config.toml"
done
cat >"$log/config.toml" <<'TOML'
[pointer]
accel_profile = "flat"
accel_speed = 0.0
[animations.dialog_open]
style = "pop"
[animations.dialog_close]
style = "expand"
[[rules]]
app_id = "my.game"
[rules.animations]
enabled = false
[[rules]]
app_id = "foot"
[rules.animations.window_open]
style = "slide-zoom"
easing = [0.2, 1.2, 0.3, 1.0]
duration_ms = 300
TOML
"$wm" --check-config --config "$log/config.toml"
for easing in '[1.1, 0.0, 0.2, 1.0]' '[0.2, 0.0, 0.5]' '[0.2, "bad", 0.5, 1.0]' '[0.2, nan, 0.5, 1.0]'; do
    printf '[animations.window]\neasing = %s\n' "$easing" >"$log/config.toml"
    if "$wm" --check-config --config "$log/config.toml" >"$log/invalid.log" 2>&1; then
        echo "Accepted invalid easing $easing" >&2
        exit 1
    fi
done
printf '[[rules]]\napp_id = "foot"\n[rules.animations]\nworkspace = "fade"\n' >"$log/config.toml"
if "$wm" --check-config --config "$log/config.toml" >"$log/invalid.log" 2>&1; then
    echo 'Accepted per-app workspace override' >&2
    exit 1
fi
echo 'PASS: window, workspace, dialog, app and mouse configuration; invalid easing rejected'
