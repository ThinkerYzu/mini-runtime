"""Compare two wpt_run.py result files subtest by subtest (A27 native bindings, every stage's gate).

usage: python3 -S bench/native-bindings/compare_wpt.py BEFORE.json[.gz] AFTER.json[.gz]
Prints the files' harness counts, every subtest (and harness status) that passed before and does not
now, every one gained, and every other status change; exits 1 when anything was lost. Totals alone
are not a comparison: a stage may not lose a subtest, inside or outside the acceptance set.
"""
import gzip
import json
import sys


def load(path):
    opener = gzip.open if path.endswith(".gz") else open
    with opener(path, "rt") as f:
        d = json.load(f)
    status = {}
    for t in d["results"]:
        status[(t["test"], None)] = t["status"]
        for s in t["subtests"]:
            status[(t["test"], s["name"])] = s["status"]
    return d.get("run_info", {}), status


def ok(s):
    return s in ("PASS", "OK")


def main():
    (ia, a), (ib, b) = load(sys.argv[1]), load(sys.argv[2])
    for name, info, st in ((sys.argv[1], ia, a), (sys.argv[2], ib, b)):
        files = sum(1 for k in st if k[1] is None)
        subs = [v for k, v in st.items() if k[1] is not None]
        print(f"{name}: revision {info.get('revision')}, hibernate {info.get('hibernate_wake', False)}: "
              f"{files} files, {sum(1 for k, v in st.items() if k[1] is None and v == 'OK')} harness OK, "
              f"{sum(1 for v in subs if v == 'PASS')} of {len(subs)} subtests pass")
    lost = sorted((k for k in a if ok(a[k]) and not ok(b.get(k))), key=str)
    gained = sorted((k for k in b if ok(b[k]) and not ok(a.get(k))), key=str)
    other = sorted((k for k in set(a) | set(b) if a.get(k) != b.get(k) and k not in lost and k not in gained), key=str)
    for label, keys in (("lost", lost), ("gained", gained), ("other status change", other)):
        print(f"{label}: {len(keys)}")
        for k in keys[:200]:
            print(f"  {k[0]} :: {k[1] or '(harness)'}: {a.get(k)} -> {b.get(k)}")
    sys.exit(1 if lost else 0)


if __name__ == "__main__":
    main()
