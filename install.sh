#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
exec "$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)/tools/install-arch.sh" "$@"
