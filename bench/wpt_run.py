"""Upstream Web Platform Tests in the mini runtime, standalone (NO_FIREFOX=1: no renderer, no bridge).

A small server stands in for wptserve over a WPT checkout: it serves the tree, makes the
`.any.html` / `.window.html` wrappers from `.any.js` / `.window.js` files (their `// META:` lines),
fills the `.sub.` templates, adds `.headers` files, and replaces /resources/testharnessreport.js
with a reporter that prints each test's result on the console. Each test file runs in its own
`realsite` through mini_realsites.py. Results are machine-readable JSON (wpt-results format: one
entry per test file with its harness status and subtests), and a summary is printed.

usage:
  python3 -S bench/wpt_run.py [paths ...]       paths relative to the WPT root; default: dom webidl
  WPT_ROOT=...      the WPT tree (default: firefox-hibernate's testing/web-platform/tests)
  WPT_OUT=...       results JSON (default: bench/wpt/results.json)
  WPT_JOBS=N        tests run at once (default 8)
  WPT_TIMEOUT=S     wall seconds per test file (default 60)
  WPT_FILTER=re     only test files whose path matches
The task: 3ac91 (DOM and Web IDL conformance), TESTING-GUIDE "DOM and Web IDL conformance".
"""
import concurrent.futures
import functools
import http.server
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse

HERE = Path(__file__).resolve().parent
WPT_ROOT = Path(os.environ.get("WPT_ROOT", "/home/thinker/progm/firefox-hibernate/testing/web-platform/tests"))
OUT = Path(os.environ.get("WPT_OUT", HERE / "wpt" / "results.json"))
JOBS = int(os.environ.get("WPT_JOBS", "8"))
TIMEOUT = int(os.environ.get("WPT_TIMEOUT", "60"))
FILTER = re.compile(os.environ.get("WPT_FILTER", ""))

# testharness.js status codes
TEST_STATUS = ["PASS", "FAIL", "TIMEOUT", "NOTRUN", "PRECONDITION_FAILED"]
HARNESS_STATUS = ["OK", "ERROR", "TIMEOUT", "PRECONDITION_FAILED"]

# wptserve's rewrites (tools/serve/serve.py `rewrites`)
REWRITES = {"/resources/WebIDLParser.js": "/resources/webidl2/lib/webidl2.js"}

REPORTER = r"""
(function() {
  // The reporter: one console line with every result, as testharnessreport.js does for wptrunner.
  setup({explicit_timeout: false, output: false});
  add_completion_callback(function(tests, status) {
    var out = {status: status.status, message: status.message || null,
               tests: tests.map(function(t) { return {name: t.name, status: t.status, message: t.message || null}; })};
    console.log("WPTRESULT " + JSON.stringify(out));
  });
})();
"""


def meta_lines(src):
    """The `// META: key=value` lines at the top of an .any.js / .window.js file."""
    metas = []
    for line in src.splitlines():
        m = re.match(r"//\s*META:\s*(\w+)=(.*)$", line.strip())
        if m:
            metas.append((m.group(1), m.group(2).strip()))
        elif line.strip() and not line.strip().startswith("//"):
            break
    return metas


def wrapper(js_path, url_path):
    """The window wrapper wptserve makes for X.any.js or X.window.js."""
    src = js_path.read_text(encoding="utf-8", errors="replace")
    scripts, title, variants = [], "", []
    for key, value in meta_lines(src):
        if key == "script":
            scripts.append(value)
        elif key == "title":
            title = value
    parts = ["<!doctype html>", "<meta charset=utf-8>"]
    if title:
        parts.append(f"<title>{title}</title>")
    parts.append('<script>self.GLOBAL = {isWindow: function() { return true; }, isWorker: function() { return false; }, isShadowRealm: function() { return false; }};</script>')
    parts.append('<script src="/resources/testharness.js"></script>')
    parts.append('<script src="/resources/testharnessreport.js"></script>')
    for s in scripts:
        parts.append(f'<script src="{s}"></script>')
    parts.append(f'<div id=log></div>\n<script src="{url_path}"></script>')
    return "\n".join(parts) + "\n"


def substitute(text, host, port, query, path):
    """The `.sub.` substitutions the selected tests use: hosts, ports, domains, GET values."""
    def repl(m):
        expr = m.group(1).strip()
        if expr == "host":
            return host
        if expr.startswith("ports[http]") or expr.startswith("ports[https]"):
            return str(port)
        if expr.startswith("domains[") or expr.startswith("hosts["):
            sub = re.findall(r"\[([^\]]*)\]", expr)[-1].strip("'\"")
            return host if not sub else f"{sub}.{host}"
        if expr.startswith("GET["):
            key = expr[4:-1].strip("'\"")
            return query.get(key, [""])[0]
        if expr.startswith("location["):
            key = expr[9:-1].strip("'\"")
            return {"host": f"{host}:{port}", "hostname": host, "port": str(port), "scheme": "http",
                    "path": path, "server": f"http://{host}:{port}"}.get(key, "")
        return m.group(0)
    return re.sub(r"\{\{([^}]*)\}\}", repl, text)


class Handler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def send_body(self, body, ctype, extra=()):
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        for k, v in extra:
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        url = urllib.parse.urlsplit(self.path)
        path = urllib.parse.unquote(url.path)
        query = urllib.parse.parse_qs(url.query)
        if path == "/resources/testharnessreport.js":
            return self.send_body(REPORTER.encode(), "text/javascript")
        path = REWRITES.get(path, path)
        for suffix in (".any.html", ".window.html"):
            if path.endswith(suffix):
                js = WPT_ROOT / (path[1:-len(".html")] + ".js")
                if js.exists():
                    return self.send_body(wrapper(js, path[:-len(".html")] + ".js").encode(), "text/html; charset=utf-8")
        file = WPT_ROOT / path.lstrip("/")
        if file.is_file():
            extra = []
            headers = file.with_name(file.name + ".headers")
            if headers.exists():
                for line in headers.read_text().splitlines():
                    if ":" in line:
                        k, v = line.split(":", 1)
                        extra.append((k.strip(), v.strip()))
            ctype = self.guess_type(str(file))
            if file.suffix in (".js", ".mjs"):
                ctype = "text/javascript"
            elif file.suffix in (".html", ".htm"):
                ctype = "text/html"
            elif file.suffix == ".xhtml":
                ctype = "application/xhtml+xml"
            elif file.suffix == ".svg":
                ctype = "image/svg+xml"
            body = file.read_bytes()
            if ".sub." in file.name:
                host, port = self.server.server_address[0], self.server.server_address[1]
                body = substitute(body.decode("utf-8", "replace"), "localhost", port, query, path).encode()
            if any(k.lower() == "content-type" for k, _ in extra):
                ctype = next(v for k, v in extra if k.lower() == "content-type")
                extra = [(k, v) for k, v in extra if k.lower() != "content-type"]
            return self.send_body(body, ctype, extra)
        return super().do_GET()


def test_files(paths):
    """The test files under `paths`, as wptrunner names them (URL paths)."""
    tests = []
    for p in paths:
        base = WPT_ROOT / p
        files = [base] if base.is_file() else sorted(base.rglob("*"))
        for f in files:
            rel = f.relative_to(WPT_ROOT).as_posix()
            parts = rel.split("/")
            if any(x in ("resources", "support", "tools") for x in parts[:-1]) or not f.is_file():
                continue
            name = f.name
            if name.endswith((".any.js", ".window.js")):
                src = f.read_text(encoding="utf-8", errors="replace")
                globs = [v for k, v in meta_lines(src) if k == "global"]
                if name.endswith(".any.js") and globs and not any("window" in g for g in globs):
                    continue   # worker-only; recorded by the inventory, not run here
                variants = [v for k, v in meta_lines(src) if k == "variant"] or [""]
                tests.extend("/" + rel[:-3] + ".html" + v for v in variants)
            elif name.endswith((".html", ".htm", ".xhtml", ".svg")) and not re.search(r"-(ref|notref|manual|crash)\.", name) \
                    and "-ref" not in name and not name.startswith("ref-"):
                if name.endswith(".svg") or name.endswith(".xhtml"):
                    txt = f.read_text(encoding="utf-8", errors="replace")
                    if "testharness.js" not in txt:
                        continue
                else:
                    txt = f.read_text(encoding="utf-8", errors="replace")
                    if "testharness.js" not in txt:
                        continue   # reftests and crashtests are not part of this run
                variants = re.findall(r'<meta\s+name=["\']?variant["\']?\s+content=["\']([^"\']*)', txt) or [""]
                tests.extend("/" + rel + v for v in variants)
    return tests


def run_one(test, port, work):
    """One test file in its own runtime; returns its result entry."""
    case = re.sub(r"[^A-Za-z0-9]+", "_", test).strip("_")[-150:]
    url = f"http://localhost:{port}{test}"
    out = work / (case + "-result.json")
    logs = work / "logs"
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("MRT_", "API_", "REALSITE", "REPLAY", "BRIDGE_", "MINI_", "WPT_"))
           and k not in ("INTERACTIVE", "INTERACTIVE_S", "RENDER", "HEAP_SCAN", "DISPLAY", "WAYLAND_DISPLAY")}
    env.update(NO_FIREFOX="1", FIREFOX_BIN="/nonexistent/firefox",
               REALSITES_PROFILE=str(work / "empty-profile"), ONLY=case,
               EXTRA_SITES=json.dumps({case: url}), MINI_OUT=str(out), MINI_DIR=str(logs),
               REALSITE_ARGS="--console", WALL_LIMIT=str(TIMEOUT))
    t0 = time.time()
    # Its own process group, so a timeout also ends the realsite and mrt-api it started.
    proc = subprocess.Popen([sys.executable, "-S", str(HERE / "mini_realsites.py")], env=env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    try:
        rc = proc.wait(timeout=TIMEOUT + 30)
    except subprocess.TimeoutExpired:
        rc = "timeout"
    finally:
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        proc.wait()
    entry = {"test": test, "subtests": [], "status": "TIMEOUT" if rc == "timeout" else "CRASH", "message": None,
             "duration": round(time.time() - t0, 2)}
    logfile = logs / (case + ".log")
    log = logfile.read_text(errors="replace") if logfile.exists() else ""
    m = None
    for line in log.splitlines():
        if "WPTRESULT " in line:
            m = line.split("WPTRESULT ", 1)[1]
    if m:
        try:
            res = json.loads(m)
            entry["status"] = HARNESS_STATUS[res["status"]]
            entry["message"] = res["message"]
            entry["subtests"] = [{"name": t["name"], "status": TEST_STATUS[t["status"]], "message": t["message"]}
                                 for t in res["tests"]]
        except (ValueError, KeyError, IndexError) as e:
            entry["message"] = f"unparsable result: {e}"
    else:
        tail = [l for l in log.splitlines() if "rror" in l][-3:]
        entry["message"] = f"no result (exit {rc}); " + " | ".join(tail)[:600]
    return entry


def main():
    paths = sys.argv[1:] or ["dom", "webidl"]
    tests = [t for t in test_files(paths) if FILTER.search(t)]
    work = Path(tempfile.mkdtemp(prefix="mrt-wpt-"))
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Handler, directory=str(WPT_ROOT)))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    port = server.server_address[1]
    results = []
    print(f"{len(tests)} test files, {JOBS} at a time; work dir {work}", flush=True)
    with concurrent.futures.ThreadPoolExecutor(JOBS) as pool:
        futures = {pool.submit(run_one, t, port, work): t for t in tests}
        for i, fut in enumerate(concurrent.futures.as_completed(futures), 1):
            r = fut.result()
            results.append(r)
            p = sum(s["status"] == "PASS" for s in r["subtests"])
            print(f"[{i}/{len(tests)}] {r['status']:8} {p}/{len(r['subtests'])} {r['test']}", flush=True)
    server.shutdown()
    results.sort(key=lambda r: r["test"])
    rev = subprocess.run(["git", "-C", str(HERE.parent), "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(json.dumps({"run_info": {"product": "mini-runtime realsite (NO_FIREFOX=1)", "revision": rev,
                                            "wpt_root": str(WPT_ROOT), "paths": paths,
                                            "date": time.strftime("%Y-%m-%dT%H:%M:%S%z")},
                               "results": results}, indent=1) + "\n")
    sub = [s for r in results for s in r["subtests"]]
    files_ok = sum(r["status"] == "OK" for r in results)
    print(f"files: {len(results)}, harness OK {files_ok}; subtests: {len(sub)}, "
          f"PASS {sum(s['status'] == 'PASS' for s in sub)}; written {OUT}")


if __name__ == "__main__":
    main()
