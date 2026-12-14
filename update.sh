#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
if ! git -C "$root" fsck --connectivity-only --no-reflogs >/dev/null 2>&1; then
    fresh="${root}-recovery-$(date +%Y%m%d%H%M%S)"
    printf 'Checkout is damaged. Cloning a fresh release to %s; the old folder is untouched.\n' "$fresh" >&2
    git clone --branch release/opossumwm-0.1.0 --single-branch https://github.com/home-angexlic/opossumWM.git "$fresh"
    exec "$fresh/install.sh"
fi
git -C "$root" pull --ff-only
# Pacman ownership may be damaged after an interrupted install. The recovery
# installer validates and backs up only the conflicting opossumWM files.
if ! pacman -Qkk opossumwm >/dev/null 2>&1; then
    printf 'Installed package files need repair; using the verified installer.\n' >&2
    exec "$root/install.sh"
fi
cd "$root/packaging/arch"
exec makepkg -Cfsi
