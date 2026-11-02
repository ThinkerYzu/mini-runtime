// The runtime-control helper (bench/runtime_control.py): page.evaluate's in-page half.
//
// The driver injects this before the page's own scripts in every runtime process of a control-mode
// service (MRT_EVAL_BEFORE), so each document, and each child-frame runtime's document, has its own
// copy, whose tables die with that document. It defines one global, `__mrtControl`, which the
// driver's control records (bridge.js runControl) call:
//
//   start(request)       compile `request.script` (a function expression), call it once as
//                        fn(args, context) and answer with an envelope string
//   poll(id)             the envelope of a pending evaluation, once it has settled
//   cancel(id, reason)   end a pending evaluation: abort its signal, run its cleanups, forget it
//   stats()              what the tables hold, for the checks
//
// An envelope is a JSON string the driver parses: {"s":"done","k":"value","v":...},
// {"s":"done","k":"undefined"}, {"s":"pending"}, {"s":"cancelled",...} or
// {"s":"error","code","phase","message"}. The value is encoded here, strictly and within bounds,
// with built-ins captured before the page's scripts ran, so a page that replaces JSON, Array or
// Promise does not change what is sent. This is the page's realm, not an isolated world: a page can
// still disturb the helper (a proxy's traps run during encoding, for one); the driver's deadline and
// termination bound that.
(function (global) {
  "use strict";
  if (Reflect.getOwnPropertyDescriptor(global, "__mrtControl")) return;

  // ---- built-ins, captured now ----
  const apply = Reflect.apply, ownKeys = Reflect.ownKeys, getDescriptor = Reflect.getOwnPropertyDescriptor;
  const getPrototype = Reflect.getPrototypeOf, defineProperty = Reflect.defineProperty;
  const create = Object.create, freeze = Object.freeze, is = Object.is, hasOwn = Object.hasOwn;
  const splice = Array.prototype.splice;
  const ObjectPrototype = Object.prototype, ArrayPrototype = Array.prototype, isArray = Array.isArray;
  const isFiniteNumber = Number.isFinite, isSafeInteger = Number.isSafeInteger;
  const stringify = JSON.stringify, parse = JSON.parse;
  const toStr = String, slice = String.prototype.slice, replace = String.prototype.replace;
  const FunctionCtor = global.Function;
  const PromiseCtor = Promise, promiseResolve = Promise.resolve, promiseThen = Promise.prototype.then;
  const AbortControllerCtor = typeof global.AbortController === "function" ? global.AbortController : null;
  const abort = AbortControllerCtor && AbortControllerCtor.prototype.abort;
  const signalOf = AbortControllerCtor && getDescriptor(AbortControllerCtor.prototype, "signal")?.get;
  const nodeGetter = name => {
    for (let p = typeof global.Node === "function" ? global.Node.prototype : null; p; p = getPrototype(p)) {
      const d = getDescriptor(p, name);
      if (d && d.get) return d.get;
    }
    return function () { return this[name]; };
  };
  const nodeConnected = nodeGetter("isConnected"), nodeDocument = nodeGetter("ownerDocument");
  const NodeCtor = typeof global.Node === "function" ? global.Node : null;
  // (one document per runtime process: a navigation starts a new process, and a new copy of this)
  const ownDocument = global.document;
  const mrt = global.__mrt;
  const exemptNextEval = mrt && mrt.trustedTypes && mrt.trustedTypes.exemptNextEval;
  const exempt = () => { if (exemptNextEval) apply(exemptNextEval, mrt.trustedTypes, []); };

  // ---- bounds (the driver sends its own; these are the most it may ask for) ----
  const MAX_BYTES = 1 << 20, MAX_DEPTH = 64;
  const MAX_REFS = 1024;          // node references per document; the oldest is dropped first
  const MAX_CLEANUPS = 64;        // cleanup handlers per evaluation
  const MAX_PENDING = 64;         // evaluations awaiting settlement (the driver allows fewer)

  // ---- tables (null prototype: the page's Object.prototype cannot reach them) ----
  const pending = create(null);   // operation id -> {settled, envelope, cleanups, controller, cancelled}
  let pendingCount = 0;
  const refs = create(null);      // reference -> node; strong (see refFor)
  const refOrder = [];            // references, oldest first
  let refHead = 0, refCount = 0, refNext = 0;
  const counts = { started: 0, settled: 0, cancelled: 0, cleanups: 0, cleanupErrors: 0, refsEvicted: 0 };

  class Refusal {
    constructor(code, message) { this.code = code; this.message = message; }
  }

  // ---- the strict encoder ----

  // `value` as JSON text: null, booleans, strings, finite numbers (-0 as 0), dense arrays and plain
  // data objects (own enumerable string-keyed data properties), nested at most `maxDepth` deep and at
  // most `maxBytes` characters long. Anything else is refused, never dropped or coerced: undefined
  // below the root, functions, symbols, BigInt, cycles, accessors, sparse arrays, extra array
  // properties, and objects whose prototype is not Object.prototype or null (nodes, Date, Map...).
  // Only property descriptors are read, so no getter or toJSON runs; a proxy's traps do run.
  function encode(value, maxBytes, maxDepth) {
    const parts = [];
    const stack = [];
    let size = 0;
    const emit = text => {
      size += text.length;
      if (size > maxBytes) throw new Refusal("result_too_large", "the result is larger than " + maxBytes + " characters");
      parts[parts.length] = text;
    };
    const where = path => path === "" ? "the result" : "result" + path;
    const walk = (v, path, depth) => {
      switch (typeof v) {
        case "string": emit(stringify(v)); return;
        case "boolean": emit(v ? "true" : "false"); return;
        case "number":
          if (!isFiniteNumber(v)) throw new Refusal("unsupported_value", where(path) + " is " + toStr(v) + ", which JSON cannot hold");
          emit(is(v, -0) ? "0" : stringify(v));
          return;
        case "undefined": throw new Refusal("unsupported_value", where(path) + " is undefined");
        case "function": throw new Refusal("unsupported_value", where(path) + " is a function");
        case "symbol": throw new Refusal("unsupported_value", where(path) + " is a symbol");
        case "bigint": throw new Refusal("unsupported_value", where(path) + " is a BigInt");
      }
      if (v === null) { emit("null"); return; }
      if (typeof v !== "object") throw new Refusal("unsupported_value", where(path) + " is a " + typeof v);
      if (depth >= maxDepth) throw new Refusal("result_too_large", where(path) + " is nested deeper than " + maxDepth);
      for (let i = 0; i < stack.length; i++) {
        if (stack[i] === v) throw new Refusal("unsupported_value", where(path) + " is a cycle");
      }
      const proto = getPrototype(v);
      const keys = ownKeys(v);
      stack[stack.length] = v;
      if (isArray(v)) {
        if (proto !== ArrayPrototype) throw new Refusal("unsupported_value", where(path) + " is an array of another class");
        const lengthDesc = getDescriptor(v, "length");
        const length = lengthDesc && hasOwn(lengthDesc, "value") ? lengthDesc.value : -1;
        if (!isSafeInteger(length) || length < 0 || keys.length !== length + 1)
          throw new Refusal("unsupported_value", where(path) + " is a sparse array or has properties other than its elements");
        emit("[");
        for (let i = 0; i < length; i++) {
          const d = getDescriptor(v, toStr(i));
          if (!d) throw new Refusal("unsupported_value", where(path + "[" + i + "]") + " is a hole");
          if (!hasOwn(d, "value")) throw new Refusal("unsupported_value", where(path + "[" + i + "]") + " is an accessor");
          if (i) emit(",");
          walk(d.value, path + "[" + i + "]", depth + 1);
        }
        emit("]");
      } else {
        if (proto !== ObjectPrototype && proto !== null) {
          let kind = "";
          try { kind = " (" + apply(ObjectPrototype.toString, v, []) + ")"; } catch (_) {}
          throw new Refusal("unsupported_value", where(path) + " is not a plain object" + kind + "; convert it to JSON data first");
        }
        emit("{");
        let first = true;
        for (let i = 0; i < keys.length; i++) {
          const key = keys[i];
          const d = getDescriptor(v, key);
          if (!d || !d.enumerable) continue;
          if (typeof key === "symbol") throw new Refusal("unsupported_value", where(path) + " has an enumerable symbol key");
          const sub = path + "." + key;
          if (!hasOwn(d, "value")) throw new Refusal("unsupported_value", where(sub) + " is an accessor");
          if (!first) emit(",");
          first = false;
          emit(stringify(key));
          emit(":");
          walk(d.value, sub, depth + 1);
        }
        emit("}");
      }
      stack.length--;
    };
    walk(value, "", 0);
    let out = "";
    for (let i = 0; i < parts.length; i++) out += parts[i];
    return out;
  }

  // ---- envelopes ----

  const errorEnvelope = (code, phase, message) =>
    '{"s":"error","code":' + stringify(code) + ',"phase":' + stringify(phase) + ',"message":' + stringify(apply(slice, toStr(message), [0, 4096])) + "}";

  // A thrown value's description, without trusting it: "Name: message" for an error object.
  function describe(e) {
    try {
      if (e !== null && (typeof e === "object" || typeof e === "function")) {
        const name = e.name, message = e.message;
        if (typeof message === "string") return (typeof name === "string" ? name + ": " : "") + message;
      }
      return toStr(e);
    } catch (_) {
      return "an exception that cannot be described";
    }
  }

  // The settled value's envelope; the encoder's refusal or a trap's throw is an error envelope.
  function valueEnvelope(value, request) {
    if (value === undefined) return '{"s":"done","k":"undefined"}';
    try {
      return '{"s":"done","k":"value","v":' + encode(value, request.maxBytes, request.maxDepth) + "}";
    } catch (e) {
      if (e instanceof Refusal) return errorEnvelope(e.code, "result", e.message);
      return errorEnvelope("unsupported_value", "result", "reading the result threw: " + describe(e));
    }
  }

  // ---- node references ----

  // A reference for `node`, a node of this document. The table holds nodes strongly: a WeakRef to
  // a reflector nothing else holds is cleared by a GC while its node lives on (the runtime's
  // wrapper cache is weak and does not preserve WeakRef targets), and nodes are never freed (GAPS
  // B10), so at most MAX_REFS reflectors per document is the whole cost. The oldest goes first.
  function refFor(node) {
    if (!NodeCtor || !(node instanceof NodeCtor) || apply(nodeDocument, node, []) !== ownDocument)
      throw new TypeError("context.ref: not a node of this document");
    for (let i = refHead; i < refOrder.length; i++) {
      const r = refOrder[i];
      if (r !== undefined && refs[r] === node) return r;
    }
    const ref = "n-" + toStr(++refNext);
    refs[ref] = node;
    refOrder[refOrder.length] = ref;
    refCount++;
    while (refCount > MAX_REFS) {
      const old = refOrder[refHead];
      refOrder[refHead++] = undefined;
      if (old !== undefined && old in refs) { delete refs[old]; refCount--; counts.refsEvicted++; }
    }
    if (refHead > 4096) { apply(splice, refOrder, [0, refHead]); refHead = 0; }
    return ref;
  }

  // The node of `ref`; a dropped, unknown or disconnected one throws a stale_node error.
  function nodeFor(ref) {
    const node = typeof ref === "string" ? refs[ref] : undefined;
    if (node === undefined) throw makeError("stale_node", "no such node reference (unknown, dropped or of another document)");
    if (!apply(nodeConnected, node, [])) throw makeError("stale_node", "the referenced node is not in the document");
    return node;
  }

  function makeError(code, message) {
    const e = new Error(message);
    e.name = "ControlError";
    e.code = code;
    return e;
  }

  // ---- evaluations ----

  function runCleanups(entry) {
    const list = entry.cleanups;
    entry.cleanups = null;
    if (!list) return 0;
    for (let i = 0; i < list.length; i++) {
      counts.cleanups++;
      try { apply(list[i], undefined, []); } catch (_) { counts.cleanupErrors++; }
    }
    return list.length;
  }

  function settle(id, entry, envelope) {
    if (entry.settled || pending[id] !== entry) return;
    entry.settled = true;
    counts.settled++;
    runCleanups(entry);
    entry.envelope = envelope;
  }

  function makeContext(id, operation, entry) {
    const context = create(null);
    defineProperty(context, "operation_id", { value: operation, enumerable: true });
    defineProperty(context, "ref", { value: node => refFor(node), enumerable: true });
    defineProperty(context, "node", { value: ref => nodeFor(ref), enumerable: true });
    defineProperty(context, "onCleanup", {
      enumerable: true,
      value: fn => {
        if (typeof fn !== "function") throw new TypeError("context.onCleanup: not a function");
        if (!entry.cleanups) throw makeError("cancelled", "the evaluation has ended");
        if (entry.cleanups.length >= MAX_CLEANUPS) throw new RangeError("context.onCleanup: more than " + MAX_CLEANUPS + " handlers");
        entry.cleanups[entry.cleanups.length] = fn;
      },
    });
    defineProperty(context, "cancelled", { get: () => entry.cancelled, enumerable: true });
    if (entry.controller) defineProperty(context, "signal", { value: apply(signalOf, entry.controller, []), enumerable: true });
    return freeze(context);
  }

  // Run one evaluation. `request`: {id (the helper's key), operation (the caller's operation_id),
  // script, args (JSON text), name (for the source URL), maxBytes, maxDepth}.
  function start(request) {
    const id = request.id;
    if (typeof id !== "string" || typeof request.script !== "string" || typeof request.args !== "string")
      return errorEnvelope("invalid_request", "admission", "malformed start request");
    if (id in pending) return errorEnvelope("invalid_request", "admission", "the evaluation is already running");
    if (pendingCount >= MAX_PENDING) return errorEnvelope("queue_full", "admission", "too many evaluations are awaiting");
    request.maxBytes = isSafeInteger(request.maxBytes) && request.maxBytes > 0 && request.maxBytes <= MAX_BYTES ? request.maxBytes : MAX_BYTES;
    request.maxDepth = isSafeInteger(request.maxDepth) && request.maxDepth > 0 && request.maxDepth <= MAX_DEPTH ? request.maxDepth : MAX_DEPTH;
    counts.started++;
    let args;
    try { args = parse(request.args); } catch (e) { return errorEnvelope("invalid_request", "admission", "args are not JSON"); }
    let fn;
    try {
      const name = apply(replace, toStr(request.name || "evaluate"), [/[^A-Za-z0-9._-]/g, "_"]);
      exempt();
      fn = apply(FunctionCtor, undefined, ["return (\n" + request.script + "\n);\n//# sourceURL=mcp-evaluate/" + name])();
    } catch (e) {
      return errorEnvelope("script_error", "compile", describe(e));
    }
    if (typeof fn !== "function") return errorEnvelope("script_error", "compile", "the script is not a function expression");
    const entry = { settled: false, envelope: null, cleanups: [], controller: null, cancelled: false };
    if (AbortControllerCtor) {
      try { entry.controller = new AbortControllerCtor(); } catch (_) {}
    }
    pending[id] = entry;
    pendingCount++;
    let value;
    try {
      value = apply(fn, undefined, [args, makeContext(id, typeof request.operation === "string" ? request.operation : id, entry)]);
    } catch (e) {
      settle(id, entry, errorEnvelope(e && e.code === "stale_node" ? "stale_node" : "script_error", "execution", describe(e)));
      return take(id);
    }
    let thenable = false;
    try {
      thenable = value !== null && (typeof value === "object" || typeof value === "function") && typeof value.then === "function";
    } catch (e) {
      settle(id, entry, errorEnvelope("script_error", "execution", "reading the result's then threw: " + describe(e)));
      return take(id);
    }
    if (!thenable) {
      settle(id, entry, valueEnvelope(value, request));
      return take(id);
    }
    // a Promise or thenable: awaited while the page's event loop goes on; polled until it settles
    try {
      const promise = apply(promiseResolve, PromiseCtor, [value]);
      apply(promiseThen, promise, [
        v => settle(id, entry, valueEnvelope(v, request)),
        e => settle(id, entry, errorEnvelope(e && e.code === "stale_node" ? "stale_node" : "script_error", "execution", "rejected: " + describe(e))),
      ]);
    } catch (e) {
      settle(id, entry, errorEnvelope("script_error", "execution", describe(e)));
      return take(id);
    }
    return '{"s":"pending"}';
  }

  // A settled evaluation's envelope (and it is forgotten), or pending.
  function take(id) {
    const entry = pending[id];
    if (!entry) return errorEnvelope("execution_unknown", "result", "no such evaluation in this document");
    if (!entry.settled) return '{"s":"pending"}';
    delete pending[id];
    pendingCount--;
    return entry.envelope;
  }

  function cancel(id, reason) {
    const entry = pending[id];
    if (!entry) return '{"s":"cancelled","known":false,"cleanups":0}';
    delete pending[id];
    pendingCount--;
    entry.cancelled = true;
    counts.cancelled++;
    if (entry.controller) {
      try { apply(abort, entry.controller, [toStr(reason || "cancelled")]); } catch (_) {}
    }
    const ran = entry.settled ? 0 : runCleanups(entry);
    entry.settled = true;
    entry.envelope = null;
    return '{"s":"cancelled","known":true,"cleanups":' + ran + "}";
  }

  function stats() {
    return stringify({ pending: pendingCount, refs: refCount, refsEvicted: counts.refsEvicted, started: counts.started,
                       settled: counts.settled, cancelled: counts.cancelled, cleanups: counts.cleanups,
                       cleanupErrors: counts.cleanupErrors });
  }

  const api = create(null);
  api.start = start;
  api.poll = take;
  api.cancel = cancel;
  api.stats = stats;
  defineProperty(global, "__mrtControl", { value: freeze(api), writable: false, enumerable: false, configurable: false });
})(globalThis);
