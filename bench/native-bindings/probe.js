// The binding surface of a window, a frame window and a dedicated worker, for the native-binding
// migration ledger (A27 stage 1, task acbdb). Loaded by pages/probe-*.html; needs a runtime started
// with MRT_BINDINGS_PROBE=1, which gives each global __mrtBindingProbe (mrt_js.cpp). Every record is
// one console line "NBPROBE <label> <json>"; ledger.py reads them from the run's console log.
//
// A record is one of:
//   {t:"keys", where, keys}        a global's own keys, in order, before and after everything is made
//   {t:"global", name, d}          one own member of the global, with its descriptor summary
//   {t:"iface", name, parent, ctor, statics, proto}   an interface object and its prototype
//   {t:"object", name, parent, own}                   a namespace, an instance or an unnamed prototype
//   {t:"done", where, counts}
// A member summary is [key, kind, attrs, impl...]: kind "data"/"method"/"accessor", attrs the letters
// of writable/enumerable/configurable that are set, impl the __mrtBindingProbe kind of the value, or
// of the getter and the setter, with the function's name and length.
(function (root) {
  "use strict";
  // ECMAScript's and SpiderMonkey's own globals (the shell's newGlobal), which are not bindings
  const ENGINE = new Set(("Array Boolean JSON Date Math Number String RegExp InternalError AggregateError EvalError " +
    "RangeError ReferenceError SuppressedError SyntaxError TypeError URIError ArrayBuffer Int8Array Uint8Array " +
    "Int16Array Uint16Array Int32Array Uint32Array Float32Array Float64Array Uint8ClampedArray BigInt64Array " +
    "BigUint64Array Float16Array BigInt Proxy WeakMap Map Set DataView Symbol SharedArrayBuffer Intl WeakSet Atomics " +
    "Promise WebAssembly FinalizationRegistry WeakRef Iterator DisposableStack AsyncDisposableStack Temporal NaN " +
    "Infinity Function Object Reflect Error globalThis undefined eval isFinite isNaN parseFloat parseInt decodeURI " +
    "decodeURIComponent encodeURI encodeURIComponent escape unescape uneval").split(" "));
  const PROBE = "__mrtBindingProbe";
  const SELF = new Set([PROBE, "nbProbe"]);

  function keyName(k) {
    return typeof k === "symbol" ? "@@" + String(k.description).replace(/^Symbol\./, "") : k;
  }

  function probe(g) {
    const p = g[PROBE] || root[PROBE];
    return (f) => (typeof f === "function" ? p(f) : "");
  }

  function fnInfo(kindOf, f) {
    if (typeof f !== "function") return null;
    let name, length;
    try { name = Object.getOwnPropertyDescriptor(f, "name")?.value; } catch (e) { name = "?"; }
    try { length = Object.getOwnPropertyDescriptor(f, "length")?.value; } catch (e) { length = -1; }
    return [kindOf(f), name, length];
  }

  function member(kindOf, o, k) {
    const d = Object.getOwnPropertyDescriptor(o, k);
    const attrs = (d.writable ? "w" : "") + (d.enumerable ? "e" : "") + (d.configurable ? "c" : "");
    if ("value" in d) {
      if (typeof d.value === "function") return [keyName(k), "method", attrs, fnInfo(kindOf, d.value)];
      const v = d.value;
      const shown = v === null || ["number", "string", "boolean", "undefined"].includes(typeof v) ? v : typeof v;
      return [keyName(k), "data", attrs, shown];
    }
    return [keyName(k), "accessor", attrs, fnInfo(kindOf, d.get), fnInfo(kindOf, d.set)];
  }

  function own(kindOf, o) {
    return Reflect.ownKeys(o).map((k) => member(kindOf, o, k));
  }

  function protoName(o) {
    if (o === null) return null;
    const c = Object.getOwnPropertyDescriptor(o, "constructor");
    const tag = Object.getOwnPropertyDescriptor(o, Symbol.toStringTag);
    if (c && typeof c.value === "function") return c.value.name;
    if (tag && typeof tag.value === "string") return "[" + tag.value + "]";
    return "?";
  }

  // Everything one global exposes. `emit(record)` takes each record.
  function run(g, where, emit) {
    const kindOf = probe(g);
    const counts = { globals: 0, interfaces: 0, objects: 0, members: 0 };
    // the global's own %Function.prototype%: a frame's is not the page's
    const FP = Object.getPrototypeOf(g.Object);
    const keysBefore = Reflect.ownKeys(g).filter((k) => !SELF.has(k)).map(keyName);
    emit({ t: "keys", where, phase: "before", keys: keysBefore });
    const names = Reflect.ownKeys(g).filter((k) => typeof k === "string" && !SELF.has(k) && !ENGINE.has(k));
    const seen = new Set();
    // the global's own members, as they are before anything is touched (lazy globals are accessors)
    for (const n of names) {
      emit({ t: "global", where, name: n, d: member(kindOf, g, n) });
      counts.globals++;
    }
    const dumpIface = (name, I) => {
      if (seen.has(I)) return;
      seen.add(I);
      const P = I.prototype;
      const parent = Object.getPrototypeOf(I);
      const rec = {
        t: "iface", where, name,
        parent: parent === FP ? null : parent && parent.name,
        ctor: fnInfo(kindOf, I),
        statics: own(kindOf, I).filter((m) => m[0] !== "prototype"),
        proto: P && typeof P === "object" ? own(kindOf, P) : null,
        protoParent: P && typeof P === "object" ? protoName(Object.getPrototypeOf(P)) : null,
      };
      counts.interfaces++;
      counts.members += rec.statics.length + (rec.proto ? rec.proto.length : 0);
      emit(rec);
      if (parent && parent !== FP && typeof parent === "function") dumpIface(parent.name, parent);
    };
    const dumpObject = (name, o) => {
      if (o === null || (typeof o !== "object" && typeof o !== "function") || seen.has(o)) return;
      seen.add(o);
      const rec = { t: "object", where, name, parent: protoName(Object.getPrototypeOf(o)), own: own(kindOf, o) };
      counts.objects++;
      counts.members += rec.own.length;
      emit(rec);
    };
    for (const n of names) {
      let v;
      try { v = g[n]; } catch (e) { emit({ t: "error", where, name: n, error: String(e) }); continue; }
      if (typeof v === "function" && /^[A-Z]/.test(n) && Object.getOwnPropertyDescriptor(v, "prototype")) dumpIface(n, v);
      else if (typeof v === "object" && v !== null && /^[A-Z]|^console$/.test(n)) dumpObject(n, v);
    }
    // instances with own members ([LegacyUnforgeable], the window's properties object), and the
    // global's prototype chain
    dumpObject("[global]", g);
    for (let o = Object.getPrototypeOf(g); o; o = Object.getPrototypeOf(o)) dumpObject("[global proto " + protoName(o) + "]", o);
    for (const n of ["document", "location", "navigator", "history", "screen", "performance", "localStorage",
      "sessionStorage", "visualViewport", "customElements", "crypto", "caches", "indexedDB", "speechSynthesis"]) {
      let v;
      try { v = g[n]; } catch (e) { continue; }
      if (v && typeof v === "object") dumpObject("[" + n + "]", v);
    }
    if (g.document) {
      try {
        dumpObject("[document.documentElement]", g.document.documentElement);
        dumpObject("[document.body]", g.document.body);
        dumpObject("[document.implementation]", g.document.implementation);
      } catch (e) {
        emit({ t: "error", where, name: "document instances", error: String(e) });
      }
    }
    emit({ t: "keys", where, phase: "after", keys: Reflect.ownKeys(g).filter((k) => !SELF.has(k)).map(keyName) });
    emit({ t: "done", where, counts });
  }

  root.nbProbe = run;
})(globalThis);
