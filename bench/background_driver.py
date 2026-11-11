"""The matched background measurement of a page in the mini runtime (task 9ccca of the
tab-hibernation project): mini_realsites.py with INTERACTIVE=1 BACKGROUND=1.

The phone harness's background_phone.py measures a site's Firefox content process with its tab in
the background. This driver puts the runtime through the same schedule, with the page and every
frame runtime on the real clock throughout (mini_realsites.py's REAL_FRAMES). It runs in a thread of
its own, started at the page's first wait, so that the runtimes keep running while it waits or
reads memory; it reaches the page through the Frames object of mini_realsites.py:

  1. load: Firefox's load() wait (15 s after the start, then document.readyState every 2 s, up to
     30 times), read in the runtime by a control record (bridge.js runControl)
  2. use: the site's action descriptor of the harness's realsites_phone.py (SCROLL, PAUSE_VIDEO or
     none; task 3998d), run in the runtime by the same ACTION_JS and judged by the same judge(): an
     action that throws or does nothing ends the run with no memory point, as ActionFailed does
  3. 10 s, the page's state, then "fg_raw" and, after a cleanup, "fg"
  4. the bridge tab sent to the background as background_phone.py does (another tab opened; on the
     phone a VIEW intent), the runtimes hibernating with it; on the phone Fenix's form-data hold
     on the bridge's process handled by drop_wake_phone.wait_background(), and each runtime's
     oom_score_adj raised to the bridge process's (BG_MATCH_ADJ=0: left as adb gave it)
  5. BG_WAIT s (60): "bg_raw"; a cleanup, "bg"; with BG_PAGEOUT=1 a pageout and "paged" with zram's
     use before and after
  6. the tab selected again: when the runtime woke, a first layout read after it (`resume`; not a
     first paint, which the runtime has none of), 30 s, a cleanup, "reselected", the final state
  7. with BG_PAGEOUT=1 (task bfe0e): zram and the kernel's swap counters over 15 s before the pageout
     as well as after it (the drift window), points "resume_5s" and "resume_15s" between the layout
     read and "reselected", every point with its page faults, and after the final state the site's
     action once more (`reuse`, judged as the first) and "after_reuse"

A cleanup is the runtime's idle upkeep now (a shrinking GC and malloc_trim), in every runtime, as the
Firefox side's GC and CC everywhere; a pageout is MADV_PAGEOUT of each runtime's private anonymous
memory. Neither wakes a hidden runtime: they go in the answer to its next wait.

Each point has every live runtime (page and frame runtimes: their pid, URL and full smaps sums, not
smaps_rollup, which skips mappings on the phone's 6.1 kernel: task fa5d), its oom_score_adj, cgroup
and CPU seconds, their total, and the bridge tab's process separately (dumpsys on the phone). The
runtime processes are adb shell's children: Android never moves them between its app cgroups, which
the result states (`priority`).

Settings: MRT_PHONE_SUPPORT (the project's android/ directory: the action descriptors and, on the
phone, the background helpers), BG_WAIT, BG_PAGEOUT=1, BG_MATCH_ADJ=0, BG_MATCH=RUN.json (wait in the
background as long as that background_phone.py run's site did), BG_ACTIONS='{"name": "scroll" |
"pause_video" | "none" | {descriptor}}' (a page not among the harness's sites, such as a fixture),
BG_ACTION_TIMEOUT (seconds to wait for the action's outcome, 120).
The bridge tab is lean, with no copy of the page (MRT_NO_MIRROR=1), unless BG_MIRROR=1.
"""
import json, os, re, subprocess, sys, threading, time

PHONE = os.environ.get("MRT_ADB") == "1"
# a hidden bridge tab's op timeout, as mini_realsites.OP_HIDDEN_TIMEOUT_S (PENDING_MS/1000 + 2; task 3ed91)
OP_HIDDEN_TIMEOUT_S = float(os.environ.get("OP_HIDDEN_TIMEOUT_S", "7"))
SUPPORT = os.environ.get("MRT_PHONE_SUPPORT")
if not SUPPORT:
    raise SystemExit("BACKGROUND=1 needs MRT_PHONE_SUPPORT: the harness directory with realsites_phone.py's action descriptors")
sys.path.insert(0, SUPPORT)
import realsites_phone as R  # noqa: E402
if PHONE:
    import drop_wake_phone as D  # noqa: E402
    import mrt_phone  # noqa: E402

BG_WAIT = int(os.environ.get("BG_WAIT", "60"))
BG_PAGEOUT = os.environ.get("BG_PAGEOUT") == "1"
BG_MATCH_ADJ = os.environ.get("BG_MATCH_ADJ", "1") != "0"
BG_ACTIONS = json.loads(os.environ.get("BG_ACTIONS", "{}"))
# How long to wait for the action's outcome. A page whose IndexedDB requests go to the bridge tab one
# Marionette call at a time (Facebook: 798 of them, 118 s) delays the driver's polls behind them.
BG_ACTION_TIMEOUT = int(os.environ.get("BG_ACTION_TIMEOUT", "120"))
# BG_MATCH=RUN.json: a background_phone.py run of the same sites, whose time in the background
# (bg_s: its form-data hold, image expiry and BG_WAIT) each site's runtime waits too
BG_MATCH = json.load(open(os.environ["BG_MATCH"])) if os.environ.get("BG_MATCH") else None
# Firefox's load(): the first wait, then readyState every 2 s up to 30 times; the wait after use;
# the wait after the tab is selected again (background_phone.py)
LOAD_FIRST_S, LOAD_TRIES, AFTER_USE_S, RESELECT_S = 15, 30, 10, 30
NAMED = {"scroll": R.SCROLL, "pause_video": R.PAUSE_VIDEO, "none": None}

# ACTION_JS as a control record: started now, its outcome kept on the window for POLL
ACTION_HEAD = "const [a] = arguments; const done = arguments[arguments.length - 1];"
assert R.ACTION_JS.startswith(ACTION_HEAD)
POLL = ("const v = globalThis.__mrtBgAction; if (v === undefined) return '';"
        " delete globalThis.__mrtBgAction; return JSON.stringify(v);")
STATE = """const v = document.querySelector('video'), d = document.documentElement;
return JSON.stringify({readyState: document.readyState, url: location.href, title: document.title,
  visibility: document.visibilityState, y: Math.round(scrollY), height: d ? d.scrollHeight : null,
  viewport: [innerWidth, innerHeight], elements: document.querySelectorAll('*').length,
  video: v ? {paused: v.paused, time: Math.round(v.currentTime * 10) / 10} : null,
  fixture: typeof globalThis.__mrtFixture === 'function' ? globalThis.__mrtFixture() : undefined,
  vp: (() => { const r = {}; const v = globalThis.visualViewport;
    const tryv = (k, f) => { try { r[k] = f(); } catch (e) { r[k] = 'error: ' + e; } };
    tryv('inner', () => [innerWidth, innerHeight]); tryv('outer', () => [outerWidth, outerHeight]);
    tryv('client', () => d ? [d.clientWidth, d.clientHeight] : null);
    tryv('scroll_size', () => d ? [d.scrollWidth, d.scrollHeight] : null); tryv('scroll', () => [scrollX, scrollY]);
    tryv('visual', () => v ? {width: v.width, height: v.height, scale: v.scale} : null);
    tryv('dpr', () => devicePixelRatio); tryv('screen', () => [screen.width, screen.height, screen.availWidth, screen.availHeight]);
    tryv('ua', () => navigator.userAgent); tryv('window_length', () => window.length);
    tryv('meta_viewport', () => [...document.querySelectorAll('meta[name=viewport i]')].map(m => m.content));
    tryv('mq', () => { const o = {}; for (const w of [414, 980, 1000, 1002, 1003, 1024]) o['min-width:' + w] = matchMedia('(min-width: ' + w + 'px)').matches; return o; });
    return r; })()});"""
LAYOUT = """const t = performance.now(); const d = document.documentElement;
const h = d ? d.scrollHeight : null; const b = document.body ? document.body.getBoundingClientRect().height : null;
return JSON.stringify({layout_ms: Math.round((performance.now() - t) * 10) / 10, height: h, body: b});"""
SMAPS_FIELDS = ("Rss", "Pss", "Private_Clean", "Private_Dirty", "Anonymous", "LazyFree", "Swap", "SwapPss")


def action_for(name):
    """The site's action descriptor: BG_ACTIONS's, else the harness's (realsites_phone.ALL_SITES)."""
    if name in BG_ACTIONS:
        a = BG_ACTIONS[name]
        return NAMED[a] if isinstance(a, str) else a
    for site, _, use in R.ALL_SITES:
        if site == name:
            return use
    raise KeyError(f"no action descriptor for {name}: add it to BG_ACTIONS")


def action_source(use):
    """ACTION_JS for `use` as a control record's body: it starts the action and returns at once."""
    body = R.ACTION_JS[len(ACTION_HEAD):]
    return ("const a = JSON.parse(" + json.dumps(json.dumps(use)) + ");"
            " const done = v => { Object.defineProperty(globalThis, '__mrtBgAction', {value: v, configurable: true}); };"
            + body + "\nreturn 'started';")


def sh(script):
    """A shell script on the phone, or here."""
    if PHONE:
        return subprocess.run([mrt_phone.ADB, "shell", script], capture_output=True, text=True).stdout
    return subprocess.run(["sh", "-c", script], capture_output=True, text=True).stdout


def smaps_sum(text):
    """Full smaps of a process summed, MB: totals of SMAPS_FIELDS, unique (Private_*), private
    anonymous memory (anonymous, heap and stack mappings), and that less LazyFree (pages already given
    back with MADV_FREE, as the Firefox side's figures leave out)."""
    tot = dict.fromkeys(SMAPS_FIELDS, 0)
    anon_priv = anon_lazy = 0
    anon = False
    for line in text.splitlines():
        m = re.match(r"[0-9a-f]+-[0-9a-f]+ \S+ \S+ \S+ (\d+)\s*(.*)$", line)
        if m:
            name = m.group(2).strip()
            anon = m.group(1) == "0" and (not name or name.startswith(("[anon", "[heap", "[stack")))
            continue
        m = re.match(r"(\w+):\s+(\d+) kB", line)
        if m and m.group(1) in tot:
            kb = int(m.group(2))
            tot[m.group(1)] += kb
            if anon and m.group(1) in ("Private_Clean", "Private_Dirty"):
                anon_priv += kb
            if anon and m.group(1) == "LazyFree":
                anon_lazy += kb
    mb = lambda kb: round(kb / 1024, 2)
    out = {k.lower(): mb(v) for k, v in tot.items()}
    out["uss"] = mb(tot["Private_Clean"] + tot["Private_Dirty"])
    out["private_anon"] = mb(anon_priv)
    out["private_anon_less_lazyfree"] = mb(anon_priv - anon_lazy)
    return out


def read_process(pid):
    """A runtime process: its smaps sums, oom_score_adj, cgroup and CPU seconds (user + system)."""
    sep = "=====MRT====="
    text = sh(f"cat /proc/{pid}/smaps; echo {sep}; cat /proc/{pid}/oom_score_adj; echo {sep}; cat /proc/{pid}/cgroup; echo {sep}; cat /proc/{pid}/stat")
    parts = text.split(sep + "\n")
    if len(parts) < 4 or not parts[0].strip():
        return {"pid": pid, "gone": True}
    stat = parts[3].rsplit(")", 1)[-1].split()
    cpu = (int(stat[11]) + int(stat[12])) / 100 if len(stat) > 12 else None
    adj = parts[1].strip()
    # page faults so far (task bfe0e): a major fault after a pageout is a page read back from zram
    faults = {"minflt": int(stat[7]), "majflt": int(stat[9])} if len(stat) > 9 else {}
    return {"pid": pid, **smaps_sum(parts[0]), "adj": int(adj) if adj.lstrip("-").isdigit() else None,
            "cgroup": [l for l in parts[2].splitlines() if l], "cpu_s": cpu, **faults}


def swap_sample():
    """zram's use on the whole phone (dumpsys meminfo's ZRAM line) and the kernel's swap counters
    (/proc/vmstat pswpin, pswpout: pages); task bfe0e's drift window and post-pageout samples."""
    out = dict((mrt_phone.zram() or {}) if PHONE else {})
    for line in sh("grep -E '^(pswpin|pswpout) ' /proc/vmstat").splitlines():
        k, _, v = line.partition(" ")
        if v.strip().isdigit():
            out[k] = int(v)
    return out


class LockedChrome:
    """drop_wake_phone's session interface (chrome(script, args, is_async)) over the bridge's
    Marionette session, one call at a time with the runtimes' requests (Frames.mlock)."""

    def __init__(self, frames):
        self.frames = frames

    def chrome(self, script, args=(), is_async=False):
        f = self.frames
        with f.mlock:
            f.m.set_context("chrome")
            try:
                if is_async:
                    return f.m.execute_async_script(script, script_args=args, sandbox="system")
                return f.m.execute_script(script, script_args=args, sandbox="system")
            finally:
                f.m.set_context("content")
                f.context = None


class Driver:
    """The schedule above for one page; `finished` tells the page's wait to stop it."""

    def __init__(self, frames):
        self.f = frames
        self.name = frames.name
        self.t0 = time.time()
        self.finished = False
        self.out = {"task": "9ccca", "bg_wait": BG_WAIT, "pageout_asked": BG_PAGEOUT, "match_adj": BG_MATCH_ADJ,
                    "bridge_mirror": os.environ.get("MRT_NO_MIRROR") != "1",
                    # the API processes' kinds (mini_realsites.py API_PROCESS); none: the bridge tab
                    # serves every request, and its process is each point's `bridge`
                    "api_process": os.environ.get("API_PROCESS") or None,
                    "phone": PHONE, "frames_in_page": os.environ.get("FRAMES_IN_PAGE") == "1",
                    "points": {}, "events": []}
        self.pids = {}
        self.other_tab = None

    def start(self):
        threading.Thread(target=self.run, name="background", daemon=True).start()

    def result(self):
        # every frame's opening and closing, in seconds from the driver's start (b720e)
        with self.f.serving:
            self.out["frame_log"] = [{**e, "t": round(e["t"] - self.t0, 1)} for e in self.f.frame_log]
        if os.environ.get("LOCK_TRACE") == "1":
            # the hide-to-wake timing diagnostics (task 40579), in seconds from the driver's start: the
            # tab's visibilitychange (at) and when the page's wait took it, the long Marionette lock
            # holds and waits, the page's waits, and the tab reads that failed
            inp, t0 = self.f.input, self.t0
            self.out["lock_trace"] = {
                "visibility": [{"hidden": v["hidden"], "at": v["at"] and round(v["at"] / 1000 - t0, 2),
                                "taken": v.get("taken") and round(v["taken"] / 1000 - t0, 2)}
                               for v in inp.get("visibility", [])],
                "locks": [{**e, "ask": round(e["ask"] - t0, 2)} for e in getattr(self.f.mlock, "trace", [])],
                "waits": [round(w - t0, 2) for w in inp.get("waits_watched", [])],
                "errors": [{**e, "t": round(e["t"] - t0, 2)} for e in inp.get("errors_watched", [])],
                "takes": [(round(a - t0, 2), ms, n, c) for a, ms, n, c in inp.get("takes_watched", [])]}
        return self.out

    def frames(self):
        """The page's frames now, wherever they run: the driver's open cross-origin frames (by frame
        id, with the runtime that runs each and the one that embeds it), the in-process windows of
        another origin of a runtime's site (contexts), and those Firefox refused to load (b720e)."""
        with self.f.serving:
            return {"open": [{"id": fid, "url": self.f.frame_url.get(fid), "host": host.id,
                              "host_pid": self.pids.get(id(host)),
                              "parent": getattr(self.f.frame_parent.get(fid), "id", None)}
                             for fid, host in sorted(self.f.frame_host.items()) if not host.done],
                    "contexts": list(self.f.contexts), "refused": list(self.f.refused)}

    def note(self, what, **data):
        self.out["events"].append({"t": round(time.time() - self.t0, 1), "what": what, **data})
        print(f"  background: {what} {json.dumps(data)[:300] if data else ''}", flush=True)

    # ---- the page ----

    def control(self, source, what, timeout=60):
        t = time.time()
        r = self.f.control(source, timeout)
        if r is None:
            raise RuntimeError(f"{what}: no control result in {timeout} s")
        if "value" not in r:
            raise RuntimeError(f"{what}: {r}")
        self.out.setdefault("control_ms", []).append([what, round((time.time() - t) * 1000)])
        return r["value"]

    def state(self, what):
        s = json.loads(self.control(STATE, what))
        self.out.setdefault("states", {})[what] = s
        return s

    def use(self, use):
        """The action in the runtime, as realsites_phone.use_page() does it in Firefox."""
        out = {"requested": use}
        self.out["action"] = out
        if not use:
            out["status"] = "none"
            return True
        self.control(action_source(use), "action_start")
        end = time.time() + BG_ACTION_TIMEOUT
        seen = None
        while time.time() < end:
            # a poll waits behind the page's own bridge calls (Facebook's IndexedDB: over 60 s once)
            v = self.control(POLL, "action_poll", timeout=max(60, int(end - time.time())))
            if v:
                seen = json.loads(v)
                break
            time.sleep(0.5)
        if seen is None:
            out.update(status="error", why=f"no outcome in {BG_ACTION_TIMEOUT} s")
            return False
        out.update(seen)
        out["status"], why = R.judge(use, seen)
        if use["kind"] == "scroll" and "steps" in seen:
            out["reached_end"] = R.reached_end(seen)
            out["step_kinds"] = [R.step_kind(st) for st in seen["steps"]]
        if why:
            out["why"] = why
        self.note("action", status=out["status"], why=why)
        return out["status"] == "ok"

    # ---- the processes ----

    def pid_of(self, rt):
        if id(rt) not in self.pids:
            pid = mrt_phone.pid_in(rt.log_path) if PHONE else (rt.proc.pid if rt.proc else None)
            if pid:
                self.pids[id(rt)] = pid
        return self.pids.get(id(rt))

    def live(self):
        with self.f.serving:
            return [r for r in self.f.runtimes if not r.done and r.proc is not None]

    def bridge_pid(self):
        """The bridge tab's content process (read in the tab once, before it is left)."""
        if self.out.get("bridge_pid") is None:
            m = self.f.m
            with self.f.mlock:
                try:
                    m.switch_to_window(self.f.bridge_handle, focus=False)
                    self.out["bridge_pid"] = m.execute_script("return Services.appinfo.processID;", sandbox="system")
                except Exception as e:
                    self.note("bridge pid", error=repr(e)[:200])
                finally:
                    self.f.context = None
        return self.out.get("bridge_pid")

    def point(self, what):
        """Every live runtime's memory and state, their total, and the bridge tab's process."""
        t = round(time.time() - self.t0, 1)
        runtimes = []
        for rt in self.live():
            pid = self.pid_of(rt)
            if pid:
                runtimes.append({"id": rt.id, "url": rt.url, "site": rt.site, "frames": len(rt.frames), **read_process(pid)})
        keys = ("uss", "private_anon", "private_anon_less_lazyfree", "lazyfree", "swap", "rss", "pss", "minflt", "majflt")
        total = {k: round(sum(r.get(k, 0) for r in runtimes), 2) for k in keys}
        p = {"t": t, "runtimes": runtimes, "count": len(runtimes), "total": total, "tab_hidden": self.f.tab_hidden(),
             "frames": self.frames()}
        bpid = self.bridge_pid()
        if PHONE and bpid:
            p["bridge"] = {"pid": bpid, **D.mem(bpid)}
            # the runtimes whose oom_score_adj is not the bridge process's now (a priority lmkd sees differently)
            p["adj_differs"] = [r["id"] for r in runtimes if r.get("adj") != p["bridge"].get("adj")]
        elif bpid:
            p["bridge"] = read_process(bpid)
        self.out["points"][what] = p
        self.note("point " + what, count=len(runtimes), total_private_anon=total["private_anon"],
                  bridge_uss=(p.get("bridge") or {}).get("uss"))
        return p

    def log_lines(self, rt, prefix):
        try:
            return [l for l in open(rt.log_path, errors="replace") if l.startswith(prefix)] if rt.log_path else []
        except OSError:
            return []

    def ask_all(self, flag, prefix, what, timeout=30):
        """A cleanup or a pageout in every live runtime; each one's new log line (MRT_CLEANUP,
        MRT_PAGEOUT) parsed."""
        rts = self.live()
        before = {id(rt): len(self.log_lines(rt, prefix)) for rt in rts}
        t = time.time()
        for rt in rts:
            self.f.ask(rt, **{flag: True})
        got = {}
        while time.time() - t < timeout and len(got) < len(rts):
            for rt in rts:
                lines = self.log_lines(rt, prefix)
                # a line still being written has no newline yet: read it again next time (task 2c36d:
                # Amazon's MRT_PAGEOUT was once taken half written)
                if id(rt) not in got and len(lines) > before[id(rt)] and lines[-1].endswith("\n"):
                    try:
                        got[id(rt)] = {"id": rt.id, "after_s": round(time.time() - t, 1), **json.loads(lines[-1][len(prefix):] or "null")}
                    except ValueError:
                        got[id(rt)] = {"id": rt.id, "line": lines[-1][:300]}
            time.sleep(0.2)
        missing = [rt.id for rt in rts if id(rt) not in got]
        self.out.setdefault(flag, {})[what] = {"runtimes": list(got.values()), "missing": missing}
        return got

    def wait_log(self, rt, needle, count, timeout):
        """When runtime `rt`'s log has more than `count` lines containing `needle`; None on timeout."""
        end = time.time() + timeout
        while time.time() < end:
            if sum(needle in l for l in self.log_lines(rt, "")) > count:
                return round(time.time() - self.t0, 2)
            time.sleep(0.05)
        return None

    def count_log(self, rt, needle):
        return sum(needle in l for l in self.log_lines(rt, ""))

    # ---- the bridge tab ----

    def tab_visibility(self):
        m = self.f.m
        with self.f.mlock:
            try:
                m.switch_to_window(self.f.bridge_handle, focus=False)
                return m.execute_script("return document.visibilityState", sandbox="mirror", new_sandbox=False)
            except Exception as e:
                return repr(e)[:200]
            finally:
                self.f.context = None

    def probe_tab(self):
        """LOCK_PROBE=1 (task 40579): the tab's own view now, read directly: its visibility, its clock
        and how many events wait in its input queue."""
        m = self.f.m
        t = time.time()
        with self.f.mlock:
            try:
                m.switch_to_window(self.f.bridge_handle, focus=False)
                v = m.execute_script("return [document.visibilityState, Date.now(), (globalThis.inputQueue || []).length,"
                                     " (globalThis.inputQueue || []).map(e => e.type).join()]",
                                     sandbox="mirror", new_sandbox=False)
            except Exception as e:
                v = repr(e)[:120]
            finally:
                self.f.context = None
        self.out.setdefault("tab_probe", []).append({"t": round(t - self.t0, 2), "ms": round((time.time() - t) * 1000), "v": v})

    def tab_title(self):
        """The bridge tab's title as the tab tray shows it: its copy of the runtime's document's
        (BG_MIRROR=1), or, for a lean tab with no copy, one given it here so that its tab can be told
        from the app's other tabs (none of the page's code runs in the tab)."""
        m = self.f.m
        with self.f.mlock:
            try:
                m.switch_to_window(self.f.bridge_handle, focus=False)
                if not self.out["bridge_mirror"]:
                    m.execute_script("document.title = arguments[0];", script_args=(f"mrt-bridge-{int(self.t0)}",),
                                     sandbox="mirror", new_sandbox=False)
                    time.sleep(1)
                return m.execute_script("return document.title", sandbox="mirror", new_sandbox=False)
            except Exception as e:
                return None
            finally:
                self.f.context = None

    def hide(self):
        m = self.f.m
        if PHONE:
            mrt_phone.adb("shell", "am", "start", "-a", "android.intent.action.VIEW", "-d", D.OTHER_URL,
                          "-n", f"{R.PKG}/org.mozilla.fenix.IntentReceiverActivity")
        else:
            with self.f.mlock:
                self.other_tab = m.open(type="tab", focus=True)["handle"]
                m.switch_to_window(self.f.bridge_handle, focus=False)
                self.f.context = None

    def show(self):
        m = self.f.m
        if PHONE:
            # by its title: the app's other tabs (kept with SCRATCH_PROFILE) are not the bridge tab;
            # checked by the bridge process reaching the foreground, tapped again if not (task 2c36d)
            self.out["reselect"] = D.select_tab(True, self.out.get("bridge_title"), pid=self.out.get("bridge_pid"))
        else:
            with self.f.mlock:
                if self.other_tab is not None:
                    m.switch_to_window(self.other_tab, focus=False)
                    m.close()
                    self.other_tab = None
                m.switch_to_window(self.f.bridge_handle, focus=True)
                self.f.context = None

    def wait_hidden(self, hidden, timeout):
        """Until the tab's own visibilitychange (INPUT_CAPTURE) says `hidden`; else the driver sets it."""
        end = time.time() + timeout
        while time.time() < end:
            if self.f.hidden == hidden:
                self.f.hidden_override = None
                return "tab"
            if os.environ.get("LOCK_PROBE") == "1":
                self.probe_tab()
            time.sleep(0.1)
        self.f.hidden_override = hidden
        return "driver"

    def match_adj(self, bpid, what):
        """Each runtime's oom_score_adj set to the bridge process's, which lmkd kills by: adb's
        shell starts them at -1000, never killed. The shell may raise its processes' and lower them
        again only as far as its own minimum, so a value that did not take is recorded as such."""
        if not BG_MATCH_ADJ:
            return None
        target = D.read_adj(bpid)
        out = {"bridge_adj": target, "runtimes": []}
        for rt in self.live():
            pid = self.pid_of(rt)
            if not pid or target is None:
                continue
            before = sh(f"cat /proc/{pid}/oom_score_adj").strip()
            sh(f"echo {target} > /proc/{pid}/oom_score_adj")
            after = sh(f"cat /proc/{pid}/oom_score_adj").strip()
            out["runtimes"].append({"id": rt.id, "pid": pid, "before": before, "after": after,
                                    "matched": after == str(target)})
        self.out.setdefault("adj_match", {})[what] = out
        return out

    # ---- the schedule ----

    def run(self):
        stop = threading.Event()
        if PHONE:
            # "Stay in Firefox" and DRM prompts turned down for the whole run, as background_phone.py does
            threading.Thread(target=D.dismiss_prompts, args=(stop,), daemon=True).start()
        screen = None
        try:
            if PHONE:
                # the screen kept on for the run (drop_wake_phone.ScreenOn, task 3ed91)
                screen = D.ScreenOn().__enter__()
            self.schedule()
        except Exception as e:
            import traceback
            traceback.print_exc()
            self.out["error"] = repr(e)[:500]
            self.note("error", error=repr(e)[:300])
        finally:
            stop.set()
            self.f.hidden_override = None
            self.f.leaving = False
            if screen is not None:
                try:
                    screen.__exit__(None, None, None)
                except Exception as e:
                    screen.record["error"] = repr(e)[:200]
                self.out["screen"] = screen.record
            self.out["wall_s"] = round(time.time() - self.t0, 1)
            self.finished = True

    def schedule(self):
        f = self.f
        page = f.page
        use = action_for(self.name)
        self.reuse_action = use
        self.out["viewport"] = page.viewport
        # 1. load, as Firefox's load()
        started = getattr(page, "started_at", self.t0)
        time.sleep(max(0.0, started + LOAD_FIRST_S - time.time()))
        complete = False
        for _ in range(LOAD_TRIES):
            if self.control("return document.readyState", "ready_state") == "complete":
                complete = True
                break
            time.sleep(2)
        self.out["load"] = {"complete": complete, "s": round(time.time() - started, 1)}
        self.state("loaded")
        # 2. the site's use
        if not self.use(use):
            self.note("stop", why="the action failed: no memory point")
            return
        if use:
            # the viewports right after the action, as background_phone.py reads Firefox's (task 32794)
            self.state("after_action")
        # 3. settle, the foreground points
        time.sleep(AFTER_USE_S)
        self.state("after_use")
        if PHONE and self.bridge_pid():
            self.match_adj(self.bridge_pid(), "fg")
        self.point("fg_raw")
        self.ask_all("cleanup", "MRT_CLEANUP ", "fg")
        self.point("fg")
        # 4. to the background
        self.out["bridge_title"] = self.tab_title()
        hib = self.count_log(page, "interactive: hibernated at")
        t_switch = time.time()
        # the bridge ops from now until the runtime woke run under the hidden tab's script timeout:
        # an op that began before the tab's visibilitychange reached the driver may wait on a timer of
        # the suspended window (mini_realsites.OP_HIDDEN_TIMEOUT_S, task 3ed91)
        f.leaving = True
        self.hide()
        # the tab's visibilitychange reaches the driver through the Marionette connection, which a
        # bridge op in flight at the hide may hold up to its hidden-tab timeout (task 3ed91)
        self.out["hidden_by"] = self.wait_hidden(True, 5 + OP_HIDDEN_TIMEOUT_S)
        self.out["tab_visibility_hidden"] = self.tab_visibility()
        self.out["hibernated_at_s"] = self.wait_log(page, "interactive: hibernated at", hib, 15)
        bpid = self.bridge_pid()
        if PHONE and bpid:
            self.out["hold"] = D.wait_background(LockedChrome(f), bpid, frames=False)
            self.match_adj(bpid, "bg")
        # 5. in the background
        target = (self.out.get("hold", {}).get("since_call_s") or 0) + BG_WAIT
        matched = (BG_MATCH or {}).get(self.name, {}).get("bg_s")
        if matched is not None:
            target = matched
        self.out["bg_s_target"] = {"s": target, "from": "BG_MATCH" if matched is not None else "hold + BG_WAIT"}
        time.sleep(max(0.0, t_switch + target - time.time()))
        self.out["bg_s"] = round(time.time() - t_switch)
        self.point("bg_raw")
        self.ask_all("cleanup", "MRT_CLEANUP ", "bg")
        self.point("bg")
        if BG_PAGEOUT:
            # the drift window (task bfe0e): the same samples as after the pageout, with no pageout, so
            # zram's growth from the rest of the phone over 15 s is measured in the same run
            drift = []
            for wait in (0, 5, 10):
                time.sleep(wait)
                drift.append({"s": wait, "t": round(time.time() - self.t0, 1), **swap_sample()})
            zram_before = mrt_phone.zram() if PHONE else None
            before_full = {"t": round(time.time() - self.t0, 1), **swap_sample()}
            t_po = time.time()
            self.ask_all("pageout", "MRT_PAGEOUT ", "bg", timeout=60)
            samples = []
            for wait in (0, 5, 10):
                time.sleep(wait)
                samples.append({"s": wait, "t": round(time.time() - self.t0, 1), "since_pageout_s": round(time.time() - t_po, 1), **swap_sample()})
            self.out["zram"] = {"before": zram_before, "before_full": before_full, "after": samples, "drift": drift}
            self.point("paged")
        # 6. back
        woke = self.count_log(page, "interactive: woken at")
        t_call = time.time()
        self.show()
        # (the phone's tab tray takes seconds of UI dumps before its tap: the show is when it returns)
        t_show = time.time()
        shown_by = self.wait_hidden(False, 10)
        woken = self.wait_log(page, "interactive: woken at", woke, 20)
        f.leaving = False
        layout_sent = time.time()
        layout = json.loads(self.control(LAYOUT, "resume_layout"))
        self.out["resume"] = {"shown_by": shown_by, "show_call_s": round(t_call - self.t0, 2), "show_s": round(t_show - self.t0, 2),
                              "woken_after_show_s": None if woken is None else round(woken - (t_show - self.t0), 2),
                              "layout_read_after_show_s": round(time.time() - t_show, 2),
                              "layout_read_round_trip_ms": round((time.time() - layout_sent) * 1000), **layout,
                              "endpoint": "first driver layout read after the runtime woke; not a first paint"}
        if PHONE and bpid:
            self.out["resume"]["bridge_adj"] = D.read_adj(bpid)
        t_layout = time.time()
        if BG_PAGEOUT:
            # memory coming back from zram after the reselect (task bfe0e): read from outside the
            # processes, which faults nothing in; the reselected point stays RESELECT_S after the layout
            for s in (5, 15):
                time.sleep(max(0.0, t_layout + s - time.time()))
                self.point(f"resume_{s}s")
            time.sleep(max(0.0, t_layout + RESELECT_S - time.time()))
        else:
            time.sleep(RESELECT_S)
        if PHONE and bpid:
            self.match_adj(bpid, "reselected")
        self.ask_all("cleanup", "MRT_CLEANUP ", "reselected")
        self.point("reselected")
        final = self.state("final")
        after = self.out["states"]["after_use"]
        self.out["state_kept"] = {k: [after.get(k), final.get(k)] for k in ("url", "y", "height", "elements", "video", "fixture")}
        if BG_PAGEOUT:
            # the page used again after the pageout and wake (task bfe0e): its configured action once
            # more, judged as the first; the memory and faults after it
            first = self.out["action"]
            self.out["action"] = None
            use = self.reuse_action
            try:
                self.use(use)
            except Exception as e:
                self.out["action"] = {"requested": use, "status": "error", "why": repr(e)[:300]}
            self.out["reuse"], self.out["action"] = self.out["action"], first
            self.point("after_reuse")
        self.out["priority"] = ("the runtime processes are adb shell's children: Android keeps them in the shell's cgroup "
                                "and never moves them between its foreground and background app groups as it does the bridge's")
