"""Memory baseline of the native-binding migration (A27 stage 1, task acbdb; NATIVE-DOM-BINDINGS.md).

Runs bench/mini_realsites.py once per sample, one run at a time, standalone (NO_FIREFOX=1), and writes
one summary JSON with every sample, the medians and ranges, and the per-frame slope.

usage: python3 -S bench/native-bindings/run_memory.py OUT.json [local|replay|all]
  local    the public fixtures in pages/ (f0, f1, f4, f13 blank frames, use7, cycles), served here
  replay   Docs and Gmail from their private recordings (REPLAY=replay; needs GDOC_URL and
           bench/realsites-replay/, which stay local); only derived numbers are written
  SAMPLES=3 (local) / REPLAY_SAMPLES=2   independent runs of each page
  REALSITE_BIN=...   the runtime under test (default mrt-js/target/release/realsite)
  RUN_DIR=...        where the runs' own results and logs go (default a temporary directory; they
                     hold the replayed pages' URLs and are never committed)

Each sample keeps what tells whether the page did the same work: elements, js_errors, timers_run,
layout_flushes, console_lines, scripts; and the memory: uss_pressure_mb (private USS after style and
layout removal and a shrinking GC), js_mb, js_realm_mb, js_zone_mb, the C++ bindings' storage
(memory.js.native_bindings when the runtime reports it, else memory.wrapper_cache), and every
realm's GC and malloc bytes with the page realm's notable classes (MRT_JS_STATS's lines).
"""
import hashlib
import http.server
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import tempfile
import threading

HERE = Path(__file__).resolve().parent
BENCH = HERE.parent
LOCAL = ["f0", "f1", "f4", "f13", "use7", "cycles"]
REPLAY_SITES = ["gdocs", "gmail"]
KEEP = ["elements", "elements_all", "js_errors", "timers_run", "layout_flushes", "console_lines", "uss_pressure_mb",
        "uss_trimmed_mb", "js_mb", "js_realm_mb", "js_zone_mb", "dom_mb", "heap_mb", "wrapper_cache_mb", "load_ms"]
REALM_RE = re.compile(r"^realm (0x[0-9a-f]+|\(nil\)) \(page (0x[0-9a-f]+)\): used (\d+) malloc (\d+)$")
CLASS_RE = re.compile(r"^  class (.+): (\d+) \(gc (\d+)\)$")


def serve(root):
    """A static server for `root` on a free loopback port; returns the port."""
    handler = lambda *a, **k: http.server.SimpleHTTPRequestHandler(*a, directory=str(root), **k)
    httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
    httpd.RequestHandlerClass.log_message = lambda *a: None
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    return httpd.server_address[1]


DETAIL_RE = re.compile(r"^realm detail: other classes (\d+), non-class \(scripts, tables\) (\d+)$")


def realms(log_text):
    """The last MRT_JS_STATS block of a run: each realm's bytes and notable classes (the classes of
    every realm on runtimes after 2c09638, of the page realm only on 2c09638)."""
    blocks, cur = [], None
    for line in log_text.splitlines():
        m = REALM_RE.match(line)
        if m:
            if cur is None or cur["closed"]:
                cur = {"realms": [], "closed": False}
                blocks.append(cur)
            cur["realms"].append({"page": m.group(1) == m.group(2), "gc_used": int(m.group(3)), "malloc": int(m.group(4)),
                                  "classes": {}})
            continue
        m = DETAIL_RE.match(line)
        if m and cur is not None and cur["realms"]:
            cur["realms"][-1]["other_classes"] = int(m.group(1))
            cur["realms"][-1]["non_class"] = int(m.group(2))
            continue
        m = CLASS_RE.match(line)
        if m and cur is not None and cur["realms"]:
            cur["realms"][-1]["classes"][m.group(1)] = int(m.group(2))
            continue
        if line.startswith("totals:") and cur is not None:
            cur["closed"] = True
    if not blocks:
        return None
    rs = blocks[-1]["realms"]
    for r in rs:
        r["total"] = r.get("other_classes", 0) + r.get("non_class", 0) + sum(r["classes"].values())
    others = [r for r in rs if not r["page"]]
    return {"count": len(rs), "page": next((r for r in rs if r["page"]), None),
            "others_total_median": statistics.median([r["total"] for r in others]) if others else None,
            "others": others}


def run(name, url, run_dir, sample, replay):
    out = run_dir / f"{name}-{sample}.json"
    env = dict(os.environ, NO_FIREFOX="1", MISSING_LOG="0", ONLY=name, MINI_OUT=str(out),
               MINI_DIR=str(run_dir / f"{name}-{sample}"), MRT_JS_STATS="1", REALSITE_ARGS="--console")
    if replay:
        env["REPLAY"] = "replay"
    else:
        env.pop("REPLAY", None)
        env["EXTRA_SITES"] = json.dumps({name: url})
    p = subprocess.run([sys.executable, "-S", str(BENCH / "mini_realsites.py")], env=env, capture_output=True, text=True,
                       timeout=3600)
    (run_dir / f"{name}-{sample}.log").write_text(p.stdout + p.stderr)
    r = json.loads(out.read_text())[name]
    s = {k: r.get(k) for k in KEEP}
    s["error"] = r.get("error")
    s["scripts_failed"] = (r.get("scripts") or {}).get("failed")
    js = (r.get("memory") or {}).get("js") or {}
    s["native_bindings"] = js.get("native_bindings")
    s["wrapper_cache"] = (r.get("memory") or {}).get("wrapper_cache")
    s["frame_runtimes"] = len(r.get("frames") or [])
    log = run_dir / f"{name}-{sample}" / f"{name}.log"
    s["realms"] = realms(log.read_text(errors="replace") if log.exists() else "")
    return s


def summarize(samples):
    def stat(key):
        vals = [s[key] for s in samples if isinstance(s.get(key), (int, float))]
        if not vals:
            return None
        return {"median": round(statistics.median(vals), 3), "min": min(vals), "max": max(vals), "n": len(vals)}
    return {k: stat(k) for k in ("uss_pressure_mb", "js_mb", "js_realm_mb", "js_zone_mb", "elements", "js_errors",
                                 "timers_run", "layout_flushes")}


def main():
    out_path = Path(sys.argv[1])
    which = sys.argv[2] if len(sys.argv) > 2 else "local"
    run_dir = Path(os.environ.get("RUN_DIR") or tempfile.mkdtemp(prefix="nb-memory-"))
    run_dir.mkdir(parents=True, exist_ok=True)
    binary = Path(os.environ.get("REALSITE_BIN", BENCH.parent / "mrt-js" / "target" / "release" / "realsite"))
    result = {"binary": str(binary.name), "binary_sha256": hashlib.sha256(binary.read_bytes()).hexdigest(),
              "pages": {}}
    if which in ("local", "all"):
        port = serve(HERE)
        n = int(os.environ.get("SAMPLES", "3"))
        for name in LOCAL:
            samples = [run(name, f"http://127.0.0.1:{port}/pages/{name}.html", run_dir, i, False) for i in range(n)]
            result["pages"][name] = {"samples": samples, "summary": summarize(samples)}
            print(name, result["pages"][name]["summary"]["uss_pressure_mb"], flush=True)
        p = result["pages"]
        if "f0" in p and "f13" in p:
            f0 = [s["uss_pressure_mb"] for s in p["f0"]["samples"]]
            f13 = [s["uss_pressure_mb"] for s in p["f13"]["samples"]]
            result["per_frame_mb"] = {"median": round((statistics.median(f13) - statistics.median(f0)) / 13, 3),
                                      "min": round((min(f13) - max(f0)) / 13, 3), "max": round((max(f13) - min(f0)) / 13, 3)}
            print("per frame", result["per_frame_mb"], flush=True)
    if which in ("replay", "all"):
        n = int(os.environ.get("REPLAY_SAMPLES", "2"))
        for name in REPLAY_SITES:
            samples = [run(name, None, run_dir, i, True) for i in range(n)]
            result["pages"][name] = {"samples": samples, "summary": summarize(samples)}
            print(name, result["pages"][name]["summary"]["uss_pressure_mb"], flush=True)
    out_path.write_text(json.dumps(result, indent=1) + "\n")
    print("written", out_path, "runs in", run_dir)


if __name__ == "__main__":
    main()
