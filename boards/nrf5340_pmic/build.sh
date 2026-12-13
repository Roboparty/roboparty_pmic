#!/usr/bin/env bash
set -euo pipefail

app_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_root=$(cd -- "$app_dir/../../../.." && pwd)
: "${ZEPHYR_BASE:?Set ZEPHYR_BASE to the Zephyr source directory and activate its Python environment}"
build_dir=${PMIC_BUILD_DIR:-"$repo_root/test/tmp/nrf5340-pmic-build"}

# Invoke within the west workspace even when called from the firmware repository.
cd -- "$ZEPHYR_BASE"
exec west build -b nrf5340dk/nrf5340/cpuapp -d "$build_dir" "$app_dir" "$@"
