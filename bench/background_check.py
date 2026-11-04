"""Check the background driver (background_driver.py, task 9ccca) on disposable pages.

Serves bench/background-fixtures/ on 127.0.0.1:PORT (the frame fixture's child is the same server
as localhost, another site, so it runs in a frame runtime of its own), runs mini_realsites.py with
INTERACTIVE=1 BACKGROUND=1 on each fixture, and fails unless every outcome is the expected one:

  bg-long    scroll       ok         the whole schedule: every point, hibernated and woken, timers ran
  bg-video   pause_video  ok         the same
  bg-frame   none         none       the same, with two runtimes at every point, and the frame
                                     runtime's timer messages reaching the page before and after
                                     the background
  bg-frames2 none         none       the same with two frames of one site: one runtime for both
                                     (Firefox's process per site), both windows' messages arriving
  bg-short   scroll       no_effect  stopped after the action, no memory point, the page measured
  bg-inner   scroll       no_effect  the same (only the window's own scrolling is read)
  bg-throws  scroll       error      the same (the page's scrollBy throws)

With MRT_ADB=1 the runtime is on the phone and the bridge is Fenix (use SCRATCH_PROFILE=1 to keep
the app's data); the server is reached there through adb reverse. Run with the Python that has
marionette_driver (a Firefox tree's mach virtualenv), MRT_PHONE_SUPPORT set, FIREFOX_BIN on desktop.

usage: background_check.py OUT.json   (ONLY=bg-long,bg-frame; PORT=8799; BG_WAIT=10)
"""
import functools, http.server, json, os, subprocess, sys, threading

HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURES = os.path.join(HERE, "background-fixtures")
PORT = int(os.environ.get("PORT", "8799"))
PHONE = os.environ.get("MRT_ADB") == "1"
ADB = os.path.expanduser("~/.mozbuild/android-sdk-linux/platform-tools/adb")
CASES = {
    "bg-long": ("long.html", "scroll", "ok"),
    "bg-video": ("video.html", "pause_video", "ok"),
    "bg-frame": ("frame.html", "none", "none"),
    "bg-frames2": ("frames2.html", "none", "none"),
    "bg-short": ("short.html", "scroll", "no_effect"),
    "bg-inner": ("inner.html", "scroll", "no_effect"),
    "bg-throws": ("throws.html", "scroll", "error"),
}
FULL = ("fg_raw", "fg", "bg_raw", "bg", "reselected")


def check(name, r):
    """The ways result `r` of fixture `name` is not what it should be (empty: it passed)."""
    _, _, want = CASES[name]
    b = r.get("background") or {}
    bad = []
    if r.get("error"):
        bad.append("run error: " + str(r["error"])[:200])
    if b.get("error"):
        bad.append("driver error: " + b["error"][:200])
    status = (b.get("action") or {}).get("status")
    if status != want:
        bad.append(f"action {status}, want {want}")
    points = b.get("points", {})
    if want not in ("ok", "none"):
        if points:
            bad.append(f"memory points after a failed action: {sorted(points)}")
        if r.get("uss_mb") is None:
            bad.append("the page was not measured (no report)")
        return bad
    missing = [p for p in FULL if p not in points]
    if missing:
        bad.append(f"points missing: {missing}")
    if b.get("hidden_by") != "tab" or (b.get("resume") or {}).get("shown_by") != "tab":
        bad.append(f"the tab's own visibilitychange did not come: hidden by {b.get('hidden_by')}, shown by {(b.get('resume') or {}).get('shown_by')}")
    for p in FULL:
        if points.get(p, {}).get("adj_differs"):
            bad.append(f"{p}: runtimes {points[p]['adj_differs']} not at the bridge's oom_score_adj")
    if b.get("hibernated_at_s") is None:
        bad.append("the page never hibernated")
    if (b.get("resume") or {}).get("woken_after_show_s") is None:
        bad.append("the page never woke")
    for what, asked in (b.get("cleanup") or {}).items():
        if asked["missing"]:
            bad.append(f"cleanup {what}: no answer from {asked['missing']}")
    kept = b.get("state_kept", {})
    fx = kept.get("fixture") or [None, None]
    if not (fx[0] and fx[1] and fx[1]["ticks"] > fx[0]["ticks"]):
        bad.append(f"the page's timer did not run on: {fx}")
    if name == "bg-frame":
        counts = {p: points[p]["count"] for p in points}
        if any(c < 2 for c in counts.values()):
            bad.append(f"not every point has the frame runtime: {counts}")
        if not (fx[0] and fx[1] and fx[0]["messages"] > 0 and fx[1]["messages"] > fx[0]["messages"] and fx[1]["last"] > fx[0]["last"]):
            bad.append(f"the frame runtime's messages did not keep coming: {fx}")
        frames = r.get("frames") or []
        if not any("report" in f for f in frames):
            bad.append("no frame runtime report")
    if name == "bg-frames2":
        counts = {p: points[p]["count"] for p in points}
        if any(c != 2 for c in counts.values()):
            bad.append(f"the two same-site frames are not one runtime beside the page's: {counts}")
        if not (fx[0] and fx[1] and all(fx[0][w] > 0 and fx[1][w] > fx[0][w] for w in ("a", "b"))):
            bad.append(f"both frames' messages did not keep coming: {fx}")
        frames = r.get("frames") or []
        if not any(len(f.get("frames", [])) == 2 and "report" in f for f in frames):
            bad.append(f"no frame runtime ran both frames: {[(f.get('id'), len(f.get('frames', []))) for f in frames]}")
    return bad


def main():
    out = sys.argv[1]
    names = os.environ.get("ONLY", ",".join(CASES)).split(",")
    handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=FIXTURES)
    handler.log_message = lambda *a: None
    server = http.server.ThreadingHTTPServer(("127.0.0.1", PORT), handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    env = dict(os.environ, INTERACTIVE="1", BACKGROUND="1", ONLY=",".join(names),
               EXTRA_SITES=json.dumps({n: f"http://127.0.0.1:{PORT}/{CASES[n][0]}" for n in names}),
               BG_ACTIONS=json.dumps({n: CASES[n][1] for n in names}),
               MINI_OUT=os.path.abspath(out), MINI_DIR=os.environ.get("MINI_DIR", "realsites-mini-background-check"))
    env.setdefault("BG_WAIT", "10")
    if PHONE:
        # the reverse forward is removed by mrt_phone.close_bridge after each site: set again each time
        env["MRT_REVERSE_PORTS"] = str(PORT)
    try:
        subprocess.run([sys.executable, os.path.join(HERE, "mini_realsites.py")], env=env, check=False)
    finally:
        server.shutdown()
    results = json.load(open(out))
    failures = 0
    for n in names:
        bad = check(n, results.get(n, {"error": "no result"}))
        failures += bool(bad)
        print("PASS" if not bad else "FAIL", n, "; ".join(bad), flush=True)
    results["_check"] = {n: check(n, results.get(n, {})) for n in names}
    json.dump(results, open(out, "w"), indent=1)
    print("failures", failures)
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
