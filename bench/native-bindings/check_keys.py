"""Compare two key-order dumps (ledger.py's key-order.json): the gate's "key order unchanged" check.

usage: python3 -S bench/native-bindings/check_keys.py BASELINE/key-order.json NEW/key-order.json [NAME ...]
Compares, for the window, the frame window and the worker, the global's own keys before and after
everything is made, and each interface's statics and prototype keys and each object's own keys, in
order. With NAMEs, only those interfaces and objects (the ones a stage touches) and the globals.
Exits 1 on any difference.
"""
import json
import sys


def main():
    a, b = (json.load(open(p)) for p in sys.argv[1:3])
    only = set(sys.argv[3:])
    bad = 0
    for where in sorted(set(a) | set(b)):
        A, B = a.get(where, {}), b.get(where, {})
        for phase in ("before", "after"):
            ka, kb = A.get("global", {}).get(phase), B.get("global", {}).get(phase)
            if ka != kb:
                bad += 1
                print(f"{where} global keys ({phase}) differ: only before {[k for k in ka or [] if k not in (kb or [])][:10]}, "
                      f"only now {[k for k in kb or [] if k not in (ka or [])][:10]}")
        for kind in ("ifaces", "objects"):
            for name in sorted(set(A.get(kind, {})) | set(B.get(kind, {}))):
                if only and name.split("#")[0] not in only:
                    continue
                if A.get(kind, {}).get(name) != B.get(kind, {}).get(name):
                    bad += 1
                    print(f"{where} {kind[:-1]} {name}: {A.get(kind, {}).get(name)} -> {B.get(kind, {}).get(name)}")
    print(f"{bad} difference(s)")
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
