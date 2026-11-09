"""WPT's own server (wptserve, tools/serve) and test list, for bench/wpt_run.py.

Run in a process of its own, with the WPT tree's tools on sys.path (not `python3 -S`: wptserve's
third-party modules come from tools/third_party through localpaths.py), so the runner itself keeps
an empty path.

usage:
  python3 bench/wpt_serve.py serve WPT_ROOT CONFIG.json    run the servers until killed
  python3 bench/wpt_serve.py list WPT_ROOT PATH ...         print the testharness tests under the
                                                            paths, as wptrunner names them (JSON)

The config is wptserve's override format (tools/serve/serve.py ConfigBuilder); wpt_run.py writes it:
browser_host localhost.localdomain, alt host localhost, its ports, and the aliases that replace
/resources/testharnessreport.js and /resources/testdriver-vendor.js with bench/wpt/serve/'s.
Task 3ac91 stage 11 (df66f); TESTING-GUIDE "DOM and Web IDL conformance".
"""
import json
import os
import sys


def wpt_path(root):
    """Make the WPT tree's modules importable, as its ./wpt script does."""
    sys.path.insert(0, root)
    sys.path.insert(0, os.path.join(root, "tools"))
    import localpaths  # noqa: F401  (adds tools/third_party/*)


def list_tests(root, paths):
    """[{url, timeout, testdriver}] of every testharness test under `paths` (WPT's manifest rules:
    variants, .any.js globals, .window.js, .worker.js, file types), sorted by URL."""
    wpt_path(root)
    from tools.manifest.sourcefile import SourceFile
    out = []
    for p in paths:
        base = os.path.join(root, p)
        files = [base] if os.path.isfile(base) else sorted(
            os.path.join(d, f) for d, _, fs in os.walk(base) for f in fs)
        for f in files:
            rel = os.path.relpath(f, root).replace(os.sep, "/")
            kind, items = SourceFile(root, rel, "/").manifest_items()
            if kind != "testharness":
                continue
            for item in items:
                out.append({"url": item.url, "timeout": item.timeout,
                            "testdriver": bool(getattr(item, "testdriver", False))})
    return sorted(out, key=lambda t: t["url"])


def serve(root, config):
    wpt_path(root)
    os.chdir(root)
    from tools.serve import serve as wpt_serve
    wpt_serve.run(config_path=config, h2=False)


if __name__ == "__main__":
    # (the __main__ guard matters: wptserve starts its servers with multiprocessing's spawn)
    cmd, root = sys.argv[1], sys.argv[2]
    if cmd == "serve":
        serve(root, sys.argv[3])
    elif cmd == "list":
        json.dump(list_tests(root, sys.argv[3:]), sys.stdout)
    else:
        sys.exit(f"unknown command {cmd}")
