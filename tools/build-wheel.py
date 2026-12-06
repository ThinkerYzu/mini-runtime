#!/usr/bin/env python3
"""Build a Linux x86_64 wheel from the compiled standalone viewer."""
import argparse
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
REALSITE = Path("mrt-js/target/release/realsite")
API = Path("mrt-api/target/release/mrt-api")
FILES = (
    "tools/view.py",
    "tools/requirements-mcp.txt",
    "bench/browser_env.js",
    "bench/crypto_bridge.js",
    "bench/firefox_exit.py",
    "bench/firefox_process_files.py",
    "bench/heap_compress.py",
    "bench/http_viewer.py",
    "bench/idb_bridge.js",
    "bench/mcp_service.py",
    "bench/mini_realsites.py",
    "bench/replay.py",
    "bench/runtime_control.js",
    "bench/runtime_control.py",
    "bench/viewer_asgi.py",
    "bench/viewer_windows.py",
    "bench/webgl_bridge.js",
    "bench/webgl_dummy.py",
    "bench/http-viewer/adopted.js",
    "bench/http-viewer/canvas2d.js",
    "bench/http-viewer/index.html",
    "bench/http-viewer/media.js",
    "bench/http-viewer/viewer.js",
    "bench/http-viewer/webgl.js",
    "mrt-js/glue/clone_codec.js",
)


def linked_libraries(binary):
    # Use the artifact's own loader configuration to select the engine.
    env = {key: value for key, value in os.environ.items() if not key.startswith("LD_")}
    output = subprocess.check_output(["ldd", binary], text=True, env=env)
    libraries = {}
    for line in output.splitlines():
        name, arrow, target = line.strip().partition(" => ")
        if arrow:
            if target == "not found":
                raise ValueError(f"{binary.name}: missing shared library {name}")
            libraries[name] = Path(target.rsplit(" (", 1)[0])
    return libraries


def copy_file(source, target):
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, target)


def stage_binaries(package, soname):
    for relative in (REALSITE, API):
        if not os.access(ROOT / relative, os.X_OK):
            raise ValueError(f"missing executable {relative}; run python3 tools/build.py first")
        copy_file(ROOT / relative, package / relative)
    engine = linked_libraries(ROOT / REALSITE).get(soname)
    if engine is None:
        raise ValueError(f"{REALSITE} does not link the pinned engine {soname}")
    bundled_engine = package / REALSITE.parent / "lib" / soname
    copy_file(engine, bundled_engine)
    subprocess.run(["strip", "--strip-debug", package / REALSITE, package / API, bundled_engine], check=True)
    subprocess.run(["patchelf", "--set-rpath", "$ORIGIN/lib", package / REALSITE], check=True)
    selected = linked_libraries(package / REALSITE).get(soname)
    if selected is None or selected.resolve() != bundled_engine.resolve():
        raise ValueError("staged realsite did not resolve the bundled SpiderMonkey")
    linked_libraries(package / API)


def stage_metadata(stage, version):
    requirements = (ROOT / "tools/requirements-mcp.txt").read_text().splitlines()
    dependencies = [line for line in requirements if line and not line.startswith("#")]
    # JSON strings and these arrays have the same syntax in TOML.
    (stage / "pyproject.toml").write_text(f"""\
[build-system]
requires = ["hatchling==1.27.0"]
build-backend = "hatchling.build"

[project]
name = "tabbraid"
version = {json.dumps(version)}
description = "TabBraid, the standalone mini-runtime viewer and MCP server"
requires-python = ">=3.11"
dependencies = {json.dumps(dependencies)}

[project.scripts]
tabbraid = "mini_runtime.tools.view:main"
mini-runtime-viewer = "mini_runtime.tools.view:main"
mini-runtime = "mini_runtime.tools.view:main"

[tool.hatch.build.targets.wheel]
packages = ["mini_runtime"]

[tool.hatch.build.targets.wheel.hooks.custom]
""")
    (stage / "hatch_build.py").write_text("""\
from hatchling.builders.hooks.plugin.interface import BuildHookInterface


class CustomBuildHook(BuildHookInterface):
    def initialize(self, version, build_data):
        build_data["pure_python"] = False
        build_data["tag"] = "py3-none-linux_x86_64"
""")


def build(args):
    pin = json.loads((ROOT / "tools/engine/source.json").read_text())
    with tempfile.TemporaryDirectory(prefix="mini-runtime-wheel-") as temp:
        stage = Path(temp)
        package = stage / "mini_runtime"
        for relative in FILES:
            copy_file(ROOT / relative, package / relative)
        (package / "__init__.py").touch()
        (package / "tools/__init__.py").touch()

        if args.sdk:
            notices = args.sdk / "share/licenses"
            license_text, license_html = notices / "Firefox-LICENSE", notices / "license.html"
        else:
            source = args.mozilla_source or ROOT / "firefox-source"
            license_text, license_html = source / "LICENSE", source / "toolkit/content/license.html"
        copy_file(license_text, package / "licenses/Firefox-LICENSE")
        copy_file(license_html, package / "licenses/license.html")
        (package / "licenses/spidermonkey-source.txt").write_text(f"{pin['repository']}\n{pin['revision']}\n")

        stage_binaries(package, pin["soname"])
        stage_metadata(stage, args.version)
        subprocess.run(["uv", "build", "--no-config", "--wheel", "--no-create-gitignore",
                        "--out-dir", args.out_dir.resolve(), stage], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", required=True, help="PEP 440 version for this wheel")
    parser.add_argument("--out-dir", type=Path, default=ROOT / "dist", help="wheel output directory")
    notices = parser.add_mutually_exclusive_group()
    notices.add_argument("--mozilla-source", type=Path, help="Mozilla source used for licenses (default: firefox-source)")
    notices.add_argument("--sdk", type=Path, help="SDK used for licenses instead of a source checkout")
    args = parser.parse_args()
    if platform.system() != "Linux" or platform.machine() != "x86_64":
        parser.error("wheel assembly supports native Linux x86_64")
    try:
        build(args)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Wheel build failed: {error}\n")


if __name__ == "__main__":
    main()
