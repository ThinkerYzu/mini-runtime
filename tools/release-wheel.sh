#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
set -euo pipefail

if [[ $# != 2 ]]; then
  echo "Usage: tools/release-wheel.sh VERSION OUTPUT_DIRECTORY" >&2
  exit 2
fi
repo=$(cd -- "$(dirname -- "$0")/.." && pwd -P)
output=$(realpath -m -- "$2")
cd "$repo"
if ! git diff --quiet HEAD --; then
  echo "Release builds require a clean tracked checkout." >&2
  exit 1
fi

source /etc/os-release
if [[ $ID != ubuntu || $VERSION_ID != 24.04 || $(uname -m) != x86_64 ]]; then
  echo "Use Ubuntu 24.04 x86_64 for the manylinux_2_39 release build." >&2
  exit 1
fi

work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cache=$(realpath -m -- "${TABBRAID_BUILD_CACHE:-$work/cache}")
mozilla=$(realpath -m -- "${TABBRAID_MOZILLA_SOURCE:-$repo/firefox-source}")
jobs=${TABBRAID_BUILD_JOBS:-8}
if [[ -z ${TABBRAID_MOZILLA_SOURCE:-} ]]; then
  python3 tools/build.py --fetch-only
fi

export CC=clang CXX=clang++
export CARGO_BUILD_JOBS="$jobs"
export SOURCE_DATE_EPOCH
SOURCE_DATE_EPOCH=$(git show -s --format=%ct HEAD)
export CFLAGS="" RUSTFLAGS=""
paths=("$mozilla" "$cache" "$repo" "${CARGO_HOME:-$HOME/.cargo}" "${RUSTUP_HOME:-$HOME/.rustup}")
labels=(mozilla engine tabbraid cargo rustup)
for i in "${!paths[@]}"; do
  from=${paths[i]%/}
  to=/usr/src/${labels[i]}
  export CFLAGS="${CFLAGS:+$CFLAGS }-ffile-prefix-map=$from=$to"
  export RUSTFLAGS="${RUSTFLAGS:+$RUSTFLAGS }--remap-path-prefix=$from=$to"
done
export CXXFLAGS="$CFLAGS"

python3 tools/build.py --source "$mozilla" --cache "$cache" --jobs "$jobs"
# Cargo's metadata may need dev dependencies even though they are excluded from the notices.
cargo fetch --locked --target x86_64-unknown-linux-gnu --manifest-path mrt-js/Cargo.toml
cargo fetch --locked --target x86_64-unknown-linux-gnu --manifest-path mrt-api/Cargo.toml
revision=$(python3 -c 'import json; print(json.load(open("tools/engine/source.json"))["revision"])')
python3 tools/wheel-notices.py "$work/notices" --mozilla-source "$mozilla" \
  --engine-objdir "$cache/$revision/obj"
python3 tools/build-wheel.py --version "$1" --mozilla-source "$mozilla" \
  --additional-licenses "$work/notices" --out-dir "$work/wheel"

plat=manylinux_2_39_x86_64
uvx --from auditwheel==6.8.2 auditwheel repair --only-plat --plat "$plat" \
  --wheel-dir "$work/repaired" "$work/wheel/"*.whl
wheels=("$work/repaired/"*-"$plat".whl)
python3 - "${wheels[0]}" "$work/notices" "${paths[@]}" "$HOME" "$work" <<'PY'
from email import message_from_bytes
from pathlib import Path
import sys
from zipfile import ZipFile

from_notices = Path(sys.argv[2])
expected = {"LICENSE", "licenses/Firefox-LICENSE", "licenses/license.html",
            "licenses/HarfBuzz-COPYING", "licenses/source-locations.txt"}
expected.update(f"licenses/{path.relative_to(from_notices).as_posix()}"
                for path in from_notices.rglob("*") if path.is_file())
with ZipFile(sys.argv[1]) as wheel:
    metadata = next(name for name in wheel.namelist() if name.endswith(".dist-info/METADATA"))
    declared = set(message_from_bytes(wheel.read(metadata)).get_all("License-File", []))
    prefix = metadata.removesuffix("METADATA") + "licenses/"
    if declared != expected or not all(prefix + name in wheel.namelist() for name in expected):
        raise SystemExit("wheel is missing expected license files or metadata")
    binaries = [name for name in wheel.namelist()
                if Path(name).name in {"realsite", "mrt-api"} or ".so" in Path(name).name]
    for name in binaries:
        payload = wheel.read(name)
        classes = ("Mozilla source", "engine objects", "TabBraid checkout", "Cargo home",
                   "Rustup home", "user home", "wheel staging directory")
        matches = []
        for label, path in zip(classes, sys.argv[3:], strict=True):
            prefix = path.rstrip("/").encode()
            if prefix + b"/" in payload or prefix + b"\0" in payload:
                matches.append(label)
        if matches:
            raise SystemExit(f"{name}: contains an unremapped build path ({', '.join(matches)})")
PY
uvx --from auditwheel==6.8.2 auditwheel show "${wheels[0]}"
mkdir -p "$output"
cp -- "${wheels[0]}" "$output/"
