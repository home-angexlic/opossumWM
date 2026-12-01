#!/usr/bin/env bash
# This deliberately damages files, exclusively in a disposable Arch test container.
set -euo pipefail
[[ $EUID == 0 && ${OPOSSUM_TEST_DISPOSABLE:-} == 1 ]] || { echo 'Requires root in an explicitly disposable Arch container.' >&2; exit 2; }
root=$(realpath "$1")
if pacman -Q opossumwm >/dev/null 2>&1; then echo 'Test requires no installed opossumwm package.' >&2; exit 2; fi
for file in /usr/bin/opossumwm /usr/share/wayland-sessions/opossumwm.desktop; do
 [[ ! -e $file && ! -L $file ]] || { echo "Refusing to replace existing fixture $file" >&2; exit 2; }
done
mkdir -p /usr/share/wayland-sessions
: > /usr/bin/opossumwm
chmod +x /usr/bin/opossumwm
: > /usr/share/wayland-sessions/opossumwm.desktop
# An invalid cached package beside PKGBUILD must be ignored, not reused.
: > "$root/packaging/arch/opossumwm-corrupt.pkg.tar.zst"
printf 'y\n' | runuser -u nobody -- "$root/install.sh" --no-deps
/usr/bin/opossumwm --version
pacman -Qkk opossumwm
[[ -s /usr/share/wayland-sessions/opossumwm.desktop ]]
find /var/backups/opossumwm -path '*/usr/bin/opossumwm' -size 0 | grep -q .
[[ ! -s $root/packaging/arch/opossumwm-corrupt.pkg.tar.zst ]]
# Repeat with files owned by the installed package, reproducing a truncated
# installed executable/session entry without removing pacman's ownership data.
: > /usr/bin/opossumwm
: > /usr/share/wayland-sessions/opossumwm.desktop
printf 'y\n' | runuser -u nobody -- "$root/install.sh" --no-deps
/usr/bin/opossumwm --version
pacman -Qkk opossumwm
[[ -s /usr/share/wayland-sessions/opossumwm.desktop ]]
# A different owner is a hard stop, even when automatic repair is enabled.
shim=$(mktemp -d /tmp/opossum-owner-test.XXXXXXXX)
chmod 755 "$shim"
cat > "$shim/pacman" <<'SH'
#!/bin/sh
if [ "$1" = -Qqo ] && [ "$3" = /usr/bin/opossumwm ]; then
 echo unrelated-package
 exit 0
fi
exec /usr/bin/pacman "$@"
SH
chmod 755 "$shim/pacman"
before=$(sha256sum /usr/bin/opossumwm)
if runuser -u nobody -- env PATH="$shim:/usr/bin" "$root/install.sh" --no-deps > "$shim/log" 2>&1; then
 cat "$shim/log"; echo 'Unexpectedly installed over another package owner' >&2; exit 1
fi
grep -q 'belongs to unrelated-package' "$shim/log"
[[ $(sha256sum /usr/bin/opossumwm) == "$before" ]]
rm -rf -- "$shim"
echo 'PASS: unowned conflicts backed up; cached corruption ignored; owned truncated files repaired; foreign ownership refused'
