#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
set -euo pipefail

repo=$(cd -- "$(dirname -- "$0")/.." && pwd -P)
fixture=$(mktemp -d)
trap 'rm -rf -- "$fixture"' EXIT
cp "$repo/bench/test_mcp.py" "$repo/tools/requirements-mcp.txt" "$fixture/"
cp "$(command -v uv)" "$(command -v uvx)" "$fixture/"

case ${1:-} in
  --wheel)
    wheel=$(realpath -e -- "$2")
    package=(--volume "$wheel:/wheel/${wheel##*/}:ro" --env "MRT_TEST_WHEEL=/wheel/${wheel##*/}")
    ;;
  --pypi)
    package=(--env "MRT_TEST_PYPI_VERSION=$2")
    ;;
  *)
    echo "Usage: tools/smoke-wheel.sh --wheel FILE | --pypi VERSION" >&2
    exit 2
    ;;
esac

docker run --rm --volume "$fixture:/fixture:ro" "${package[@]}" ubuntu:24.04 bash -euc '
  apt-get update
  apt-get install -y --no-install-recommends ca-certificates python3 python3-venv \
    libstdc++6 zlib1g fontconfig fonts-dejavu-core
  export PATH="/fixture:$PATH" UV_PYTHON=3.12 UV_NO_CONFIG=1
  uv venv /tmp/mcp
  uv pip install --python /tmp/mcp/bin/python -r /fixture/requirements-mcp.txt
  /tmp/mcp/bin/python /fixture/test_mcp.py Stdio -v
'
