"""Runtime control checks (bench/runtime_control.py): python3 bench/test_runtime_control.py

Broker: the queue, deduplication, cancellation, deadlines, retention and identity checks, against a
viewer channel with no runtime behind it (the test plays the runtime). Service: the real driver and
runtime on local fixtures, with no renderer unless a test attaches one through the viewer API.
"""
import fcntl
import functools
import http.server
import json
import os
from pathlib import Path
import selectors
import signal
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from urllib.request import Request, urlopen

import http_viewer
import runtime_control
from runtime_control import Broker, ControlError

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent


class Runtime:
    """The test's stand-in for a runtime: takes what Viewer.wait gives and answers control records."""

    def __init__(self, broker, viewer):
        self.broker, self.viewer = broker, viewer

    def take(self):
        return [e for e in self.viewer.wait({"busy": True, "until": None, "now": 0})["ok"]["events"]]

    def answer(self, record, value=None, **reply):
        self.broker.control_result(None, dict({"id": record["id"]}, **({"value": value} if value is not None else {}), **reply))


class BrokerChecks(unittest.TestCase):
    def setUp(self):
        self.broker = Broker()
        self.viewer = http_viewer.Viewer("page", "http://example.test/", [800, 600])
        self.runtime_id = self.broker.runtime_opening("http://example.test/")
        self.broker.runtime_started(self.viewer, None)
        self.broker.waited(None)
        self.doc = self.broker.documents["main"].id
        self.rt = Runtime(self.broker, self.viewer)

    def tearDown(self):
        self.broker.stop()

    def execute(self, op_id, source="return '1'", **kw):
        return self.broker.execute(op_id, self.runtime_id, "main", kw.pop("document_id", self.doc), source, **kw)

    def test_one_order_for_input_and_control(self):
        session = self.viewer.attach([800, 600])["session"]
        self.viewer.ready = self.viewer.viewport_applied = True
        a = self.execute("a")
        self.viewer.input(session, 0, [{"type": "click", "task": 1}])
        b = self.execute("b")
        self.viewer.input(session, 0, [{"type": "click", "task": 2}])
        events = self.rt.take()
        self.assertEqual([e.get("id", e.get("task")) for e in events], [a.record["id"], 1, b.record["id"], 2])
        self.assertEqual(a.sequence, [1])
        self.assertEqual(b.sequence, [3])
        self.assertEqual(a.state, "running")
        self.rt.answer(events[2], '"b"')
        self.rt.answer(events[0], '"a"')
        self.assertEqual(self.broker.status("a")["result"], {"kind": "value", "value": "a"})
        self.assertEqual(self.viewer.session, session)

    def test_queue_bound_and_control_ops_stay_available(self):
        for i in range(runtime_control.MAX_QUEUED):
            self.execute(f"q{i}")
        with self.assertRaises(ControlError) as e:
            self.execute("over")
        self.assertEqual(e.exception.code, "queue_full")
        self.assertEqual(self.broker.status("q3")["state"], "queued")
        self.assertEqual(self.broker.cancel("q3")["state"], "cancelled")
        self.assertEqual(self.broker.info(self.runtime_id)["runtime_id"], self.runtime_id)
        self.execute("fits")
        big = "x" * runtime_control.MAX_SOURCE
        with self.assertRaises(ControlError):
            self.execute("big", big + "y")

    def test_async_bound(self):
        for i in range(runtime_control.MAX_AWAITING):
            self.execute(f"p{i}", poll="return '1'")
        with self.assertRaises(ControlError) as e:
            self.execute("p-over", poll="return '1'")
        self.assertEqual(e.exception.code, "queue_full")

    def test_duplicate_ids(self):
        a = self.execute("same")
        self.assertIs(self.execute("same"), a)
        with self.assertRaises(ControlError) as e:
            self.execute("same", "return '2'")
        self.assertEqual(e.exception.code, "operation_conflict")
        self.assertEqual(len(self.rt.take()), 1)

    def test_queued_cancel_never_runs_started_cancel_discards(self):
        a = self.execute("a")
        out = self.broker.cancel("a")
        self.assertEqual(out["error"]["execution_state"], "not_started")
        self.assertEqual(self.rt.take(), [])
        b = self.execute("b")
        (record,) = self.rt.take()
        self.assertEqual(b.state, "running")
        out = self.broker.cancel("b")
        self.assertEqual((out["state"], out["error"]["execution_state"]), ("cancelled", "started"))
        self.rt.answer(record, '"late"')
        self.assertEqual(self.broker.stats["late_results"], 1)
        self.assertNotIn("result", self.broker.status("b"))

    def test_deadline(self):
        self.execute("queued", timeout_ms=50)
        b = self.execute("taken", timeout_ms=50)
        time.sleep(0.01)
        # (take only the second: the first stays queued)
        self.viewer.withdraw(None, b.record)
        b.record["taken"] = True
        time.sleep(0.2)
        self.assertEqual(self.broker.status("queued")["error"]["execution_state"], "not_started")
        self.assertEqual(self.broker.status("taken")["error"], {"code": "deadline_exceeded", "message": "the deadline passed; the runtime may still be running it",
                                                               "phase": "execution", "execution_state": "unknown"})
        self.assertEqual(self.rt.take(), [])

    def test_stale_and_replaced_documents(self):
        with self.assertRaises(ControlError) as e:
            self.execute("x", document_id="d-nope")
        self.assertEqual(e.exception.code, "stale_document")
        queued = self.execute("queued")
        running = self.execute("running")
        self.viewer.withdraw(None, running.record)
        running.record["taken"] = True
        self.viewer.navigation_committed("http://example.test/next", 4242)
        self.assertEqual(self.broker.status("queued")["error"]["code"], "stale_document")
        self.assertEqual(self.broker.status("running")["error"]["code"], "document_changed")
        new = self.broker.documents["main"].id
        self.assertNotEqual(new, self.doc)
        self.assertEqual(self.broker.info(self.runtime_id)["pid"], 4242)
        # (a record queued for the old document never reaches the new one)
        self.assertIsNone(self.viewer.control(None, {"type": "control", "id": "c"}, self.viewer.doc_epoch - 1))
        self.assertEqual(self.rt.take(), [])
        with self.assertRaises(ControlError):
            self.execute("old", document_id=self.doc)
        self.execute("new", document_id=new)

    def test_frames(self):
        self.viewer.add_frame(7)
        frame = self.broker.frame_id(7)
        self.assertTrue(frame.startswith("f-"))
        doc = self.broker.documents[frame].id
        op = self.broker.execute("f", self.runtime_id, frame, doc, "return '1'")
        events = self.viewer.wait_frame(7, {"busy": True})["ok"]["events"]
        self.assertEqual([e["id"] for e in events], [op.record["id"]])
        self.assertEqual(self.rt.take(), [])
        self.broker.control_result(7, {"id": events[0]["id"], "value": "5"})
        self.assertEqual(self.broker.status("f")["result"]["value"], 5)
        g = self.broker.execute("g", self.runtime_id, frame, doc, "return '1'")
        self.viewer.remove_frame(7)
        self.assertEqual(self.broker.status("g")["error"]["code"], "stale_document")
        self.assertTrue(g.record is None)
        with self.assertRaises(ControlError) as e:
            self.broker.execute("h", self.runtime_id, frame, doc, "return '1'")
        self.assertEqual(e.exception.code, "frame_not_found")

    def test_async_polls_without_holding_the_queue(self):
        op = self.execute("p", poll="return 'poll'")
        (start,) = self.rt.take()
        self.rt.answer(start, '{"pending": true}')
        self.assertEqual(op.state, "awaiting")
        other = self.execute("other")
        deadline = time.monotonic() + 2
        seen = []
        while time.monotonic() < deadline and not any(e.get("source") == "return 'poll'" for e in seen):
            seen += self.rt.take()
            time.sleep(0.02)
        self.assertEqual(seen[0]["id"], other.record["id"])
        poll = next(e for e in seen if e.get("source") == "return 'poll'")
        self.rt.answer(poll, '"settled"')
        self.assertEqual(self.broker.status("p")["result"]["value"], "settled")
        self.assertGreaterEqual(len(op.sequence), 2)

    def test_results_and_retention(self):
        for value, reply, code in ((None, {"error": "threw", "message": "boom"}, "script_error"),
                                   (None, {"error": "result is not a string: object"}, "unsupported_value"),
                                   ("not json", {}, "unsupported_value")):
            op = self.execute("r" + code + str(value))
            (record,) = self.rt.take()
            self.rt.answer(record, value, **reply)
            self.assertEqual(self.broker.status(op.id)["error"]["code"], code)
        for i in range(runtime_control.RETAIN_COUNT + 3):
            self.execute(f"k{i}")
            (record,) = self.rt.take()
            self.rt.answer(record, "null")
        self.assertEqual(self.broker.status("k0"), {"operation_id": "k0", "state": "unknown"})
        self.assertEqual(self.broker.status(f"k{runtime_control.RETAIN_COUNT + 2}")["result"], {"kind": "value", "value": None})
        self.assertLessEqual(len(self.broker.retained), runtime_control.RETAIN_COUNT)

    def test_runtime_end_fails_operations_and_frees_the_slot(self):
        self.execute("q")
        r = self.execute("r")
        self.viewer.withdraw(None, r.record)
        r.record["taken"] = True
        self.broker.runtime_ended("crashed")
        self.assertEqual(self.broker.status("q")["error"]["execution_state"], "not_started")
        self.assertEqual(self.broker.status("r")["error"]["execution_state"], "unknown")
        self.assertEqual(self.broker.list(), {"runtimes": [], "previous": {"runtime_id": self.runtime_id, "state": "exited",
                                                                         "url": "http://example.test/", "error": "crashed"}})
        self.assertNotEqual(self.broker.runtime_opening("http://example.test/"), self.runtime_id)
        with self.assertRaises(ControlError) as e:
            self.broker.runtime_opening("http://example.test/")
        self.assertEqual(e.exception.code, "runtime_exists")


FIXTURES = {
    "main.html": """<!doctype html><title>main</title><button id=b>b</button><output id=n>0</output>
<iframe id=child src="http://127.0.0.1:@PORT@/child.html" width=200 height=100></iframe>
<script>
window.log = [];
let n = 0;
document.getElementById('b').addEventListener('click', () => { log.push('click'); window.clicked = true;
  document.getElementById('n').textContent = String(++n); });
</script>""",
    "child.html": "<!doctype html><title>child</title><p>child</p><script>window.childMark = 'child:' + location.host;</script>",
    "second.html": "<!doctype html><title>second</title><p>second</p>",
}


class Service(unittest.TestCase):
    """The driver in control mode (VIEWER_CONTROL) with the real runtime."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="mrt-control-")
        self.root = Path(self.tmp.name)
        site = self.root / "site"
        site.mkdir()

        class Quiet(http.server.SimpleHTTPRequestHandler):
            def log_message(self, *args):
                pass

        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Quiet, directory=str(site)))
        for name, text in FIXTURES.items():
            (site / name).write_text(text.replace("@PORT@", str(self.server.server_port)))
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.base = f"http://localhost:{self.server.server_port}/"
        self.proc = None

    def start(self, url=None):
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(("MRT_", "API_", "REALSITE", "REPLAY", "BRIDGE_", "MINI_", "VIEWER_"))
               and k not in ("ONLY", "EXTRA_SITES", "NO_FIREFOX", "INTERACTIVE", "INTERACTIVE_S", "RENDER", "HEAP_SCAN", "DISPLAY", "WAYLAND_DISPLAY")}
        for key in ("REALSITE_BIN", "API_BIN"):
            if os.environ.get(key):
                env[key] = os.environ[key]
        env.update(VIEWER_HTTP="127.0.0.1:0", VIEWER_CONTROL=str(self.root / "token"), FIREFOX_BIN="/nonexistent/firefox",
                   REALSITES_PROFILE=str(self.root / "profile"), MINI_OUT=str(self.root / "result.json"),
                   MINI_DIR=str(self.root / "logs"), MRT_CONSOLE_DIR=str(self.root / "console"), REALSITE_ARGS="--console")
        if url:
            env.update(ONLY="page", EXTRA_SITES=json.dumps({"page": url}))
        self.stderr = open(self.root / "driver.log", "w")
        self.proc = subprocess.Popen([sys.executable, "-S", str(HERE / "mini_realsites.py")], env=env,
                                     stdout=subprocess.PIPE, stderr=self.stderr, text=True)
        selector = selectors.DefaultSelector()
        selector.register(self.proc.stdout, selectors.EVENT_READ)
        try:
            self.assertTrue(selector.select(15), "service did not start")
            line = self.proc.stdout.readline()
            self.assertTrue(line.startswith("VIEWER_URL "), line + (self.root / "driver.log").read_text())
        finally:
            selector.close()
        self.viewer_url = line.split()[1]
        self.origin = self.viewer_url.split("/?")[0]
        self.viewer_token = self.viewer_url.split("token=")[1]
        self.proc.stdout.readline()  # CONTROL ...
        self.assertEqual(os.stat(self.root / "token").st_mode & 0o777, 0o600)
        self.token = (self.root / "token").read_text().strip()

    def control(self, op, body=None, token=None, headers=None):
        req = Request(self.origin + "/control/" + op, data=json.dumps(body or {}).encode(),
                      headers={"Authorization": "Bearer " + (token or self.token), "Content-Type": "application/json", **(headers or {})})
        with urlopen(req, timeout=60) as response:
            return json.load(response)

    def ok(self, op, body=None):
        out = self.control(op, body)
        self.assertIn("result", out, out)
        return out["result"]

    def api(self, path, body=None):
        req = Request(self.origin + "/api/" + path, data=None if body is None else json.dumps(body).encode(),
                      headers={"X-Viewer-Token": self.viewer_token, "Content-Type": "application/json"})
        with urlopen(req, timeout=10) as response:
            return json.load(response)

    def run_js(self, info, source, op_id, frame="main", **kw):
        doc = next(f["document_id"] for f in info["frames"] if f["frame_id"] == frame)
        return self.control("broker.execute", dict({"operation_id": op_id, "runtime_id": info["runtime_id"], "frame_id": frame,
                                                    "document_id": doc, "source": source}, **kw))

    def tearDown(self):
        if self.proc:
            if self.proc.poll() is None:
                self.proc.send_signal(signal.SIGINT)
                try:
                    self.proc.wait(timeout=30)
                except subprocess.TimeoutExpired:
                    self.proc.kill()
                    self.proc.wait()
            self.proc.stdout.close()
            self.stderr.close()
        self.server.shutdown()
        self.server.server_close()
        self.tmp.cleanup()

    def test_access_policy(self):
        self.start()
        # (the renderer's token is not a control token)
        for headers, token, code in (({}, "wrong", 401), ({}, self.viewer_token, 401),
                                     ({"Origin": "http://elsewhere.test"}, None, 403)):
            with self.assertRaises(Exception) as e:
                self.control("runtime.list", token=token, headers=headers)
            self.assertEqual(e.exception.code, code)
            e.exception.close()
        self.assertEqual(self.ok("runtime.list"), {"runtimes": []})
        self.assertEqual(self.api("runtimes"), [])

    def test_detached_open_close_reopen(self):
        self.start()
        info = self.ok("runtime.open", {"url": self.base + "second.html"})
        self.assertEqual((info["state"], info["renderer"]), ("ready", {"attached": False}))
        self.assertTrue(info["runtime_id"].startswith("r-") and str(info["pid"]) not in info["runtime_id"])
        self.assertEqual(self.control("runtime.open", {"url": self.base + "second.html"})["error"]["code"], "runtime_exists")
        out = self.run_js(info, "return JSON.stringify([document.title, document.readyState !== 'loading'])", "t1")
        self.assertEqual(out["result"]["result"]["value"], ["second", True])
        self.assertEqual(self.api("runtimes")[0]["pid"], info["pid"])
        closed = self.ok("runtime.close", {"runtime_id": info["runtime_id"]})
        self.assertEqual(closed["state"], "closed")
        self.assertEqual(self.ok("runtime.list")["runtimes"], [])
        self.assertEqual(self.api("runtimes"), [])
        again = self.ok("runtime.open", {"url": self.base + "second.html"})
        self.assertNotEqual(again["runtime_id"], info["runtime_id"])
        self.assertNotEqual(again["pid"], info["pid"])
        self.assertNotEqual(again["frames"][0]["document_id"], info["frames"][0]["document_id"])
        self.assertEqual(again["viewer_url"], info["viewer_url"])
        self.assertEqual(self.run_js(info, "return '1'", "t2")["error"]["code"], "runtime_not_found")
        self.assertEqual(self.ok("operation.status", {"operation_id": "t1"})["state"], "done")
        # (a failed open frees the slot and says why; the listener stays)
        self.ok("runtime.close", {"runtime_id": again["runtime_id"]})
        failed = self.control("runtime.open", {"url": f"http://127.0.0.1:{self.free_port()}/x.html"})
        self.assertEqual(failed["error"]["code"], "runtime_exited")
        self.assertEqual(self.ok("runtime.list")["previous"]["state"], "failed")
        self.assertEqual(self.ok("runtime.open", {"url": self.base + "second.html"})["state"], "ready")

    @staticmethod
    def free_port():
        import socket
        with socket.socket() as s:
            s.bind(("127.0.0.1", 0))
            return s.getsockname()[1]

    def wait_frame(self, info_id):
        end = time.monotonic() + 20
        while time.monotonic() < end:
            info = self.ok("page.info", {"runtime_id": info_id})
            frames = [f for f in info["frames"] if f["frame_id"] != "main" and f["ready"]]
            if frames:
                return info, frames[0]
            time.sleep(0.2)
        self.fail("the child frame's runtime did not become ready")

    def test_url_launch_frames_and_navigation(self):
        self.start(self.base + "main.html")
        end = time.monotonic() + 30
        while not self.ok("runtime.list")["runtimes"] or self.ok("runtime.list")["runtimes"][0]["state"] != "ready":
            self.assertLess(time.monotonic(), end)
            time.sleep(0.1)
        rid = self.ok("runtime.list")["runtimes"][0]["runtime_id"]
        info, frame = self.wait_frame(rid)
        self.assertTrue(frame["frame_id"].startswith("f-"))
        self.assertTrue(frame["url"].endswith("/child.html"))
        child = self.run_js(info, "return JSON.stringify(window.childMark)", "c1", frame=frame["frame_id"])
        self.assertEqual(child["result"]["result"]["value"], f"child:127.0.0.1:{self.server.server_port}")
        main = self.run_js(info, "return JSON.stringify(window.childMark === undefined && typeof log)", "c2")
        self.assertEqual(main["result"]["result"]["value"], "object")
        old_main = info["frames"][0]["document_id"]
        self.run_js(info, "location.href = '/second.html'; return 'null'", "nav")
        end = time.monotonic() + 30
        while True:
            now = self.ok("page.info", {"runtime_id": rid})
            if now["frames"][0]["document_id"] != old_main:
                break
            self.assertLess(time.monotonic(), end, now)
            time.sleep(0.1)
        self.assertEqual(now["runtime_id"], rid)
        self.assertTrue(now["url"].endswith("/second.html"))
        self.assertNotEqual(now["pid"], info["pid"])
        self.assertEqual([f["frame_id"] for f in now["frames"]], ["main"])
        self.assertEqual(self.run_js(info, "return '1'", "stale")["error"]["code"], "stale_document")
        self.assertEqual(self.run_js(info, "return '1'", "gone", frame=frame["frame_id"])["error"]["code"], "frame_not_found")
        self.assertEqual(self.run_js(now, "return JSON.stringify(document.title)", "new")["result"]["result"]["value"], "second")

    def snapshot(self, runtime="page"):
        session = self.api("attach", {"runtime": runtime, "viewport": [800, 600]})["session"]
        end = time.monotonic() + 10
        while time.monotonic() < end:
            batches = self.api("poll?session=" + session + "&after=0")["batches"]
            if batches:
                return session, batches
        self.fail("no snapshot")

    @staticmethod
    def element(batches, ident):
        found = []

        def visit(spec):
            if isinstance(spec, dict):
                if dict(spec.get("a", [])).get("id") == ident:
                    found.append(spec["i"])
                for c in spec.get("c", []):
                    visit(c)
        for batch in batches:
            for op in batch["ops"]:
                if op[0] == "c":
                    for spec in op[2]:
                        visit(spec)
        return found[0]

    def test_shared_order_renderer_coexistence_and_async(self):
        self.start()
        info = self.ok("runtime.open", {"url": self.base + "main.html"})
        session, batches = self.snapshot()
        button, seq = self.element(batches, "b"), batches[-1]["seq"]
        self.api("input", {"session": session, "ack": seq, "events": []})
        click = lambda task: self.api("input", {"session": session, "ack": seq, "events": [
            {"type": "click", "iface": "MouseEvent", "target": button, "active": button, "task": task, "bubbles": True,
             "cancelable": True, "composed": True, "fields": {"button": 0}}]})
        # one order for both: records admitted without waiting, between the renderer's batches
        self.run_js(info, "log.push('A'); return 'null'", "A", wait=False)
        click(1)
        self.run_js(info, "log.push('B'); return 'null'", "B", wait=False)
        click(2)
        last = self.run_js(info, "log.push('C'); return JSON.stringify(log)", "C")
        self.assertEqual(last["result"]["result"]["value"], ["A", "click", "B", "click", "C"])
        self.assertEqual([self.ok("operation.status", {"operation_id": k})["sequence"][0] for k in "ABC"], [1, 3, 5])
        # two callers at once; the renderer keeps its session
        results = {}

        def caller(name):
            for i in range(5):
                results[f"{name}{i}"] = self.run_js(info, f"log.push('{name}{i}'); return JSON.stringify({i})", f"{name}{i}")
        threads = [threading.Thread(target=caller, args=(n,)) for n in ("x", "y")]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
        self.assertTrue(all("result" in r for r in results.values()), results)
        self.api("poll?session=" + session + "&after=" + str(seq))  # (a 409 would mean the session was replaced)
        self.assertTrue(self.ok("page.info", {"runtime_id": info["runtime_id"]})["renderer"]["attached"])
        # a pending asynchronous operation does not keep the human's input waiting
        self.run_js(info, "window.clicked = false; return JSON.stringify({pending: true})", "wait-click", wait=False,
                    poll="return JSON.stringify(window.clicked ? 'clicked' : {pending: true})")
        time.sleep(0.3)
        self.assertEqual(self.ok("operation.status", {"operation_id": "wait-click"})["state"], "awaiting")
        click(3)
        end = time.monotonic() + 5
        while (status := self.ok("operation.status", {"operation_id": "wait-click"}))["state"] != "done":
            self.assertLess(time.monotonic(), end, status)
            time.sleep(0.05)
        self.assertEqual(status["result"]["value"], "clicked")
        self.assertGreater(len(status["sequence"]), 1)
        # the same session still works: nothing displaced it
        self.api("input", {"session": session, "ack": seq, "events": []})

    def test_control_wakes_a_hibernated_page(self):
        self.start()
        info = self.ok("runtime.open", {"url": self.base + "second.html"})
        session, _ = self.snapshot()
        self.api("detach", {"session": session})
        log = self.root / "logs" / "page.log"
        end = time.monotonic() + 10
        while "hibernated at" not in log.read_text():
            self.assertLess(time.monotonic(), end, "the detached page did not hibernate")
            time.sleep(0.1)
        out = self.run_js(info, "return JSON.stringify(document.title)", "wake")
        self.assertEqual(out["result"]["result"]["value"], "second")
        self.assertIn("(control)", log.read_text())

    def test_runtime_crash(self):
        self.start()
        info = self.ok("runtime.open", {"url": self.base + "second.html"})
        self.run_js(info, "return JSON.stringify({pending: true})", "forever", wait=False, poll="return JSON.stringify({pending: true})",
                    timeout_ms=60000)
        os.kill(info["pid"], signal.SIGKILL)
        end = time.monotonic() + 15
        while self.ok("runtime.list")["runtimes"]:
            self.assertLess(time.monotonic(), end)
            time.sleep(0.1)
        self.assertEqual(self.ok("runtime.list")["previous"]["state"], "exited")
        failed = self.ok("operation.status", {"operation_id": "forever"})
        self.assertEqual((failed["error"]["code"], failed["error"]["execution_state"]), ("runtime_exited", "unknown"))
        again = self.ok("runtime.open", {"url": self.base + "second.html"})
        self.assertNotEqual(again["runtime_id"], info["runtime_id"])


class Launcher(unittest.TestCase):
    """tools/view.py --control: the profile lock lasts as long as the service, empty slot or not."""

    def test_profile_lock(self):
        with tempfile.TemporaryDirectory(prefix="mrt-control-view-") as tmp:
            tmp = Path(tmp)
            env = {k: v for k, v in os.environ.items() if not k.startswith(("XDG_",))}
            env.update(XDG_CACHE_HOME=str(tmp / "cache"), XDG_DATA_HOME=str(tmp / "data"))
            cmd = [sys.executable, str(ROOT / "tools/view.py"), "--control", "--profile", str(tmp / "profile")]
            proc = subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            try:
                lines = []
                while not any(line.startswith("CONTROL ") for line in lines):
                    line = proc.stdout.readline()
                    self.assertTrue(line, "".join(lines))
                    lines.append(line)
                second = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=30)
                self.assertEqual(second.returncode, 1)
                self.assertIn("Profile already in use", second.stderr)
                token_file = next(line for line in lines if line.startswith("CONTROL ")).split("token file ")[1].strip()
                self.assertEqual(os.stat(token_file).st_mode & 0o777, 0o600)
                with open(tmp / "profile" / ".viewer.lock", "a") as lock:
                    with self.assertRaises(BlockingIOError):
                        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                proc.send_signal(signal.SIGINT)
                self.assertEqual(proc.wait(timeout=30), 0)
                with open(tmp / "profile" / ".viewer.lock", "a") as lock:
                    fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            finally:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait()
                proc.stdout.close()


if __name__ == "__main__":
    unittest.main()
