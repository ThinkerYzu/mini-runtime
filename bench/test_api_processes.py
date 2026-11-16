"""ApiProcesses (mini_realsites.py): one request at a time per API process, and only per process;
and Runtime.close releases every descriptor of a runtime whose child died.

    python3 bench/test_api_processes.py

The class is taken out of mini_realsites.py without importing it (the module runs a session), and
its processes are a stand-in for mrt-api that answers each JSON line, after `sleep` seconds when
the request asks. Task 1e33a: with one lock for every process, Yahoo's page waited for its
document.cookie behind its ad frames' media loads.
"""
import ast
import contextlib
import errno
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time
import unittest

HERE = Path(__file__).resolve().parent

# The stand-in mrt-api: one reply line per request line, {"ok": [site, op]}, `sleep` seconds late.
FAKE_API = r'''
import json, sys, time
for line in sys.stdin:
    req = json.loads(line)
    time.sleep(req.get("sleep", 0))
    print(json.dumps({"ok": [req["site"], req["op"]]}), flush=True)
'''


def load_class(name, api_bin, out_dir):
    """Class `name` of mini_realsites.py, with the globals ApiProcesses and Runtime read."""
    tree = ast.parse((HERE / "mini_realsites.py").read_text())
    node = next(n for n in tree.body if isinstance(n, ast.ClassDef) and n.name == name)
    namespace = {"contextlib": contextlib, "json": json, "os": os, "shutil": __import__("shutil"),
                 "subprocess": subprocess, "threading": threading, "time": time,
                 "API_BIN": api_bin, "OUT_DIR": out_dir, "PROFILE": out_dir, "VIEWER_STORE": None,
                 "API_ROUTED": set(), "API_ENV_CHECK": False, "API_SLOW_MS": 0}
    exec(compile(ast.Module(body=[node], type_ignores=[]), "mini_realsites.py", "exec"), namespace)
    return namespace[name]


class ApiProcessLocks(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="mrt-api-processes-")
        root = Path(self.tmp.name)
        fake = root / "fake_api.py"
        fake.write_text(FAKE_API)
        launcher = root / "fake-api"
        launcher.write_text(f"#!/bin/sh\nexec {sys.executable} -I {fake}\n")
        launcher.chmod(0o755)
        self.api = load_class("ApiProcesses", str(launcher), str(root))("t")
        self.addCleanup(self.tmp.cleanup)
        self.addCleanup(self.api.close)

    def slow_call(self, site, seconds, out):
        """Starts a request to `site` that takes `seconds`; its reply goes to `out`."""
        t = threading.Thread(target=lambda: out.append(self.api.call(site, site, {"op": "slow", "sleep": seconds})))
        t.start()
        time.sleep(0.3)  # (the request is in the process by then)
        return t

    def test_other_site_does_not_wait(self):
        self.api.call("https://b.test", "https://a.test", {"op": "warm"})
        out = []
        t = self.slow_call("https://a.test", 2.0, out)
        start = time.monotonic()
        reply = self.api.call("https://b.test", "https://a.test", {"op": "cookie"})
        took = time.monotonic() - start
        t.join()
        self.assertEqual(reply, {"ok": ["https://b.test", "cookie"]})
        self.assertLess(took, 1.0, "a request to another site's process waited for the slow one")
        self.assertEqual(out, [{"ok": ["https://a.test", "slow"]}])

    def test_same_site_waits_its_turn(self):
        out = []
        t = self.slow_call("https://a.test", 1.0, out)
        start = time.monotonic()
        reply = self.api.call("https://a.test", "https://a.test", {"op": "cookie"})
        took = time.monotonic() - start
        t.join()
        self.assertEqual(reply, {"ok": ["https://a.test", "cookie"]})
        self.assertGreater(took, 0.5, "two requests shared one process's pipe at once")
        self.assertEqual(self.api.calls, {"slow": 1, "cookie": 1})

    def test_drop_waits_for_requests_in_flight(self):
        out = []
        t = self.slow_call("https://a.test", 1.0, out)
        self.api.drop()
        t.join()
        self.assertEqual(out, [{"ok": ["https://a.test", "slow"]}], "drop() killed a process during its request")
        self.assertEqual(self.api.procs, {})
        self.assertEqual(self.api.dropped, 1)
        # the next call starts the site's process again
        self.assertEqual(self.api.call("https://a.test", "https://a.test", {"op": "cookie"}), {"ok": ["https://a.test", "cookie"]})
        self.assertEqual(self.api.started, 2)

    def test_process_start_out_of_descriptors(self):
        """B365: an API process that cannot start (EMFILE) fails that call, keeps neither its log's
        descriptor nor a record of the site, and the next call starts the process."""
        names = type(self.api)._call.__globals__
        real = names["subprocess"]

        class NoDescriptors:
            PIPE = real.PIPE

            @staticmethod
            def Popen(*args, **kwargs):
                raise OSError(errno.EMFILE, "Too many open files")

        names["subprocess"] = NoDescriptors
        try:
            before = len(os.listdir("/proc/self/fd"))
            with self.assertRaises(OSError):
                self.api.call("https://a.test", "https://a.test", {"op": "cookie"})
            self.assertEqual(len(os.listdir("/proc/self/fd")), before)
        finally:
            names["subprocess"] = real
        self.assertEqual((self.api.procs, self.api.sites, self.api.started), ({}, [], 0))
        self.assertEqual(self.api.call("https://a.test", "https://a.test", {"op": "cookie"}), {"ok": ["https://a.test", "cookie"]})
        self.assertEqual(self.api.started, 1)


class RuntimeClose(unittest.TestCase):
    def test_dead_child_with_unread_input(self):
        """A frame runtime that died with a reply still buffered for it: closing its stdin raises
        BrokenPipeError, and its stdout pipe and request log must be closed all the same."""
        with tempfile.TemporaryDirectory(prefix="mrt-runtime-close-") as tmp:
            Runtime = load_class("Runtime", "/nonexistent", tmp)
            proc = subprocess.Popen([sys.executable, "-I", "-c", "pass"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=-1)
            proc.wait()
            proc.stdin.write("x" * 100000)  # (buffered: the pipe's reader is gone)
            fetches = open(Path(tmp) / "requests.jsonl", "w")
            rt = Runtime(proc, 1, "https://a.test", fetches, None)
            rt.close()
            self.assertTrue(proc.stdout.closed)
            self.assertTrue(fetches.closed)


if __name__ == "__main__":
    unittest.main()
