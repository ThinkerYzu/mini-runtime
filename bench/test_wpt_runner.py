"""Checks of the WPT runner (bench/wpt_run.py with wptserve, task df66f). Build realsite and mrt-api first:

    python3 -S bench/test_wpt_runner.py

Each check is a runner defect fixed in task df66f, with the upstream file that shows it: the test
list follows WPT's manifest rules, wptserve runs the Python handlers and pipes, the worker variants
run, and the second origin's frames load.
"""
import os
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
os.environ.setdefault("WPT_TIMEOUT", "40")
import wpt_run  # noqa: E402


def passed(entry):
    return {s["name"] for s in entry["subtests"] if s["status"] == "PASS"}


class WptRunner(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = Path(tempfile.mkdtemp(prefix="mrt-wpt-check-"))
        wpt_run.write_environment(cls.work)
        cls.server, cls.port = wpt_run.start_server(cls.work)

    @classmethod
    def tearDownClass(cls):
        wpt_run.stop_server(cls.server)

    def run_test(self, url):
        return wpt_run.run_one(url, self.port, self.work)

    def test_list_follows_the_manifest(self):
        """Worker variants are listed, and a file whose name has '-ref' in a word is not taken for
        a reference file (the old list dropped Node-append-meta-referrer-and-script-from-fragment)."""
        tests = wpt_run.test_files(["dom/abort", "dom/events/event-global.worker.js",
                                    "dom/nodes/insertion-removing-steps"])
        self.assertIn("/dom/abort/AbortSignal.any.worker.html", tests)
        self.assertIn("/dom/events/event-global.worker.html", tests)
        self.assertIn("/dom/nodes/insertion-removing-steps/Node-append-meta-referrer-and-script-from-fragment.html", tests)

    def test_python_handler(self):
        """/common/redirect.py (wptserve's Python handler) redirects, so document.URL is the target."""
        r = self.run_test("/dom/nodes/Document-URL.html")
        self.assertEqual((r["status"], len(passed(r))), ("OK", 1), r)

    def test_python_handler_headers(self):
        """support/contenttype_setter.py answers with the Content-Type it is asked for."""
        r = self.run_test("/dom/nodes/Document-contentType/contentType/contenttype_mimeheader_01.html")
        self.assertEqual((r["status"], len(passed(r))), ("OK", 1), r)

    def test_dedicated_worker_variant(self):
        r = self.run_test("/dom/abort/AbortSignal.any.worker.html")
        self.assertEqual((r["status"], len(passed(r))), ("OK", 2), r)

    def test_second_origin_frames(self):
        """get-host-info's cross-origin frames (www1, the second port) load and run."""
        r = self.run_test("/dom/nodes/moveBefore/iframe-document-preserve.window.html")
        self.assertEqual(r["status"], "OK", r)
        cross = {n for n in (s["name"] for s in r["subtests"]) if "cross-origin" in n}
        self.assertEqual(len(cross), 4, r)
        self.assertLessEqual(cross, passed(r), r)


if __name__ == "__main__":
    unittest.main()
