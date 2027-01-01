#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Build and test the firmware for one lamp on Linux x86_64. Never flashes a lamp.
set -euo pipefail

usage() {
  cat <<'EOF'
Usage: ports/mt7697n/build.sh LAMP [--config-override]

LAMP is ceiling3, ceiling4 or ylxd01yl (Ceiling 1). Use the one that matches the lamp.
--config-override also compiles in tasmota/user_config_override.h, for example with Wi-Fi
credentials. Never share a firmware built that way.

The first run downloads the SDK and compilers into vendor/ and downloads/ next to this
checkout and needs about 2 GB of disk space.
EOF
}
fail() { echo "build.sh: $*" >&2; exit 1; }

lamp= override=()
for argument in "$@"; do
  case "$argument" in
    ceiling3|ceiling4|ylxd01yl) [ -z "$lamp" ] || fail "give only one lamp"; lamp=$argument ;;
    --config-override) override=(--config-override) ;;
    -h|--help) usage; exit ;;
    *) usage >&2; fail "unknown argument: $argument" ;;
  esac
done
[ -n "$lamp" ] || { usage >&2; exit 1; }

[ "$(uname -s) $(uname -m)" = "Linux x86_64" ] || fail "only Linux x86_64 is supported, see ports/mt7697n/README.md"
port=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
root=$(cd "$port/../.." && pwd)
vendor=$(dirname "$root")/vendor
cd "$root"
for tool in git g++ "${PYTHON:=python3}"; do
  command -v "$tool" >/dev/null || fail "$tool is missing"
done
"$PYTHON" -c 'import sys; sys.exit(sys.version_info < (3, 12))' || fail "Python 3.12 or newer is required (set PYTHON to choose one)"
[ ${#override[@]} -eq 0 ] || [ -f tasmota/user_config_override.h ] || fail "tasmota/user_config_override.h is missing"

log=$port/build/build-$lamp.log
mkdir -p "$port/build"
: > "$log"
step() {  # Show one line per step and the log only after a failure.
  echo "== $1"
  shift
  "$@" >> "$log" 2>&1 || { tail -n 25 "$log" >&2; fail "failed, complete log: $log"; }
}

python=$root/.venv/bin/python
if ! "$python" -c 'import pip' 2>/dev/null; then
  step "Creating .venv" "$PYTHON" -m venv .venv
fi
step "Installing test tools" "$python" -m pip install --disable-pip-version-check -r ports/mt7697n/tests/requirements-arm.txt

# Fetch again only if the pinned versions changed or the last attempt was interrupted.
pins=$(cat "$port/bootstrap.py" "$port/bootloader.py" | sha256sum | cut -d' ' -f1)
if [ "$(cat "$vendor/.bootstrap" 2>/dev/null)" != "$pins" ]; then
  step "Downloading SDK and compilers (first run only)" "$python" ports/mt7697n/bootstrap.py --modern
  echo "$pins" > "$vendor/.bootstrap"
fi

step "Testing on this computer" "$python" ports/mt7697n/tests/run.py --cxx g++
step "Building for $lamp" "$python" ports/mt7697n/build.py --application --compiler gcc13-sdk-runtime --lamp "$lamp" "${override[@]}"
step "Testing the ARM code" "$python" ports/mt7697n/tests/arm_runtime_test.py
step "Testing the update package" "$python" ports/mt7697n/tests/package_elf_test.py

# Name the lamp: the packages of different lamps must not be mixed up.
package=$port/build/tasmota-ota-$lamp${override:+-private}.bin
cp "$port/build/tasmota-gcc13-sdk-runtime/tasmota-ota.bin" "$package"
echo
echo "Update package for $lamp: $package"
if [ ${#override[@]} -ne 0 ]; then
  echo "It contains your user_config_override.h. Do not share it."
fi
echo "For a converted lamp only. See README.md (updating) and ports/mt7697n/INSTALLATION.md."
