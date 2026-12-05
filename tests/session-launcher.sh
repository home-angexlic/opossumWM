#!/usr/bin/env bash
set -euo pipefail
launcher=$(realpath "${1:-packaging/session/opossumwm-session}")
tmp=$(mktemp -d)
cp "$launcher" "$tmp/opossumwm-session"
launcher="$tmp/opossumwm-session"
mkdir "$tmp/shadow"
trap 'rm -rf -- "$tmp"' EXIT
# A missing or empty executable must report failure, not silently succeed.
if PATH="$tmp/shadow" /bin/sh "$launcher" >"$tmp/log" 2>&1; then exit 1; fi
grep -q 'missing' "$tmp/log"
touch "$tmp/opossumwm"
chmod +x "$tmp/opossumwm"
if PATH="$tmp/shadow" /bin/sh "$launcher" >"$tmp/log" 2>&1; then exit 1; fi
grep -q 'empty' "$tmp/log"
printf '#!/bin/sh\nexit 0\n' > "$tmp/opossumwm"
if PATH="$tmp/shadow" /bin/sh "$launcher" >"$tmp/log" 2>&1; then exit 1; fi
grep -q 'invalid executable' "$tmp/log"
cat > "$tmp/opossumwm" <<'SH'
#!/bin/sh
if [ "$1" = --version ]; then echo 'opossumWM 0.7.0'; exit; fi
printf '%s\n' "$@"
SH
PATH="$tmp/shadow" /bin/sh "$launcher" --verbose > "$tmp/args"
# A broken executable earlier in PATH cannot replace the packaged sibling.
printf '#!/bin/sh\nexit 0\n' > "$tmp/shadow/opossumwm"
chmod +x "$tmp/shadow/opossumwm"
printf '%s\n' --tty --desktop --verbose > "$tmp/expected"
cmp "$tmp/args" "$tmp/expected"
echo 'PASS: missing, zero-length and silent invalid executables rejected; valid session arguments preserved'
