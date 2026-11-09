"""Classify a wpt_run.py result file for task 3ac91: applicability, prerequisites, Gecko's expectation.

usage: python3 -S bench/wpt_classify.py [results.json] [summary.json]
  defaults: bench/wpt/results.json -> bench/wpt/summary.json; also prints a Markdown table by area.
  GECKO_META=...   Gecko's expectation tree (default: firefox-hibernate testing/web-platform/meta)
  FIREFOX_RESULTS=...  a Firefox run of the same files with wptrunner (default: bench/wpt/firefox-160.json,
                   task df66f); each subtest gets its result there ("firefox"), and the tables count
                   the failures Firefox passes

Each test file gets its scope from bench/wpt/applicability.json (first matching rule, else 'dom' or
'webidl' by directory), its prerequisites ('needs': from the rule and from the scripts it includes),
single subtests another standard owns are listed under 'excluded' (applicability.json
`subtest_rules`) and not counted, and each non-passing subtest is marked `gecko_pass` when Gecko's metadata expects it to pass on
desktop Linux (no .ini entry, or an expected value that evaluates to PASS/OK). Gecko's metadata is
diagnostic only; the normative text decides requirements (TESTING-GUIDE "DOM and Web IDL conformance").
"""
import json
import os
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
WPT_ROOT = Path(os.environ.get("WPT_ROOT", "/home/thinker/progm/firefox-hibernate/testing/web-platform/tests"))
META = Path(os.environ.get("GECKO_META", "/home/thinker/progm/firefox-hibernate/testing/web-platform/meta"))
RUN_INFO = {"os": "linux", "debug": False, "fission": True, "asan": False, "tsan": False, "ccov": False,
            "processor": "x86_64", "bits": 64, "display": "x11", "swgl": False, "verify": False,
            "release_or_beta": True, "early_beta_or_earlier": False, "nightly_build": False,
            "headless": False, "os_version": "24.04", "isolated_process": False, "privateBrowsing": False,
            "incOriginInit": False, "sessionHistoryInParent": True, "remoteAsyncEvents": False}


class Info(dict):
    def __missing__(self, key):
        return False


def evaluate(value):
    """The expected value of an .ini 'expected' block under RUN_INFO (first of an intermittent list)."""
    if isinstance(value, str):
        return value.strip("[]").split(",")[0].strip()
    for cond, val in value:
        if cond is None:
            return evaluate(val)
        expr = re.sub(r"\btrue\b", "True", re.sub(r"\bfalse\b", "False", cond))
        try:
            if eval(expr, {"__builtins__": {}}, Info(RUN_INFO)):
                return evaluate(val)
        except Exception:
            continue
    return "PASS"


def parse_ini(path):
    """{section: {None: file expectation, subtest name: expectation}}: a reader for wptrunner's
    manifest format; a section is a top-level [name], the test URL's file name with its variant."""
    sections, out, sub, key, block = {}, {}, None, None, None
    for raw in path.read_text(errors="replace").splitlines():
        if not raw.strip() or raw.strip().startswith("#"):
            continue
        indent = len(raw) - len(raw.lstrip())
        line = raw.strip()
        if line.startswith("[") and line.endswith("]"):
            if indent == 0:
                out = sections.setdefault(line[1:-1].replace("\\]", "]"), {})
                sub = None
            else:
                sub = line[1:-1].replace("\\]", "]")
            block = None
            continue
        if line.startswith("expected:"):
            rest = line[len("expected:"):].strip()
            if rest:
                out[sub] = rest
                block = None
            else:
                block = []
                out[sub] = block
            continue
        if block is not None and line.startswith("if "):
            cond, val = line[3:].rsplit(":", 1)
            block.append((cond, val.strip()))
        elif block is not None and ":" not in line:
            block.append((None, line))
        elif ":" in line:
            block = None
    return {name: {k: evaluate(v) for k, v in sec.items()} for name, sec in sections.items()}


def gecko_expectations(test):
    """Gecko's expectations for a test URL path; {} when it has no .ini (everything passes)."""
    section = test.rsplit("/", 1)[-1]
    rel = test.split("?", 1)[0].lstrip("/")
    for name in (rel, re.sub(r"\.(any|window)\.html$", r".\1.js", rel), re.sub(r"\.any\.[a-z-]+\.html$", ".any.js", rel),
                 re.sub(r"\.worker\.html$", ".worker.js", rel)):
        ini = META / (name + ".ini")
        if ini.exists():
            return parse_ini(ini).get(section, {})
    return {}


def classify(test, rules, includes_needs):
    scope, needs, reason = ("webidl" if test.startswith("/webidl/") else "dom"), [], None
    for r in rules:
        if re.search(r["match"], test):
            scope, reason = r["scope"], r["reason"]
            needs = list(r.get("needs", []))
            break
    rel = test.split("?", 1)[0].lstrip("/")
    src = WPT_ROOT / rel
    if not src.exists():
        src = WPT_ROOT / re.sub(r"\.any\.[a-z-]+\.html$", ".any.js", re.sub(r"\.html$", ".js", rel))
    if not src.exists():
        src = WPT_ROOT / re.sub(r"\.any\.[a-z-]+\.html$", ".any.js", rel)
    text = src.read_text(errors="replace") if src.exists() else ""
    for inc, need in includes_needs.items():
        if inc in text and need not in needs:
            needs.append(need)
    return scope, needs, reason


def main():
    res_path = Path(sys.argv[1]) if len(sys.argv) > 1 else HERE / "wpt" / "results.json"
    out_path = Path(sys.argv[2]) if len(sys.argv) > 2 else HERE / "wpt" / "summary.json"
    app = json.loads((HERE / "wpt" / "applicability.json").read_text())
    ff_path = Path(os.environ.get("FIREFOX_RESULTS", HERE / "wpt" / "firefox-160.json"))
    firefox = {}
    if ff_path.exists():
        for x in json.loads(ff_path.read_text())["results"]:
            firefox[x["test"]] = {None: x["status"], **{t["name"]: t["status"] for t in x["subtests"]}}
    data = json.loads(res_path.read_text())
    files = []
    for r in data["results"]:
        scope, needs, reason = classify(r["test"], app["rules"], app["needs_by_include"])
        exp = gecko_expectations(r["test"])
        # (a rule for an .any.html file holds for its worker variants too: the same subtests)
        window_variant = re.sub(r"\.any\.[a-z-]+\.html", ".any.html", r["test"])
        excluded_rules = {x["subtest"]: x for x in app.get("subtest_rules", []) if x["test"] in (r["test"], window_variant)}
        subs, excluded = [], []
        for s in r["subtests"]:
            g = exp.get(s["name"], "PASS")
            ff = firefox.get(r["test"], {}).get(s["name"])
            if s["name"] in excluded_rules:
                x = excluded_rules[s["name"]]
                excluded.append({**s, "gecko": g, "firefox": ff, "scope": x["scope"], "reason": x["reason"]})
                continue
            subs.append({**s, "gecko": g, "firefox": ff})
        files.append({"test": r["test"], "status": r["status"], "message": r["message"], "scope": scope,
                      "needs": needs, "reason": reason, "gecko_file": exp.get(None, "OK"),
                      "pass": sum(s["status"] == "PASS" for s in subs), "total": len(subs),
                      "fail_gecko_pass": sum(s["status"] != "PASS" and s["gecko"] == "PASS" for s in subs),
                      "firefox_file": firefox.get(r["test"], {}).get(None),
                      "firefox_pass": sum(s["firefox"] == "PASS" for s in subs),
                      "fail_firefox_pass": sum(s["status"] != "PASS" and s["firefox"] == "PASS" for s in subs),
                      "excluded": excluded, "subtests": subs})
    areas = {}
    for f in files:
        parts = f["test"].split("/")
        area = "/".join(parts[:3]) if len(parts) > 3 else "/".join(parts[:2]) + "/*"
        a = areas.setdefault((f["scope"], area), {"files": 0, "ok": 0, "pass": 0, "total": 0, "fail_gecko_pass": 0,
                                                    "firefox_pass": 0, "fail_firefox_pass": 0, "harness_not_ok": 0})
        a["files"] += 1
        a["ok"] += f["status"] == "OK"
        a["harness_not_ok"] += f["status"] != "OK"
        for k in ("pass", "total", "fail_gecko_pass", "firefox_pass", "fail_firefox_pass"):
            a[k] += f[k]
    sections = []
    for sec in app["sections"]:
        mine = [f for f in files if re.search(sec["tests"], f["test"]) and f["scope"] in ("dom", "webidl")]
        sections.append({"id": sec["id"], "title": sec["title"], "impl": sec["impl"], "files": len(mine),
                         "harness_ok": sum(f["status"] == "OK" for f in mine),
                         "pass": sum(f["pass"] for f in mine), "total": sum(f["total"] for f in mine),
                         "needs": sorted({n for f in mine for n in f["needs"]})})
    unmapped = [f["test"] for f in files if f["scope"] in ("dom", "webidl")
                and not any(re.search(sec["tests"], f["test"]) for sec in app["sections"])]
    for f in files:
        subs = f.pop("subtests")
        f["failing"] = [s["name"] for s in subs if s["status"] != "PASS"]
        f["failing_firefox_pass"] = [s["name"] for s in subs if s["status"] != "PASS" and s["firefox"] == "PASS"]
    out_path.write_text(json.dumps({"run_info": data["run_info"], "sections": sections, "unmapped": unmapped,
                                    "files": files,
                                    "areas": [{"scope": s, "area": a, **v} for (s, a), v in sorted(areas.items())]},
                                   indent=1) + "\n")
    print("| Scope | Area | Files | Harness OK | Subtests passed | Firefox 160 passes | Failing where Gecko's metadata passes | Failing where Firefox 160 passes |")
    print("|---|---|---:|---:|---:|---:|---:|---:|")
    for (s, a), v in sorted(areas.items()):
        print(f"| {s} | `{a}` | {v['files']} | {v['ok']} | {v['pass']}/{v['total']} | {v['firefox_pass']} | {v['fail_gecko_pass']} | {v['fail_firefox_pass']} |")
    print("\n| Standard section | Files | Harness OK | Subtests passed | Prerequisites |")
    print("|---|---:|---:|---:|---|")
    for sec in sections:
        print(f"| {sec['title']} (`{sec['id']}`) | {sec['files']} | {sec['harness_ok']} | {sec['pass']}/{sec['total']} | {', '.join(sec['needs'])} |")
    print(f"\nunmapped acceptance files: {len(unmapped)} {unmapped[:20]}")
    tot = lambda key, sc: sum(v[key] for (s, _), v in areas.items() if s in sc)
    acc = ("dom", "webidl")
    print(f"\nacceptance set (dom+webidl): files {tot('files', acc)}, harness OK {tot('ok', acc)}, "
          f"subtests {tot('pass', acc)}/{tot('total', acc)} (Firefox 160 passes {tot('firefox_pass', acc)}; "
          f"{tot('fail_firefox_pass', acc)} fail here and pass there); outside: "
          f"{tot('files', ('tentative', 'other-standard', 'equivalent'))} files")


if __name__ == "__main__":
    main()
