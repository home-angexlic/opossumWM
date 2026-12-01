#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build as the logged-in user; use pacman for installation and ownership.
set -euo pipefail
fail() { printf 'opossumWM installer: %s\n' "$*" >&2; exit 1; }
[[ $EUID != 0 ]] || fail 'Run this as your normal user. It requests sudo only when needed.'
flags=(--syncdeps)
case ${1:-} in
 --no-deps) flags=(--nodeps); shift ;; # For prepared build/test environments.
 --help) echo 'Usage: tools/install-arch.sh [--no-deps]'; exit 0 ;;
esac
[[ $# == 0 ]] || fail 'Unexpected arguments; use --help.'
for command in makepkg pacman bsdtar readelf sudo; do
 command -v "$command" >/dev/null || fail "Missing $command; install git and base-devel on Arch Linux."
done
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
# A separate directory also avoids stale source, staging trees, and truncated
# cached archives. Never delete or reuse the user's existing build products.
work=$(mktemp -d "${TMPDIR:-/tmp}/opossumwm-install.XXXXXXXX")
trap 'status=$?; if ((status)); then printf "Build and diagnostic files retained at %s\n" "$work" >&2; else rm -rf -- "$work"; fi' EXIT
printf 'Building a fresh package in %s\n' "$work"
cp -- "$root/packaging/arch/PKGBUILD" "$work/"
cp -- "$root/packaging/arch/opossumwm-"*.tar.gz "$work/"
cd -- "$work"
# Space is required for compilation, staging and the replacement package.
available=$(df -Pk . | awk 'END {print $4}')
[[ $available =~ ^[0-9]+$ && $available -ge 524288 ]] || fail 'Less than 512 MiB free in the build filesystem.'
makepkg --cleanbuild --force "${flags[@]}"
mapfile -t packages < <(makepkg --packagelist)
[[ ${#packages[@]} == 1 ]] || fail 'Expected one main package; debug packages must be disabled in PKGBUILD.'
package=${packages[0]}
pacman -Qp -- "$package" >/dev/null || fail 'The built archive has invalid package metadata.'
# Reject unsafe archive paths before extracting or deriving overwrite paths.
while IFS= read -r entry; do
 entry=${entry#./}
 case "$entry" in /*|../*|*/../*|*/..|*','*|*'['*|*']'*|*'?'*|*'*'*) fail "Unexpected archive path: $entry" ;; esac
done < <(bsdtar -tf "$package")
mkdir verify
bsdtar -xf "$package" -C verify
for binary in opossumwm opossumwm-fx; do
 [[ -s verify/usr/bin/$binary && -x verify/usr/bin/$binary ]] || fail "Missing or empty $binary in built package."
 readelf -h "verify/usr/bin/$binary" >/dev/null || fail "Invalid ELF executable: $binary"
 [[ $("$work/verify/usr/bin/$binary" --version) == 'opossumWM '* ]] || fail "Version check failed for $binary."
done
for file in usr/bin/opossumwm-session usr/lib/opossumwm-outputs usr/share/wayland-sessions/opossumwm.desktop usr/share/opossumwm/config.toml; do
 [[ -s verify/$file ]] || fail "Empty or missing required file: $file"
done
"$work/verify/usr/bin/opossumwm" --config "$work/verify/usr/share/opossumwm/config.toml" --check-config
# Repair only files in this validated package. Never bypass another package's
# ownership or overwrite the user's home configuration.
conflicts=()
while IFS= read -r -d '' staged; do
 relative=${staged#verify/}
 case "$relative" in
  .PKGINFO|.BUILDINFO|.MTREE) continue ;;
  usr/bin/opossumwm|usr/bin/opossumwm-fx|usr/bin/opossumwm-session|usr/lib/opossumwm-outputs|usr/share/opossumwm/*|usr/share/licenses/opossumwm/*|usr/share/wayland-sessions/opossumwm.desktop|usr/share/xdg-desktop-portal/opossumwm-portals.conf|etc/xdg/xdg-desktop-portal-wlr/opossumwm) ;;
  *) fail "File is outside the expected opossumWM installation: $relative" ;;
 esac
 target=/$relative
 [[ -e $target || -L $target ]] || continue
 [[ ! -d $target ]] || fail "A directory conflicts with a package file: $target"
 if owner=$(pacman -Qqo -- "$target" 2>/dev/null); then
  [[ $owner == opossumwm ]] || fail "$target belongs to $owner. Resolve that package conflict first."
 else
  conflicts+=("$relative")
 fi
done < <(find verify -mindepth 1 \( -type f -o -type l \) -print0)
args=()
if ((${#conflicts[@]})); then
 backup=/var/backups/opossumwm/$(date -u +%Y%m%dT%H%M%SZ)-$$
 printf 'Backing up %s unowned conflicting files to %s\n' "${#conflicts[@]}" "$backup"
 for relative in "${conflicts[@]}"; do
  sudo install -d -m 700 -- "$backup/$(dirname -- "$relative")"
  sudo cp -a -- "/$relative" "$backup/$relative"
 done
 overwrite=$(IFS=,; echo "${conflicts[*]}")
 args+=(--overwrite "$overwrite")
fi
sudo pacman -U "${args[@]}" -- "$package"
# Check the installed files, not just the temporary staged copies.
[[ $(/usr/bin/opossumwm --version) == 'opossumWM '* ]] || fail 'Installed executable failed verification.'
pacman -Qkk opossumwm || fail 'Installed file verification failed; see pacman output above.'
sync
printf '\nInstallation verified. Your personal configuration was preserved.\nLog out and back in, or run opossumwm-session from a TTY.\n'
