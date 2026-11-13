// The part of the DOM bindings written in JS, run once before the page's scripts: events, timers,
// `element.style`, `classList` and a few helpers. Firefox implements these in C++ (EventTarget and
// EventListenerManager, nsGlobalWindowInner's timeouts, nsDOMCSSAttributeDeclaration); here they hold
// JS values (listeners, callbacks), so keeping them in JS needs no native roots. What they allocate
// is part of the page's JS heap. See DESIGN "Stage 3: JS".
"use strict";
(function (global) {
  // The interface objects this file uses that the C++ layer's made, as they were when it loaded: a page may
  // delete or replace the window's properties (dom/interface-objects.html deletes them all), and
  // Firefox's DOM, in C++, still works (undefined in a worker, which has none of them).
  const { EventTarget, Node, Document, DocumentFragment, ProcessingInstruction, DocumentType, Element, CharacterData, Text, Comment } = global;
  // The built-ins' static functions as the window had them when this file loaded (GAPS B259). Code
  // that runs after the page's scripts calls these, not a replacement the page put in Array.isArray
  // or Object.assign: Firefox's DOM, in C++, never sees such replacements. New code here uses these
  // names too. Still the page's: prototype methods (a.map, s.split), iteration and the global
  // constructors themselves (GAPS B261).
  const objectAssign = Object.assign, objectCreate = Object.create, objectDefineProperty = Object.defineProperty,
    objectEntries = Object.entries,
    objectGetOwnPropertyDescriptor = Object.getOwnPropertyDescriptor, objectGetOwnPropertyNames = Object.getOwnPropertyNames,
    objectGetOwnPropertyDescriptors = Object.getOwnPropertyDescriptors, objectIs = Object.is,
    objectGetPrototypeOf = Object.getPrototypeOf, objectSetPrototypeOf = Object.setPrototypeOf;
  const arrayFrom = Array.from.bind(Array), arrayIsArray = Array.isArray;
  const numberIsNaN = Number.isNaN;
  const stringFromCharCode = String.fromCharCode, stringFromCodePoint = String.fromCodePoint;
  const promiseReject = Promise.reject.bind(Promise), promiseResolve = Promise.resolve.bind(Promise);
  const reflectApply = Reflect.apply, reflectDefineProperty = Reflect.defineProperty,
    reflectDeleteProperty = Reflect.deleteProperty, reflectGet = Reflect.get,
    reflectGetOwnPropertyDescriptor = Reflect.getOwnPropertyDescriptor, reflectHas = Reflect.has,
    reflectOwnKeys = Reflect.ownKeys, reflectSet = Reflect.set;
  const jsonParse = JSON.parse;
  const mathAbs = Math.abs, mathCos = Math.cos, mathFloor = Math.floor, mathFround = Math.fround,
    mathMax = Math.max, mathMin = Math.min, mathRound = Math.round, mathSin = Math.sin;
  // Object.defineProperty with a copy of the descriptor's own fields in a null-prototype object, so
  // a descriptor made after the page's scripts does not inherit a get, set or value the page put on
  // Object.prototype (GAPS B256, B259; bridge.js has the same function).
  const descOwn = Function.prototype.call.bind(Object.prototype.hasOwnProperty);
  const DESCRIPTOR_FIELDS = ["value", "writable", "get", "set", "enumerable", "configurable"];
  function defineOwn(obj, key, desc) {
    const copy = { __proto__: null };
    for (let i = 0; i < DESCRIPTOR_FIELDS.length; i++) {
      const field = DESCRIPTOR_FIELDS[i];
      if (desc !== null && typeof desc === "object" && descOwn(desc, field)) copy[field] = desc[field];
    }
    return objectDefineProperty(obj, key, desc !== null && typeof desc === "object" ? copy : desc);
  }
  const define = (obj, name, value) =>
    defineOwn(obj, name, { value, writable: true, configurable: true, enumerable: false });

  // What every window of the runtime shares (DESIGN, "Same-origin frames: the build plan", S3): the
  // state Gecko keeps on a node rather than in a window (listeners, an element's style declaration
  // and token lists, a script's started flag) and the event loop (the clock and the timers). The
  // page's window makes it; a frame's window gets it as __mrtShared (the C++ layer's CreateFrameWindow).
  const shared = global.__mrtShared || {};
  // A dedicated worker's global (DESIGN, "Workers: the build plan"): the C++ layer's worker scope
  // defines __mrtWorkerScope. What is [Exposed=Window] only is not defined there; the statements that
  // define it are guarded by `if (!isWorker)`.
  const isWorker = typeof __mrtWorkerScope === "object";
  const share = (name, make) => (Object.prototype.hasOwnProperty.call(shared, name) ? shared[name] : (shared[name] = make()));

  // ---- receiver checks (Web IDL #dfn-create-operation-function and #dfn-attribute-getter, GAPS B147) ----
  //
  // A member Firefox writes in C++ first checks that `this` implements its interface, by the object's
  // C++ class, so Object.create(prototype) or {} fails with a TypeError and a changed [[Prototype]]
  // does not matter. Here the members written in JS get that check from guardInterface (below), which
  // wraps each one; the C++ layer's own members check in C++ (ThisNode). What an object implements:
  //   - a node, a window, a worker's global or a new EventTarget(): the C++ layer knows
  //     (__mrtImplements, its reflector's interface and the ones above it);
  //   - an event: its record's interfaces (eventStates, below);
  //   - an object the JS layer makes (a URL, an XMLHttpRequest, an Attr ...): `brands` holds the
  //     prototype it had when its constructor or factory registered it with brand(), whose chain names
  //     its interfaces (`interfaceOfPrototype`: each guarded interface's prototype, by name, so a
  //     frame's members accept the page's objects, as in Firefox). A class's root constructor
  //     registers `this`, which then has new.target's prototype, so subclasses (the runtime's or a
  //     page's) need nothing more. Both tables are shared by all windows.
  const brands = share("brands", () => new WeakMap());
  const interfaceOfPrototype = share("interfaceOfPrototype", () => new WeakMap());
  const nativeImplements = global.__mrtImplements;
  // (not one of the window's names: Firefox has none of the kind)
  delete global.__mrtImplements;
  // ---- realms (Web IDL #internally-create-a-new-object-implementing-the-interface, GAPS B286) ----
  //
  // Each window (and worker) has a realm record, shared by all windows and keyed by the realm's own
  // Object.prototype, which __mrtRealmOf gives for any object: its interface prototypes by name (put
  // there by guardInterface) and the members forwardToReceiverRealm (below) wrapped, by
  // "Interface.key", and its lazy globals' makers by name. `realmCount` is how many windows have one: while it is 1, nothing is forwarded
  // and no native is called.
  const realmOfNative = global.__mrtRealmOf;
  delete global.__mrtRealmOf;
  const realms = share("realms", () => new WeakMap());
  const realmCount = share("realmCount", () => ({ n: 0 }));
  const ownRealm = { prototypes: objectCreate(null), members: objectCreate(null), lazy: objectCreate(null) };
  realms.set(Object.prototype, ownRealm);
  realmCount.n++;
  // the realm record of `o`'s realm, or null for this window's (or an object of no known realm)
  const realmOf = o => {
    if (realmCount.n === 1) return null;
    const p = realmOfNative(o);
    return p === null ? null : realms.get(p) ?? null;
  };
  // The member `id` ("Interface.key") of the realm of `o`, this window's own when `o` is of this
  // window or of no known realm; with `f`, sets this window's own instead (a member bridge.js keeps
  // for the other windows, not one the page can replace: window.focus's "Element.focus")
  const realmMember = (o, id, f) => {
    if (f !== undefined) { ownRealm.members[id] = f; return f; }
    const r = realmOf(o);
    return (r !== null ? r.members[id] : undefined) ?? ownRealm.members[id];
  };
  // Registers `o` (see "receiver checks" below) and, when `C` is given, applies Web IDL's prototype
  // fallback: `o` is new, made by the constructor of class `C`. When NewTarget's "prototype" was not
  // an object, the engine gave `o` NewTarget's realm's Object.prototype (ECMAScript's
  // GetPrototypeFromConstructor); Web IDL wants that realm's prototype of the interface instead, as
  // Firefox's bindings give. A runtime class that extends another and calls brand(this, C) after
  // super() replaces its parent's choice; one that does not is left with its nearest ancestor's.
  // (A NewTarget whose "prototype" is a realm's Object.prototype itself is taken for the fallback too.)
  const fallbackRealms = share("fallbackRealms", () => new WeakMap());
  const brand = (o, C) => {
    if (C !== undefined) {
      const p = objectGetPrototypeOf(o);
      const r = fallbackRealms.get(o) ?? realms.get(p);
      if (r !== undefined && (p === null || interfaceOfPrototype.get(p) !== interfaceOfPrototype.get(C.prototype))) {
        const iface = interfaceOfPrototype.get(C.prototype);
        // (a lazy global of that realm not made yet is made now)
        if (iface !== undefined && r.prototypes[iface] === undefined && r.lazy[iface] !== undefined) r.lazy[iface]();
        const proto = iface !== undefined ? r.prototypes[iface] : undefined;
        if (proto !== undefined) {
          objectSetPrototypeOf(o, proto);
          fallbackRealms.set(o, r);
        }
      }
    }
    brands.set(o, objectGetPrototypeOf(o));
    return o;
  };
  // The objects an operation makes belong to the realm of its receiver's window, as Gecko wraps a
  // result in the global of the object it was called on: Document.prototype.createRange.call(a
  // frame's document) gives a Range of the frame's window, with the frame's Range.prototype, and
  // DOMParser.prototype.parseFromString.call(a frame's parser) parses at the frame's URL. The members
  // written in JS make their objects from this window's closures, so each member named here is
  // wrapped: when `this` belongs to another window, the call goes to that window's same member.
  function forwardToReceiverRealm(proto, iface, keys) {
    for (const key of keys) {
      const d = objectGetOwnPropertyDescriptor(proto, key);
      if (d === undefined || typeof d.value !== "function") continue;
      const f = d.value, id = `${iface}.${key}`;
      ownRealm.members[id] = f;
      const g = { [key](...args) {
        const r = this !== null && (typeof this === "object" || typeof this === "function") ? realmOf(this) : null;
        const h = r !== null ? r.members[id] : undefined;
        return reflectApply(h !== undefined ? h : f, this, args);
      } }[key];
      defineOwn(g, "length", { value: f.length, configurable: true });
      guards.add(g);
      defineOwn(proto, key, { value: g, writable: d.writable, enumerable: d.enumerable, configurable: d.configurable });
    }
  }
  // HTML element interfaces made on first use (task 4c904; DESIGN "Bindings made on first use"). The
  // C++ layer makes each of the 71 interfaces below HTMLElement when script names it, an element of
  // it gets a reflector or a window enumerates its names (EnsureHTMLInterface). What this file and
  // bridge.js write on one waits until then: onHTMLInterface(name, fn) runs fn(C), C the interface
  // object, at once when the window has made it, else when it makes it, in the order given. An
  // interface made after bridge.js has loaded then gets what the end of bridge.js gives the others
  // (its receiver checks and realm forwarding, `htmlFinish`), and is named and shaped.
  const htmlInterfaceMadeNative = isWorker ? null : global.__mrtHTMLInterfaceMade;
  delete global.__mrtHTMLInterfaceMade;
  const htmlPending = objectCreate(null), htmlInterfaces = objectCreate(null);
  let htmlFinish = null;
  const onHTMLInterface = (name, fn) => {
    if (isWorker) return;
    // (one made before the C++ layer could tell this file: while the runtime's scripts load, the
    // global's property is still the interface object)
    if (htmlInterfaces[name] === undefined && htmlInterfaceMadeNative(name)) htmlInterfaces[name] = global[name];
    if (htmlInterfaces[name] !== undefined) fn(htmlInterfaces[name]);
    else (htmlPending[name] ??= []).push(fn);
  };
  const htmlInterfaceMade = (name, C) => {
    htmlInterfaces[name] = C;
    const fns = htmlPending[name];
    delete htmlPending[name];
    if (fns !== undefined) for (const fn of fns) fn(C);
    if (htmlFinish === null) return;
    htmlFinish(name, C);
    if (nameInterface(C) !== C) replaceInterfaceObjects(global);
  };

  // The functions the C++ layer put on its interface prototypes before this file ran, and the few of
  // this file's that check `this` themselves: they are never wrapped. Those of the two HTML element
  // interfaces with native members are taken when the window makes them.
  const nativeMembers = new WeakSet();
  const addNativeMembers = proto => {
    for (const key of reflectOwnKeys(proto)) {
      const d = objectGetOwnPropertyDescriptor(proto, key);
      for (const f of [d.value, d.get, d.set]) if (typeof f === "function") nativeMembers.add(f);
    }
  };
  if (!isWorker) {
    for (const name of ["EventTarget", "Node", "Element", "HTMLElement", "SVGElement", "CharacterData", "Text", "Comment",
      "CDATASection", "ProcessingInstruction", "Document", "XMLDocument", "HTMLDocument", "DocumentType",
      "DocumentFragment", "ShadowRoot", "MutationObserver", "MutationRecord", "CustomElementRegistry"]) {
      addNativeMembers(global[name].prototype);
    }
    for (const name of ["HTMLTemplateElement", "HTMLSlotElement"]) onHTMLInterface(name, C => addNativeMembers(C.prototype));
  }

  // CSS animations and transitions (B81, ca52c) run in the style engine on the documents' animation
  // timeline, which moves at each refresh tick (refreshTick); their events come back from the
  // flushes and are dispatched at the tick. A tick is wanted while one is pending or running, and,
  // once a page listens for one of their events, after every DOM change: the flush at the tick
  // starts the transitions and animations the change caused (Gecko's refresh driver ticks for any
  // pending restyle; here only a page that can see the result pays for it).
  const nativeComputed = !isWorker ? __mrtComputed : null;
  // TransitionEvent.prototype and AnimationEvent.prototype by window (bridge.js)
  const animationEventPrototypes = share("animationEventPrototypes", () => new WeakMap());
  const animationEvents = share("animationEvents", () => ({ enabled: false, generation: -1 }));
  function observeTransitions(type) {
    if (isWorker || animationEvents.enabled || !/^(transition(run|start|end|cancel)|animation(start|iteration|end|cancel)|webkit(Transition|Animation)[A-Z][a-z]+)$/i.test(type)) return;
    animationEvents.enabled = true;
  }
  const animationsRunning = () => !isWorker && nativeComputed(7, null, "", "") === "1";

  // Event handler IDL attributes (`onload`, ...) defined as accessors on an interface's prototype or
  // on the window: Gecko keeps the handler in the target's EventListenerManager; here its value is in
  // a table by target, and its place among the listeners is an entry in the target's listener list
  // (see placeHandler below), which dispatch runs in turn.
  // EventHandler is [LegacyTreatNonObjectAsNull]: a value that is not an object is stored as null.
  const eventHandlers = share("eventHandlers", () => new WeakMap());
  // Sets `target`'s handler `name` to `value` (a function or object, a raw handler, or null) and
  // gives it its place in the listener list; `keepPlace` (a compiled raw handler, which may have
  // become null) leaves the list as it is.
  const setEventHandlerOf = (target, name, value, keepPlace = false) => {
    let m = eventHandlers.get(target);
    if (!m) eventHandlers.set(target, (m = objectCreate(null)));
    m[name] = value;
    if (!keepPlace) placeHandler(target, handlerType(name.slice(2)), value !== null && value !== undefined);
  };
  // DOM's legacy event types (#concept-event-listener-invoke step 8; Gecko's GetLegacyEventMessage):
  // a trusted event of the key type that no listener of a target has runs that target's listeners of
  // the value type, with that type. The webkit handlers listen for those types (onwebkittransitionend
  // for webkitTransitionEnd: EventNameList.h's eWebkit* messages).
  const LEGACY_EVENT_TYPES = { __proto__: null, transitionend: "webkitTransitionEnd", animationstart: "webkitAnimationStart",
    animationend: "webkitAnimationEnd", animationiteration: "webkitAnimationIteration" };
  const LEGACY_HANDLER_TYPES = { __proto__: null, webkittransitionend: "webkitTransitionEnd", webkitanimationstart: "webkitAnimationStart",
    webkitanimationend: "webkitAnimationEnd", webkitanimationiteration: "webkitAnimationIteration" };
  const LEGACY_HANDLER_SUFFIXES = { __proto__: null, webkitTransitionEnd: "webkittransitionend", webkitAnimationStart: "webkitanimationstart",
    webkitAnimationEnd: "webkitanimationend", webkitAnimationIteration: "webkitanimationiteration" };
  // the event type of handler `on<suffix>`, and the suffix of the handler of event type `type`
  const handlerType = suffix => LEGACY_HANDLER_TYPES[suffix] ?? suffix;
  const handlerSuffix = type => LEGACY_HANDLER_SUFFIXES[type] ?? type;
  // ---- event handler content attributes (`onclick="..."`, GAPS B40) ----
  //
  // An attribute's text is kept uncompiled in the table, as a raw handler record (HTML's "internal
  // raw uncompiled handler"; Gecko's string listener, JSEventHandler with mHandlerIsString), and
  // compiled when the handler is first read or run (EventListenerManager::CompileEventHandlerInternal).
  // The C++ layer reports each set or removal (__mrt.eventAttrChanged); an attribute the parser or a
  // clone gave, which no hook saw, is found when the target has no entry yet: an element reads its
  // own attribute, a window its document's body. An entry of null (a handler removed or set to null)
  // stops that lookup. The records are in a set all windows share, as the table is.
  const rawHandlers = share("rawHandlers", () => new WeakSet());
  const nativeCompileEventHandler = isWorker ? null : global.__mrtCompileEventHandler;
  delete global.__mrtCompileEventHandler;
  const getAttributeNative = isWorker ? null : Element.prototype.getAttribute;
  const SVG_NS = "http://www.w3.org/2000/svg", MATHML_NS = "http://www.w3.org/1998/Math/MathML";
  // The HTML elements whose form owner is on a handler's scope chain (GetScopeChainParent:
  // nsGenericHTMLFormControlElement, HTMLImageElement, and HTMLLegendElement with its fieldset's)
  const FORM_SCOPE_ELEMENTS = new Set(["button", "fieldset", "input", "object", "output", "select", "textarea", "img", "legend"]);
  // its form owner (HTML #reset-the-form-owner, as bridge.js's formOwner): the element its form
  // attribute names, else its nearest form ancestor; for a legend, its fieldset's. (Not the parser's
  // form element pointer, nor form-associated custom elements.)
  function formOwnerForScope(el, local) {
    if (local === "legend") {
      const p = el.parentElement;
      return p && reflectApply(namespaceOf, p, []) === HTML_NS && reflectApply(localNameOf, p, []) === "fieldset" ? formOwnerForScope(p, "fieldset") : null;
    }
    if (local !== "img" && el.hasAttribute("form")) {
      const f = reflectApply(ownerDocumentOf, el, []).getElementById(el.getAttribute("form"));
      return f && reflectApply(localNameOf, f, []) === "form" && reflectApply(namespaceOf, f, []) === HTML_NS ? f : null;
    }
    return el.parentElement ? el.parentElement.closest("form") : null;
  }
  const rawHandler = (body, element) => { const r = { __proto__: null, body, element }; rawHandlers.add(r); return r; };
  // Where element `el`'s content attribute `name` puts its handler: the element; the window of its
  // document for a name an HTML <body> or <frameset> forwards (null when the document has none:
  // GetEventListenerManagerForAttr); undefined when it is no event handler attribute (only HTML,
  // SVG and MathML elements have them, for nsContentUtils::IsEventAttributeName's names).
  function eventAttributeTarget(el, name) {
    const type = name.slice(2);
    if (!EVENT_ATTRIBUTE_NAMES.has(type)) return undefined;
    const ns = reflectApply(namespaceOf, el, []);
    if (ns === HTML_NS) {
      const local = reflectApply(localNameOf, el, []);
      if ((local === "body" || local === "frameset") && BODY_FORWARDED_EVENT_NAMES.has(type)) {
        return reflectApply(ownerDocumentOf, el, []).defaultView ?? null;
      }
      return el;
    }
    return ns === SVG_NS || ns === MATHML_NS ? el : undefined;
  }
  // The C++ layer's hook: element `el`'s attribute `name` (no namespace, starting with "on") was set
  // to `value`, or removed (null)
  function eventAttrChanged(el, name, value) {
    const target = eventAttributeTarget(el, name);
    if (target) setEventHandlerOf(target, name, value === null ? null : rawHandler(value, el));
  }
  // The raw handler of an attribute no hook saw, for a target with no entry: undefined for none
  function unseenAttributeHandler(target, name) {
    let el = target;
    if (target === global) {
      if (!BODY_FORWARDED_EVENT_NAMES.has(name.slice(2)) || !EVENT_ATTRIBUTE_NAMES.has(name.slice(2))) return undefined;
      el = document.body;
      if (!el) return undefined;
    } else if (!nativeImplements(target, "Element")) {
      return undefined;
    }
    const body = reflectApply(getAttributeNative, el, [name]);
    if (body === null || eventAttributeTarget(el, name) !== target) return undefined;
    return rawHandler(body, el);
  }
  // HTML #getting-the-current-value-of-the-event-handler: the function of the raw handler `raw` of
  // `target`'s `name`, compiled in the realm of its element's document's window, or null (no window,
  // or a body that does not parse: the SyntaxError is reported at that window). The scope chain is
  // the element, its form owner and its document, none for a window's handler from <body>; a
  // window's onerror takes the error's parts, an SVG element's handler `evt` (GetEventArgNames).
  function compileEventHandler(target, name, raw) {
    // (a handler an element forwards is the window's)
    const el = raw.element, forWindow = target !== el;
    const doc = reflectApply(ownerDocumentOf, el, []);
    const ns = reflectApply(namespaceOf, el, []);
    const scope = [];
    if (!forWindow) {
      scope.push(el);
      const local = ns === HTML_NS ? reflectApply(localNameOf, el, []) : "";
      if (FORM_SCOPE_ELEMENTS.has(local)) {
        const form = formOwnerForScope(el, local);
        if (form) scope.push(form);
      }
      scope.push(doc);
    }
    const args = forWindow && name === "onerror" ? ["event", "source", "lineno", "colno", "error"] : ns === SVG_NS ? ["evt"] : ["event"];
    let fn = null;
    try {
      fn = nativeCompileEventHandler(el, scope, name, args, raw.body, doc.URL);
    } catch (e) {
      reportException(e, "uncaught exception in an event handler attribute:", doc.defaultView || global);
    }
    return fn;
  }
  // The current value of `target`'s event handler `name`: a function or object, null, or undefined
  // (never set); a raw handler is compiled, and the result kept
  function eventHandlerOf(target, name) {
    const m = eventHandlers.get(target);
    let h = m ? m[name] : undefined;
    const unseen = h === undefined && !isWorker;
    if (unseen) h = unseenAttributeHandler(target, name);
    if (h === undefined || h === null || !rawHandlers.has(h)) return h;
    const fn = compileEventHandler(target, name, h);
    const now = eventHandlers.get(target);
    // (the compile reported an error, whose handlers may have set this one; a handler unseen until
    // now takes its place at the end of the list)
    const was = now ? now[name] : undefined;
    if (was === h) setEventHandlerOf(target, name, fn, true);
    else if (unseen && was === undefined) setEventHandlerOf(target, name, fn);
    return fn;
  }
  // The refresh tick for the frames (see refreshWanted below): `at` when the next one runs (-1: none
  // queued), the DOM's generation at the last one's layout phase, how many times a frame window was
  // given a `resize` listener or handler, and the cross-origin frames waiting for the layout to give
  // them their size (bridge.js), and the paints waiting for the tick (`paints`: webgl.js's flushes of
  // its command queue, Gecko's OnBeforePaintTransaction).
  const refresh = share("refresh", () => ({ at: -1, generation: -1, watchers: 0, opens: [], paints: new Set(), scrolls: [] }));
  // The windows whose document has ResizeObservers (bridge.js: each entry's observers and its notify(),
  // Gecko's DetermineProximityToViewportAndNotifyResizeObservers), whether an observe() or the loop
  // limit asked for a tick (ScheduleResizeObserversNotification), and the DOM's generation when the
  // last tick looked at them.
  const resizeObservers = share("resizeObservers", () => ({ docs: [], scheduled: false, generation: -1 }));
  // The same for IntersectionObservers (bridge.js: each entry's observers and its update(), Gecko's
  // Document::UpdateIntersections): whether an observe() asked for a tick
  // (EnsureIntersectionObservationsUpdateHappens), and the DOM's generation at the last update.
  const intersectionObservers = share("intersectionObservers", () => ({ docs: [], scheduled: false, generation: -1 }));
  // a frame window's own `resize` listener or handler: its size changes are looked for at each tick
  const watchResize = (target, type) => {
    if (type === "resize" && target === global && global.__mrtShared) refresh.watchers++;
  };
  // On the global, a handler's accessors run on the global when `this` is undefined or null, and
  // throw for anything that is not a window (Web IDL #dfn-attribute-getter step 1.1.2: Object.create(
  // window).onerror throws).
  // With `forwardBody`, an HTML <body> or <frameset> forwards the names it forwards (all of `names`
  // for "all") to its document's window, or to nothing when the document has none: the getter
  // returns null and the setter does nothing (nsGenericHTMLElement's FORWARDED_EVENT accessors,
  // HTMLBodyElement's WindowEventHandlers).
  function defineEventHandlers(obj, names, forwardBody = false) {
    const onGlobal = obj === global;
    const globalInterface = isWorker ? "WorkerGlobalScope" : "Window";
    const targetOf = (self, label) => {
      if (forwardBody && self !== null && typeof self === "object" && nativeImplements(self, "HTMLElement") &&
          (forwardBody === "all" || BODY_FORWARDED_EVENT_NAMES.has(label.slice(6)))) {
        const local = reflectApply(localNameOf, self, []);
        if (local === "body" || local === "frameset") return reflectApply(ownerDocumentOf, self, []).defaultView ?? null;
      }
      if (!onGlobal) return self;
      const t = self ?? global;
      if (t !== global && !implementsInterface(t, globalInterface)) {
        throw new TypeError(`'${label}' called on an object that does not implement interface ${globalInterface}.`);
      }
      return t;
    };
    for (const name of names) {
      defineOwn(obj, name, {
        get() {
          const target = targetOf(this, "get " + name);
          return target === null ? null : eventHandlerOf(target, name) ?? null;
        },
        set(value) {
          const target = targetOf(this, "set " + name);
          if (target === null) return;
          if (value !== null && value !== undefined) { watchResize(target, name.slice(2)); observeTransitions(name.slice(2)); }
          setEventHandlerOf(target, name, (typeof value === "object" || typeof value === "function") && value !== null ? value : null);
        },
        enumerable: true,
        configurable: true,
      });
    }
  }

  // ---- events ----

  // An event's state (Gecko's WidgetEvent and dom::Event members), in a table by event that every
  // window of the runtime shares (an event made in one window may be dispatched in another), not on
  // the event: a Firefox event's only own property is isTrusted, and its attributes are read-only
  // accessors on the interfaces' prototypes (GAPS B143). A record has a null prototype; `ifaces`
  // names the runtime's interfaces the event implements (each constructor of the chain adds its
  // own), for the accessors' brand checks; `fixed` holds the tab's values of computed members
  // (bridge.js's fireInput); the `_` members are the runtime's own (the stop flags, the path while
  // dispatching, the legacy target override, whether a listener threw, onerror's arguments).
  const eventStates = share("eventStates", () => new WeakMap());
  // The record of an event implementing `iface`, else the TypeError a Firefox binding throws for
  // `member` ("get type", "composedPath") called on something else
  function eventState(e, iface, member) {
    const s = (typeof e === "object" && e !== null) ? eventStates.get(e) : undefined;
    if (s !== undefined && s.ifaces[iface] === true) return s;
    throw new TypeError(`'${member}' called on an object that does not implement interface ${iface}.`);
  }
  // Whether `o` implements interface `iface` (see "receiver checks" above)
  function implementsInterface(o, iface) {
    if (o === null || (typeof o !== "object" && typeof o !== "function")) return false;
    for (let p = brands.get(o); p; p = objectGetPrototypeOf(p)) if (interfaceOfPrototype.get(p) === iface) return true;
    const s = eventStates.get(o);
    if (s !== undefined) return s.ifaces[iface] === true;
    return nativeImplements(o, iface);
  }
  // The operations and promise attributes that return a promise, by interface: their receiver check
  // rejects rather than throws (Web IDL #dfn-create-operation-function step 2, "return a promise
  // rejected with"); async functions are found without this list.
  const PROMISE_MEMBERS = {
    __proto__: null, Blob: "arrayBuffer bytes text", CSSStyleSheet: "replace", CustomElementRegistry: "whenDefined",
    Document: "hasStorageAccess requestStorageAccess exitFullscreen mozCancelFullScreen",
    Element: "mozRequestFullScreen requestFullscreen requestPointerLock", HTMLImageElement: "decode",
    HTMLMediaElement: "play", IDBFactory: "databases", LockManager: "query request", Permissions: "query",
    ReadableStream: "cancel pipeTo", ReadableStreamDefaultReader: "cancel closed read",
    Request: "arrayBuffer blob bytes formData json text", Response: "arrayBuffer blob bytes formData json text",
    Scheduler: "postTask yield", StorageManager: "estimate persist persisted",
    SubtleCrypto: "decrypt deriveBits deriveKey digest encrypt exportKey generateKey importKey sign unwrapKey verify wrapKey",
    WritableStream: "abort close", WritableStreamDefaultWriter: "abort close closed ready write",
    Animation: "ready finished", FontFaceSet: "ready", FontFace: "loaded load",
  };
  // [LegacyLenientThis] attributes, as Firefox 160 has them (Gecko's GlobalEventHandlers.webidl and
  // Document.webidl): for any other `this` the getters named here return undefined and the setters
  // do nothing; by interface, "get <name>" and "set <name>"
  const LENIENT_THIS = {
    __proto__: null,
    Document: " get onmouseenter get onmouseleave get onreadystatechange set onmouseenter set onmouseleave set onreadystatechange ",
    HTMLElement: " get onmouseenter get onmouseleave set onmouseenter set onmouseleave ",
    SVGElement: " get onmouseenter get onmouseleave set onmouseenter set onmouseleave ",
  };
  const arrayMembers = Array.prototype;
  const asyncFunctionProto = objectGetPrototypeOf(async function () {});
  const guards = new WeakSet();
  // Web IDL's TypeError for an operation called with fewer than its `required` arguments, in Gecko's
  // words (Errors.msg MSG_MISSING_ARGUMENTS): "Document.createElement: At least 1 argument required,
  // but only 0 passed". `what` is "Interface.operation".
  const notEnoughArguments = (what, required, passed) =>
    new TypeError(`${what}: At least ${required} argument${required === 1 ? "" : "s"} required, but only ${passed} passed`);
  const isGuardable = (f, key) => typeof f === "function" && !nativeMembers.has(f) && !guards.has(f) && !isGuard(f) &&
    !(typeof key !== "symbol" && f === arrayMembers[key]) && !(key === Symbol.iterator && f === arrayMembers.values);
  // The native receiver check (the C++ layer's __mrtGuard, GuardTrampoline): one function per member,
  // holding the member and a spec array the members of one interface with the same check share, so a
  // member costs one small function per window (task 90b2e). `guardFail` makes the errors in this
  // window's realm.
  const newGuard = global.__mrtGuard, isGuard = global.__mrtIsGuard;
  delete global.__mrtGuard;
  delete global.__mrtIsGuard;
  const GUARD_PROMISE = 1, GUARD_LENIENT = 2, GUARD_ON_GLOBAL = 4;
  const guardFail = (kind, label, iface, required, passed) =>
    kind === 2 ? notEnoughArguments(`${iface}.${label}`, required, passed)
      : kind === 1 ? promiseReject(new TypeError(`'${label}' called on an object that does not implement interface ${iface}.`))
      : new TypeError(`'${label}' called on an object that does not implement interface ${iface}.`);
  // the specs, by `has` and then by "iface flags"
  const guardSpecs = new Map();
  const guardSpec = (iface, flags, has) => {
    let byKey = guardSpecs.get(has);
    if (byKey === undefined) guardSpecs.set(has, byKey = new Map());
    const key = iface + " " + flags;
    let spec = byKey.get(key);
    if (spec === undefined) byKey.set(key, spec = [iface, has, flags, global, guardFail]);
    return spec;
  };
  // f with the receiver check of interface `iface` in front: a native function named `label`, the
  // member's Web IDL name (GAPS B148) and its name in the TypeError: "canPlayType", "get paused",
  // "set src". Its length is f's, or `required` for an operation of DOM_ARITY's, which checks its
  // argument count after `this` (Web IDL #dfn-create-operation-function steps 2 and 5). `mode`:
  // "promise" rejects instead of throwing, "lenient" ([LegacyLenientThis]) returns undefined. A member
  // of EventTarget, which the global implements, called with an undefined or null `this` runs on the
  // global (step 2.1).
  function guardMember(f, iface, label, mode, has, required = 0) {
    const flags = (mode === "promise" ? GUARD_PROMISE : mode === "lenient" ? GUARD_LENIENT : 0) |
      (iface === "EventTarget" ? GUARD_ON_GLOBAL : 0) | (required << 8);
    return newGuard(f, guardSpec(iface, flags, has), label, required > 0 ? required : f.length);
  }
  // Puts the receiver check in front of each member written in JS on `proto`, the prototype of
  // interface `iface`, and records the prototype's interface for the brand registry. The runtime's own
  // `_` members, Array.prototype's iterator members (Web IDL gives indexed interfaces those) and the
  // C++ layer's members are left as they are. `has(o, iface)` tells whether `o` implements it: by
  // default implementsInterface, or the interface's own table of its objects. Runs once the
  // interface's members are written (the end of bridge.js; a lazy global's maker); running it again
  // wraps only members added since. Web IDL's aliases, one function under two keys (@@iterator or a
  // setlike's keys after values or entries), stay one function, named for the first key.
  function guardInterface(proto, iface, has = implementsInterface) {
    interfaceOfPrototype.set(proto, iface);
    ownRealm.prototypes[iface] = proto;
    const promises = PROMISE_MEMBERS[iface];
    const wrapped = new Map();
    for (const key of reflectOwnKeys(proto)) {
      if (key === "constructor" || key === Symbol.toStringTag || (typeof key === "string" && key[0] === "_")) continue;
      const d = objectGetOwnPropertyDescriptor(proto, key);
      if (!d.configurable) continue;
      const name = typeof key === "symbol" ? `[${key.description}]` : key;
      const promise = promises !== undefined && typeof key === "string" && (" " + promises + " ").includes(" " + key + " ");
      const lenient = LENIENT_THIS[iface];
      let changed = false;
      if (isGuardable(d.value, key)) {
        const alias = (typeof key === "symbol" || key === "keys") ? wrapped.get(d.value) : undefined;
        const f = d.value;
        d.value = alias !== undefined ? alias
          : guardMember(f, iface, name, promise || objectGetPrototypeOf(f) === asyncFunctionProto ? "promise" : "", has,
            typeof key === "string" ? arityOf(iface, key) ?? 0 : 0);
        if (typeof key === "string") wrapped.set(f, d.value);
        changed = true;
      }
      const lenientGet = lenient !== undefined && lenient.includes(" get " + name + " ");
      const lenientSet = lenient !== undefined && lenient.includes(" set " + name + " ");
      if (isGuardable(d.get, key)) { d.get = guardMember(d.get, iface, "get " + name, promise ? "promise" : lenientGet ? "lenient" : "", has); changed = true; }
      if (isGuardable(d.set, key)) { d.set = guardMember(d.set, iface, "set " + name, lenientSet ? "lenient" : "", has); changed = true; }
      if (changed) defineOwn(proto, key, d);
    }
  }

  // ---- function names (Web IDL #dfn-create-operation-function, #dfn-attribute-getter, GAPS B148) ----
  //
  // An operation's function is named by its identifier, an attribute's getter "get <name>" and its
  // setter "set <name>"; Function.prototype.toString (the C++ layer's) spells a member's native form
  // from that name. nameMembers gives them to the functions on `owner` (an interface object, its
  // prototype, the global) that the runtime wrote with none or another one. An anonymous function or
  // a shorthand accessor's "get" or "set" is renamed; one with another name ("check" for both
  // checkValidity and reportValidity, "scrollBy_", or a member's that another key also holds) is
  // replaced by a copy of the right name and length that calls it, so no member's name changes under
  // it, in this pass or a later one. Left as they are: the runtime's own `_` members, and Web IDL's
  // aliases, which are one function under two keys (@@iterator and @@asyncIterator are entries or
  // values, a setlike's keys is values, Array.prototype's members on an indexed interface).
  //
  // A function's name is read with __mrtFunctionName first, the engine's: a function already named
  // right (most of them) is not touched, as reading its `name` would add that property to it.
  const functionName = global.__mrtFunctionName;
  delete global.__mrtFunctionName;
  function namedMember(owner, key, f, name) {
    if (functionName(f) === name || f.name === name) return f;
    const own = k => { const d = objectGetOwnPropertyDescriptor(owner, k); return d !== undefined ? d.value : undefined; };
    if ((typeof key === "symbol" || key === "keys") && (f === own("values") || f === own("entries"))) return f;
    if ((typeof key !== "symbol" && f === arrayMembers[key]) || (key === Symbol.iterator && f === arrayMembers.values)) return f;
    const was = f.name;
    if (was === "" || was === "get" || was === "set") {
      defineOwn(f, "name", { value: name, configurable: true });
      return f;
    }
    const g = objectGetPrototypeOf(f) === asyncFunctionProto
      ? { async [name](...args) { return reflectApply(f, this, args); } }[name]
      : { [name](...args) { return reflectApply(f, this, args); } }[name];
    defineOwn(g, "length", { value: f.length, configurable: true });
    if (nativeMembers.has(f)) nativeMembers.add(g);
    return g;
  }
  // (the engine's name first: reading an ordinary function's `prototype` would make one)
  const isInterfaceObject = f => typeof f === "function" && /^[A-Z]/.test(functionName(f)) && typeof f.prototype === "object" &&
    f.prototype !== null && f.prototype.constructor === f;
  // Names the functions on `owner`. `operationsOnly`: only those under a lowercase key that are not
  // an interface object (the global's operations; an interface object keeps its own name, and
  // webkitURL is URL)
  function nameMembers(owner, operationsOnly = false) {
    for (const key of reflectOwnKeys(owner)) {
      if (key === "constructor" || key === "prototype" || (typeof key === "string" && key[0] === "_")) continue;
      if (operationsOnly && (typeof key !== "string" || /^[A-Z]/.test(key))) continue;
      const d = objectGetOwnPropertyDescriptor(owner, key);
      if (operationsOnly && (typeof d.value !== "function" || isInterfaceObject(d.value))) continue;
      const id = typeof key === "symbol" ? `[${key.description}]` : key;
      let changed = false;
      for (const [field, name] of [["value", id], ["get", "get " + id], ["set", "set " + id]]) {
        const f = d[field];
        if (typeof f !== "function") continue;
        const g = namedMember(owner, key, f, name);
        if (g !== f) { d[field] = g; changed = true; }
      }
      if (changed && d.configurable) defineOwn(owner, key, d);
    }
  }
  // An interface object `C` and its prototype, named and shaped. Returns the interface object that
  // stands for C from now on: C, or the native that replaced it (nativeInterfaceOf)
  function nameInterface(C) {
    C = standIn(C);
    nameMembers(C);
    if (C.prototype !== null && typeof C.prototype === "object") {
      nameMembers(C.prototype);
      return shapeInterface(C);
    }
    return C;
  }
  // the interface object that stands for C now: the native that replaced it, or the one the glue
  // put in its place (supersedeInterface)
  const standIn = C => { for (let N = nativeInterfaces.get(C); N !== undefined; N = nativeInterfaces.get(C)) C = N; return C; };
  // C is no longer the global's interface object: N is (bridge.js's EventTarget over the C++ one,
  // which prelude.js's classes extend)
  const supersedeInterface = (C, N) => { nativeInterfaces.set(C, N); };
  // Puts the interface object that stands for C (nameInterface's result) wherever `holder` has C as
  // an own data property's value: the global's name and its aliases (webkitURL is URL). An interface
  // object shaped before its parent was replaced gets the parent's native as its [[Prototype]] here.
  function replaceInterfaceObjects(holder) {
    for (const key of reflectOwnKeys(holder)) {
      const d = objectGetOwnPropertyDescriptor(holder, key);
      if (d === undefined || typeof d.value !== "function") continue;
      const N = standIn(d.value);
      if (N !== d.value && d.configurable) { d.value = N; defineOwn(holder, key, d); }
      const above = objectGetPrototypeOf(d.value), aboveNative = standIn(above);
      if (aboveNative !== above) objectSetPrototypeOf(d.value, aboveNative);
    }
  }

  // ---- interface objects (Web IDL #interface-object, #interface-prototype-object, #js-operations) ----
  //
  // What Firefox's bindings give every interface, whether the runtime wrote it in C++ or in JS:
  //   - the interface object's [[Prototype]] is its inherited interface's interface object
  //     (Object.getPrototypeOf(HTMLDocument) === Document), Function.prototype for a root interface;
  //   - its "prototype" is not writable, enumerable or configurable;
  //   - the operations and attributes, regular and static, are enumerable; the constants are
  //     {writable: false, enumerable: true, configurable: false}, on both objects.
  // shapeInterface(C) makes it so for the interface object C, after its members are written (the
  // end of bridge.js; a lazy global's maker), from what C's prototype chain already says: the
  // inherited interface is the first object above C.prototype whose own "constructor" has it as its
  // "prototype" (the named properties object between Window.prototype and EventTarget.prototype has
  // none). An ECMAScript constructor above it (DOMException's Error) is not an interface: such a C
  // keeps Function.prototype. A legacy factory function (Image), whose prototype's constructor is
  // another function, is left alone. The runtime's own `_` members and symbol-keyed ones are not
  // touched; nor is a member already non-configurable.
  // @DOM_ARITY@
  // the required argument count of operation `key` of DOM interface `iface` (undefined if not one)
  const arityOf = (iface, key) => {
    const table = DOM_ARITY[iface];
    if (table === undefined) return undefined;
    const at = table.indexOf(` ${key}:`);
    return at < 0 ? undefined : +table.slice(at + key.length + 2, table.indexOf(" ", at + 1));
  };
  const functionPrototype = Function.prototype, objectPrototype = Object.prototype;
  function inheritedInterfaceObject(proto) {
    for (let p = objectGetPrototypeOf(proto); p !== null && p !== objectPrototype; p = objectGetPrototypeOf(p)) {
      const d = objectGetOwnPropertyDescriptor(p, "constructor");
      if (d === undefined || typeof d.value !== "function") continue;
      const ctor = d.value;
      const pd = objectGetOwnPropertyDescriptor(ctor, "prototype");
      if (pd === undefined || pd.value !== p) continue;
      return ES_CONSTRUCTORS.test(functionName(ctor) ?? "") ? null : ctor;
    }
    return null;
  }
  const isConstantKey = key => typeof key === "string" && /^[A-Z][A-Z0-9_]*$/.test(key);
  function enumerateMembers(owner, skipConstructor) {
    for (const key of reflectOwnKeys(owner)) {
      if (typeof key !== "string" || key[0] === "_" || key === "prototype" || key === "length" || key === "name" ||
          (skipConstructor && key === "constructor")) continue;
      const d = objectGetOwnPropertyDescriptor(owner, key);
      if (!d.configurable) continue;
      if (isConstantKey(key) && typeof d.value === "number") {
        defineOwn(owner, key, { value: d.value, writable: false, enumerable: true, configurable: false });
      } else if (!d.enumerable && (typeof d.value === "function" || d.get !== undefined || d.set !== undefined) &&
                 !(/^[A-Z]/.test(key) && isInterfaceObject(d.value))) {
        defineOwn(owner, key, { enumerable: true });
      }
    }
  }
  function shapeInterface(C) {
    const proto = C.prototype;
    const own = objectGetOwnPropertyDescriptor(proto, "constructor");
    if (own === undefined || own.value !== C) return C;
    const pd = objectGetOwnPropertyDescriptor(C, "prototype");
    if (pd !== undefined && (pd.writable || pd.configurable)) {
      defineOwn(C, "prototype", pd.configurable ? { writable: false, enumerable: false, configurable: false } : { writable: false });
    }
    if (objectGetPrototypeOf(C) === functionPrototype) {
      const parent = inheritedInterfaceObject(proto);
      if (parent !== null) objectSetPrototypeOf(C, parent);
    }
    // (an inherited interface object replaced already is stood for by its native; one replaced later
    // is put in by replaceInterfaceObjects)
    const above = objectGetPrototypeOf(C), aboveNative = standIn(above);
    if (aboveNative !== above) objectSetPrototypeOf(C, aboveNative);
    enumerateMembers(proto, true);
    enumerateMembers(C, false);
    // the lengths of the DOM's operations and constructors (DOM_ARITY), whoever wrote them
    const arity = DOM_ARITY[functionName(C)];
    if (arity !== undefined) {
      for (const entry of arity.split(" ")) {
        if (entry === "") continue;
        const colon = entry.indexOf(":"), key = entry.slice(0, colon), n = +entry.slice(colon + 1);
        const isStatic = key.startsWith("static_");
        const d = key === "constructor" ? { value: C } : objectGetOwnPropertyDescriptor(isStatic ? C : proto, isStatic ? key.slice(7) : key);
        const f = d !== undefined ? d.value : undefined;
        if (typeof f === "function" && f.length !== n) defineOwn(f, "length", { value: n, configurable: true });
      }
    }
    return nativeInterfaceOf(C);
  }
  // The native interface object that replaces interface object `C` (a function the glue wrote, whose
  // own keys do not start length, name, prototype as Gecko's do; mrt_js.cpp's
  // __mrtInterfaceObject), or C itself when its keys are in that order already (the C++ layer's,
  // Blob's). The native gets C's length, name, prototype, then its other own properties in their
  // order, and its [[Prototype]]; C's prototype's constructor becomes the native. The glue keeps C:
  // `new C()` and `instanceof C` see the same prototype, and a construction of the native passes C as
  // NewTarget (GAPS B289).
  const interfaceObject = global.__mrtInterfaceObject;
  delete global.__mrtInterfaceObject;
  const nativeInterfaces = share("nativeInterfaces", () => new WeakMap());
  function nativeInterfaceOf(C) {
    const keys = reflectOwnKeys(C);
    if (keys[0] === "length" && keys[1] === "name" && keys[2] === "prototype") return C;
    const named = objectGetOwnPropertyDescriptor(C, "name");
    const N = interfaceObject(C, named !== undefined && typeof named.value === "string" ? named.value : functionName(C) ?? "", C.length);
    // (the engine makes a function's length and name when first asked for: now, before prototype)
    objectGetOwnPropertyDescriptor(N, "length");
    objectGetOwnPropertyDescriptor(N, "name");
    for (const key of ["prototype", ...keys]) {
      if (key === "length" || key === "name" || (key === "prototype" && N.prototype !== undefined)) continue;
      defineOwn(N, key, objectGetOwnPropertyDescriptor(C, key));
    }
    objectSetPrototypeOf(N, objectGetPrototypeOf(C));
    const own = objectGetOwnPropertyDescriptor(C.prototype, "constructor");
    own.value = N;
    defineOwn(C.prototype, "constructor", own);
    nativeInterfaces.set(C, N);
    return N;
  }
  // Web IDL's conversion of an ArrayBuffer, a SharedArrayBuffer or a view of one, for a type without
  // [AllowResizable] (and without [AllowShared], unless `allowShared`): throws a TypeError for a
  // resizable ArrayBuffer, a growable SharedArrayBuffer, or a shared one where not allowed, and for a
  // view of one; other values pass (GAPS B289). From the engine's own getters, which a page cannot
  // replace. A SharedArrayBuffer is told apart by ArrayBuffer's byteLength getter refusing it.
  const bufferChecks = (() => {
    const getterOf = (o, k) => objectGetOwnPropertyDescriptor(o, k).get;
    const typedArrayProto = objectGetPrototypeOf(Uint8Array.prototype);
    const abByteLength = getterOf(ArrayBuffer.prototype, "byteLength"), abResizable = getterOf(ArrayBuffer.prototype, "resizable");
    const typedArrayBuffer = getterOf(typedArrayProto, "buffer"), dataViewBuffer = getterOf(DataView.prototype, "buffer");
    let sabGrowable = null;
    try {
      const sab = new WebAssembly.Memory({ initial: 0, maximum: 0, shared: true }).buffer;
      sabGrowable = getterOf(objectGetPrototypeOf(sab), "growable");
    } catch (e) {}
    const isShared = b => { try { reflectApply(abByteLength, b, []); return false; } catch (e) { return true; } };
    return (v, label, allowShared = false) => {
      if (v === null || typeof v !== "object") return v;
      let buffer;
      if (ArrayBuffer.isView(v)) {
        try { buffer = reflectApply(typedArrayBuffer, v, []); } catch (e) { buffer = reflectApply(dataViewBuffer, v, []); }
      } else {
        buffer = v;
        try { reflectApply(abByteLength, v, []); } catch (e) {
          if (sabGrowable === null) return v;
          try { reflectApply(sabGrowable, v, []); } catch (e2) { return v; }
        }
      }
      const shared = isShared(buffer);
      if (shared && !allowShared) throw new TypeError(`${label} can't be a SharedArrayBuffer or an ArrayBufferView backed by a SharedArrayBuffer`);
      if (shared ? sabGrowable !== null && reflectApply(sabGrowable, buffer, []) : reflectApply(abResizable, buffer, [])) {
        throw new TypeError(`${label} can't be a resizable ArrayBuffer or ArrayBufferView`);
      }
      return v;
    };
  })();
  // ECMAScript's own constructors, whose names and aliases are the language's (String.prototype's
  // trimLeft is its trimStart)
  const ES_CONSTRUCTORS = /^(Aggregate|Eval|Range|Reference|Syntax|Type|URI|Suppressed|Internal)?Error$|^(Big)?(Int|Uint|Float)(8|16|32|64)(Clamped)?Array$|^Big(Int|Uint)64Array$|^(Array|ArrayBuffer|SharedArrayBuffer|AsyncDisposableStack|DisposableStack|BigInt|Boolean|DataView|Date|FinalizationRegistry|Function|Iterator|Map|Number|Object|Promise|Proxy|RegExp|Set|String|Symbol|WeakMap|WeakRef|WeakSet)$/;
  // Names every interface this global has made (not a lazy global's accessor) and the global's
  // operations. Runs at the end of bridge.js, after guardInterface, whose wrappers are named already.
  function nameGlobal() {
    for (const name of objectGetOwnPropertyNames(global)) {
      if (!/^[A-Z]/.test(name) || ES_CONSTRUCTORS.test(name)) continue;
      const d = objectGetOwnPropertyDescriptor(global, name);
      if (d !== undefined && typeof d.value === "function") nameInterface(d.value);
    }
    replaceInterfaceObjects(global);
    nameMembers(global, true);
  }

  // Read-only attributes of interface `iface` on its prototype, each reading the record's member of
  // its name (Web IDL: enumerable, configurable, a getter named "get <name>" and no setter)
  function defineEventAttributes(proto, iface, names) {
    if (!isTrustedGetters.has(proto)) {
      const label = "get isTrusted";
      isTrustedGetters.set(proto, { [label]() { return eventState(this, iface, label).isTrusted; } }[label]);
    }
    for (let i = 0; i < names.length; i++) {
      const name = names[i], label = "get " + name;
      const get = { [label]() { return eventState(this, iface, label)[name]; } }[label];
      defineOwn(proto, name, { get, enumerable: true, configurable: true });
    }
  }
  // The runtime's own values for an event it made (trusted input from the tab, a transition's,
  // a violation's): a member the record has is set there; one the prototype computes (pageX, which)
  // goes into `fixed`, which its getter returns instead; one the runtime lacks becomes an own data
  // property, as before (a Firefox member the runtime does not have)
  function setEventFields(e, fields) {
    const s = eventStates.get(e);
    for (const [k, v] of objectEntries(fields)) {
      if (k === "isTrusted") { if (s && v === true) trustEvent(e); }
      else if (s && k[0] !== "_" && k !== "ifaces" && k !== "fixed" && k in s) s[k] = v;
      else if (s && k in e) (s.fixed ??= { __proto__: null })[k] = v;
      else defineOwn(e, k, { value: v, writable: true, enumerable: true, configurable: true });
    }
    return e;
  }
  // Marks an event the runtime fires as the browser's: isTrusted true, kept through the dispatch
  // that comes next (Gecko makes its own events with aIsTrusted). EventTarget.dispatchEvent makes
  // any other dispatch untrusted (DOM "dispatchEvent" step 2: a script's dispatch, a page
  // redispatching a trusted event), so mark an event just before dispatching it. Returns the event.
  function trustEvent(e) {
    const s = eventStates.get(e);
    if (s !== undefined) s.isTrusted = s._trustedDispatch = true;
    return e;
  }
  // [LegacyUnforgeable] readonly attribute isTrusted: an own accessor of each event, enumerable and
  // not configurable. Its getter is the one of the event's interface (Gecko copies it from that
  // interface's unforgeable holder: every MouseEvent of a window has one getter, Event's another),
  // brand-checked for that interface: by interface prototype (defineEventAttributes makes them),
  // in a table every window shares, as an event's prototype may be another window's.
  const isTrustedGetters = share("isTrustedGetters", () => new WeakMap());
  function isTrustedGetterOf(e) {
    for (let p = objectGetPrototypeOf(e); p !== null; p = objectGetPrototypeOf(p)) {
      const get = isTrustedGetters.get(p);
      if (get !== undefined) return get;
    }
    return isTrustedGetters.get(Event.prototype);
  }

  // An event constructor's eventInitDict (Web IDL #js-dictionary): undefined and null are the empty
  // dictionary, anything else that is not an object a TypeError; `what` is "Event constructor"
  const eventInitDict = (init, what) => {
    if (init === undefined || init === null) return {};
    if (typeof init !== "object" && typeof init !== "function") throw new TypeError(`${what}: Argument 2 can't be converted to a dictionary.`);
    return init;
  };
  class Event {
    constructor(type, init) {
      if (arguments.length < 1) throw notEnoughArguments("Event constructor", 1, 0);
      type = `${type}`;
      init = eventInitDict(init, "Event constructor");
      eventStates.set(this, {
        __proto__: null,
        ifaces: { __proto__: null, Event: true },
        type,
        target: null,
        currentTarget: null,
        eventPhase: 0,
        bubbles: !!init.bubbles,
        cancelable: !!init.cancelable,
        defaultPrevented: false,
        composed: !!init.composed,
        timeStamp: clockNow(),
        isTrusted: false,
        fixed: null,
        _trustedDispatch: false,
        _stop: false,
        _stopNow: false,
        // the dispatch and initialized flags (DOM #dispatch-flag, #initialized-flag): createEvent's
        // event is not initialized until an init*Event call (Gecko: its mMessage is eVoidEvent)
        _dispatching: false,
        _initialized: true,
        _path: [],
        // which path entries are closed shadow roots, and slots of closed trees reached from their
        // assigned nodes (DOM's root-of-closed-tree and slot-in-closed-tree)
        _closedRoot: [],
        _closedSlot: [],
        _legacyTarget: undefined,
        _exceptionWasRaised: false,
        _onErrorArgs: undefined,
      });
      defineOwn(this, "isTrusted", { get: isTrustedGetterOf(this), enumerable: true, configurable: false });
    }
    // The path as the current target may see it: without the nodes of closed shadow trees it is not
    // in, from the closed roots and closed trees' slots marked when the path was built, so a tree
    // changed by a listener does not change it (DOM #dom-event-composedpath; Gecko's
    // EventDispatcher::GetComposedPathFor and TargetPathInfo).
    composedPath() {
      const s = eventState(this, "Event", "composedPath");
      const current = s.currentTarget, path = s._path;
      if (!current || !path.length) return [];
      const closedRoot = i => s._closedRoot[i] === true, closedSlot = i => s._closedSlot[i] === true;
      let at = 0, level = 0;
      for (let i = path.length - 1; i >= 0; i--) {
        if (closedRoot(i)) level++;
        if (path[i] === current) { at = i; break; }
        if (closedSlot(i)) level--;
        if (i === 0) level = 0;
      }
      const out = [];
      let max = level, cur = level;
      for (let i = at - 1; i >= 0; i--) {
        if (closedRoot(i)) cur++;
        if (cur <= max) out.push(path[i]);
        if (closedSlot(i)) { cur--; if (cur < max) max = cur; }
      }
      out.reverse();
      out.push(current);
      max = cur = level;
      for (let i = at + 1; i < path.length; i++) {
        if (closedSlot(i)) cur++;
        if (cur <= max) out.push(path[i]);
        if (closedRoot(i)) { cur--; if (cur < max) max = cur; }
      }
      return out;
    }
    stopPropagation() { eventState(this, "Event", "stopPropagation")._stop = true; }
    stopImmediatePropagation() { const s = eventState(this, "Event", "stopImmediatePropagation"); s._stop = s._stopNow = true; }
    // Event::PreventDefaultInternal: nothing in a passive listener, but a console warning once
    preventDefault() {
      const s = eventState(this, "Event", "preventDefault");
      if (s._inPassiveListener) warnPassivePreventDefault(s.type);
      else if (s.cancelable) s.defaultPrevented = true;
    }
    // Event::InitEvent: nothing while the event is being dispatched (its path is set); otherwise the
    // type and flags anew, the stop and canceled flags cleared and the target forgotten
    initEvent(type, bubbles = false, cancelable = false) {
      const s = eventState(this, "Event", "initEvent");
      if (arguments.length < 1) throw new TypeError("Event.initEvent: At least 1 argument required, but only 0 passed");
      if (s._dispatching) return;
      s._initialized = true;
      s.type = String(type);
      s.bubbles = !!bubbles;
      s.cancelable = !!cancelable;
      s.defaultPrevented = false;
      s._stop = s._stopNow = false;
      s.target = null;
    }
  }
  defineEventAttributes(Event.prototype, "Event", ["type", "target", "currentTarget", "eventPhase", "bubbles", "cancelable",
    "defaultPrevented", "composed", "timeStamp"]);
  class CustomEvent extends Event {
    constructor(type, init) {
      if (arguments.length < 1) throw notEnoughArguments("CustomEvent constructor", 1, 0);
      type = `${type}`;
      init = eventInitDict(init, "CustomEvent constructor");
      super(type, init);
      const s = eventStates.get(this);
      s.ifaces.CustomEvent = true;
      s.detail = init.detail === undefined ? null : init.detail;
    }
    // CustomEvent::InitCustomEvent (a Gecko-specific deprecated method)
    initCustomEvent(type, bubbles = false, cancelable = false, detail = null) {
      const s = eventState(this, "CustomEvent", "initCustomEvent");
      if (arguments.length < 1) throw new TypeError("CustomEvent.initCustomEvent: At least 1 argument required, but only 0 passed");
      if (s._dispatching) return;
      this.initEvent(type, bubbles, cancelable);
      s.detail = detail;
    }
  }
  defineEventAttributes(CustomEvent.prototype, "CustomEvent", ["detail"]);
  // Event.webidl's legacy and Gecko members (B237: YouTube's BotGuard types members of the events it
  // makes): srcElement (the target), returnValue (not canceled; setting false cancels, Event::
  // SetReturnValue), cancelBubble (the stop flag; setting true stops, Event::SetCancelBubble),
  // originalTarget and explicitOriginalTarget (the target before retargeting: the path's first node
  // while it has one), the phase constants and the legacy modifier masks, on Event and its prototype
  const stateOfEvent = (e, label) => eventState(e, "Event", label);
  for (const [key, desc] of objectEntries(objectGetOwnPropertyDescriptors({
    get srcElement() { return stateOfEvent(this, "get srcElement").target; },
    get returnValue() { return !stateOfEvent(this, "get returnValue").defaultPrevented; },
    set returnValue(v) { stateOfEvent(this, "set returnValue"); if (!v) this.preventDefault(); },
    get cancelBubble() { return stateOfEvent(this, "get cancelBubble")._stop; },
    set cancelBubble(v) { stateOfEvent(this, "set cancelBubble"); if (v) this.stopPropagation(); },
    get originalTarget() { const s = stateOfEvent(this, "get originalTarget"); return s._path.length ? s._path[0] : s.target; },
    get explicitOriginalTarget() { const s = stateOfEvent(this, "get explicitOriginalTarget"); return s._path.length ? s._path[0] : s.target; },
  }))) defineOwn(Event.prototype, key, { ...desc, enumerable: true });
  for (const [name, value] of objectEntries({ NONE: 0, CAPTURING_PHASE: 1, AT_TARGET: 2, BUBBLING_PHASE: 3, ALT_MASK: 1, CONTROL_MASK: 2, SHIFT_MASK: 4, META_MASK: 8 })) {
    for (const o of [Event, Event.prototype]) defineOwn(o, name, { value, writable: false, enumerable: true, configurable: false });
  }
  // a WebIDL interface's prototype names it for Object.prototype.toString ("[object CustomEvent]")
  for (const C of [Event, CustomEvent]) defineOwn(C.prototype, Symbol.toStringTag, { value: C.name, configurable: true });
  define(global, "Event", Event);
  define(global, "CustomEvent", CustomEvent);

  // The listeners of a target, in a property keyed by a symbol: adding it to a node's reflector
  // preserves the reflector (its addProperty hook), as a listener keeps a Gecko wrapper alive.
  // One flat array per target, four entries per listener: type, callback, flags (CAPTURE, ONCE) and
  // the window whose script added it (its incumbent global, for INCUMBENTS; undefined in a worker).
  // A Map of lists with a record per listener cost about 400 bytes a listener (1,600 listeners:
  // 0.6 MB); Gecko keeps its listeners in C++ (EventListenerManager).
  const LISTENERS = share("LISTENERS", () => Symbol("listeners"));
  // The incumbent globals of the listeners being called, innermost last, for all the runtime's
  // windows (Gecko's ScriptSettingsStack entries a CallbackObject's CallSetup pushes): the incumbent
  // of a call the listener makes with no page script in between (a bound postMessage), which
  // JS::GetScriptedCallerGlobal would answer with this dispatch code's window (bridge.js
  // postMessageFrom)
  const INCUMBENTS = share("incumbents", () => []);
  const CAPTURE = 1, ONCE = 2, HANDLER = 4, PASSIVE = 8, STRIDE = 4;
  // (only in a dispatch's copy of the list: the entry was removed after the copy was made)
  const REMOVED = 16;
  // An event handler's place in the list (GAPS B71): an entry with flag HANDLER and this marker as
  // its callback, which no page can pass to removeEventListener; dispatch runs the handler's
  // current value there. As Gecko's EventListenerManager::SetEventHandler, the first non-null value
  // adds it at the end of the list, a new value keeps its place, and null removes it
  // (RemoveEventHandler), so a handler set again after null comes after the listeners added
  // meanwhile (HTML #activate-an-event-handler, #deactivate-an-event-handler).
  const HANDLER_MARK = share("HANDLER_MARK", () => Object.freeze(objectCreate(null)));
  function placeHandler(target, type, active) {
    const list = listenersOf(target, active);
    if (!list) return;
    let i = 0;
    while (i < list.length && !(list[i] === type && list[i + 1] === HANDLER_MARK)) i += STRIDE;
    // (SetEventHandlerInternal marks a new handler passive as a listener without the option)
    if (active && i >= list.length) list.push(type, HANDLER_MARK, HANDLER | (defaultPassive(target, type) ? PASSIVE : 0), undefined);
    else if (!active && i < list.length) list.splice(i, STRIDE);
  }
  // Before a listener of `type` is added: an event handler content attribute the parser or a clone
  // gave the target, which no hook saw, takes its place first. An element's attributes predate any
  // listener; a window's handler from <body> exists only if the body was parsed before this call
  // (Gecko adds both when the parser sets the attribute).
  function placeUnseenHandler(target, type) {
    type = handlerSuffix(type);
    if (isWorker || !EVENT_ATTRIBUTE_NAMES.has(type)) return;
    const name = "on" + type, m = eventHandlers.get(target);
    if (m && m[name] !== undefined) return;
    const raw = unseenAttributeHandler(target, name);
    if (raw !== undefined) setEventHandlerOf(target, name, raw);
  }
  // window.event (nsGlobalWindowInner::GetEvent): the event a listener of this window's realm is
  // handling, set around each call (DOM #concept-event-listener-inner-invoke). Another window of the
  // runtime sets it through this realm's record (eventSwapOf), as the listener's realm need not be
  // the target's.
  let currentEvent;
  if (!isWorker) {
    ownRealm.swapEvent = event => { const old = currentEvent; currentEvent = event; return old; };
    // [Replaceable]: an assignment makes an own data property
    defineOwn(global, "event", {
      get() { return currentEvent; },
      set(value) { define(global, "event", value); defineOwn(global, "event", { enumerable: true }); },
      enumerable: true,
      configurable: true,
    });
  }
  function listenersOf(target, create) {
    if (!Object.prototype.hasOwnProperty.call(target, LISTENERS)) {
      if (!create) return null;
      define(target, LISTENERS, []);
    }
    return target[LISTENERS];
  }
  // The options argument, Web IDL's (AddEventListenerOptions or boolean): an object (a function
  // too) is the dictionary, undefined and null its defaults, anything else a boolean, the capture
  // flag. The dictionary's members are read in Web IDL's order, the inherited dictionary's first:
  // capture, then once, passive and signal. `passive` and `signal` are undefined when not given
  // (Optional<bool> and Optional<AbortSignal> not passed); a signal that is not an AbortSignal, null
  // too, is the binding's TypeError. The AbortSignal brand check is bridge.js's, which fills
  // shared.isAbortSignal (it runs after this file).
  const isDictionary = v => (typeof v === "object" && v !== null) || typeof v === "function";
  const captureOf = options => (isDictionary(options) ? !!options.capture : !!options);
  function listenerOptionsOf(options) {
    if (!isDictionary(options)) return { capture: !!options, once: false, passive: undefined, signal: undefined };
    const capture = !!options.capture, once = !!options.once, passive = options.passive, signal = options.signal;
    if (signal !== undefined) {
      const member = "EventTarget.addEventListener: 'signal' member of AddEventListenerOptions";
      if (!isDictionary(signal)) throw new TypeError(`${member} is not an object.`);
      if (typeof shared.isAbortSignal !== "function" || !shared.isAbortSignal(signal)) throw new TypeError(`${member} does not implement interface AbortSignal.`);
    }
    return { capture, once, passive: passive === undefined ? undefined : !!passive, signal };
  }
  // Gecko's MaybeMarkPassive (IsDefaultPassiveWhenOnRoot, IsRootEventTarget; DOM's "default
  // passive value"): a listener of these types without the passive option, and an event handler,
  // is passive on a window, a document, its root element or its body, as they are when it is added.
  // The touch types only with touch events (bridge.js's shared.touchEvents, as the bridge tab's
  // Firefox has them): without, Gecko's event table has no touchstart (InitializeTouchEventTable)
  // and its listeners are of an unknown type, as on desktop Firefox without a touchscreen.
  // mousewheel too: the pinned DOM Standard lists it (3ac91), though Gecko leaves it out.
  const DEFAULT_PASSIVE_TYPES = new Set(["wheel", "mousewheel", "DOMMouseScroll", "MozMousePixelScroll"]);
  const TOUCH_PASSIVE_TYPES = new Set(["touchstart", "touchmove"]);
  function defaultPassive(target, type) {
    if (isWorker) return false;
    if (!DEFAULT_PASSIVE_TYPES.has(type) && !(TOUCH_PASSIVE_TYPES.has(type) && shared.touchEvents !== false)) return false;
    if (target === global) return true;
    if (!isNode(target)) return false;
    if (target.nodeType === 9) return true;
    const doc = target.ownerDocument;
    return target === doc.documentElement || target === doc.body;
  }
  function find(list, type, callback, capture) {
    for (let i = 0; i < list.length; i += STRIDE) {
      if (list[i] === type && list[i + 1] === callback && !!(list[i + 2] & CAPTURE) === capture) return i;
    }
    return -1;
  }
  // The listeners added with a signal (GAPS B109): for a target's list, one record per such entry,
  // { type, callback, capture, unfollow }, unfollow ending its follow of the signal
  // (ListenerSignalFollower). Kept beside the list so the listeners without a signal cost nothing.
  const signalFollowers = share("listenerSignalFollowers", () => new WeakMap());
  // The dispatches in progress, innermost last: { target, type, now } with `now` invoke's copy of
  // the target's listeners of `type`.
  const dispatching = share("listenerDispatching", () => []);
  // Removes the entry at `i` of `target`'s list `list`, as EventListenerManager's
  // RemoveEventListenerInternal destroys a Listener:
  //   - its signal follower is disconnected (Listener's destructor), so an abort later removes
  //     nothing, not a listener added again with the same callback;
  //   - a dispatch in progress that has not reached it does not call it (Gecko iterates the live
  //     array; DOM's listener "removed" flag).
  function removeEntry(target, list, i) {
    const type = list[i], callback = list[i + 1], capture = !!(list[i + 2] & CAPTURE);
    list.splice(i, STRIDE);
    const followers = signalFollowers.get(list);
    if (followers) {
      const k = followers.findIndex(f => f.type === type && f.callback === callback && f.capture === capture);
      if (k >= 0) {
        followers[k].unfollow();
        followers.splice(k, 1);
        if (followers.length === 0) signalFollowers.delete(list);
      }
    }
    // (an index loop: an abort removes listeners while the page's array iterator may be replaced)
    for (let n = 0; n < dispatching.length; n++) {
      const d = dispatching[n];
      if (d.target !== target || d.type !== type) continue;
      const now = d.now;
      for (let j = 0; j < now.length; j += 3) {
        if (now[j] === callback && !!(now[j + 1] & CAPTURE) === capture) now[j + 1] |= REMOVED;
      }
    }
  }
  // addEventListener. `this` is undefined for a bare call (`addEventListener(...)` in a script): the
  // window, as in a browser, where the global's own methods do not need a receiver. In a window it is
  // called through the C++ layer's __mrtWithIncumbent, which passes first the window whose script
  // called it (CallbackObject's incumbent global, which a JS function cannot know).
  // `this` of addEventListener and removeEventListener: the global for undefined or null, else an
  // EventTarget. They check it here rather than through guardInterface, whose wrapper would come
  // between the caller and __mrtWithIncumbent and so change the listener's window.
  function targetOf(self, member) {
    const target = self ?? global;
    if (!implementsInterface(target, "EventTarget")) {
      throw new TypeError(`'${member}' called on an object that does not implement interface EventTarget.`);
    }
    return target;
  }
  function addListener(incumbent, type, callback, options) {
    targetOf(this, "addEventListener");
    if (arguments.length < 3) throw notEnoughArguments("EventTarget.addEventListener", 2, arguments.length - 1);
    // (the binding converts every argument before the call: options are read for a null callback)
    type = String(type);
    const { capture, once, passive, signal } = listenerOptionsOf(options);
    if (callback == null) return;
    // (AddEventListenerInternal: an aborted signal adds nothing)
    if (signal !== undefined && shared.abortSignalAborted(signal)) return;
    observeTransitions(type);
    const target = this ?? global;
    placeUnseenHandler(target, type);
    const list = listenersOf(target, true);
    if (find(list, type, callback, capture) < 0) {
      const passiveFlag = (passive === undefined ? defaultPassive(target, type) : passive) ? PASSIVE : 0;
      list.push(type, callback, (capture ? CAPTURE : 0) | (once ? ONCE : 0) | passiveFlag, incumbent);
      // ListenerSignalFollower: the abort removes this entry (removeEntry ends the follow first if
      // the entry goes another way)
      if (signal !== undefined) {
        const unfollow = shared.followAbort(signal, () => {
          const i = find(list, type, callback, capture);
          if (i >= 0) removeEntry(target, list, i);
        });
        let followers = signalFollowers.get(list);
        if (!followers) signalFollowers.set(list, (followers = []));
        followers.push({ type, callback, capture, unfollow });
      }
    }
    watchResize(this ?? global, type);
  }
  function removeEventListener(type, callback, options) {
    const target = targetOf(this, "removeEventListener");
    if (arguments.length < 2) throw notEnoughArguments("EventTarget.removeEventListener", 2, arguments.length);
    type = String(type);
    const capture = captureOf(options);
    const list = listenersOf(target, false);
    if (!list) return;
    const i = find(list, type, callback, capture);
    if (i >= 0) removeEntry(target, list, i);
  }
  // An exception a callback threw and nobody caught (a listener's, a timer's). In a window it is
  // reported at the window of `where`'s realm: the callback function, the listener object, or a
  // window (Web IDL's "invoke a callback function" with "report", Gecko's CallSetup with
  // eReportExceptions): its ErrorEvent, then unless cancelled the console line led by `what`
  // (__mrtReportException, bridge.js's reportUncaught). In a worker, bridge.js's worker section
  // reports it as Gecko does (setWorkerErrorReport: an ErrorEvent at the worker's global, then at its
  // Worker in the parent, WorkerErrorReport).
  let workerErrorReport = null;
  const nativeReportException = __mrtReportException;
  // The C++ layer's calls of a page's callback that report what it throws (at the callback's realm's
  // window, with the place of a thrown value that is not an Error, which a JS catch loses): a
  // listener's, in the listener's realm (Web IDL's call a user object's operation), and any other
  // (invoke a callback function). Each returns REPORTED when the callback threw.
  const callListener = __mrtCallListener, nativeInvoke = __mrtInvoke, REPORTED = objectCreate(null);
  const invokeReporting = (where, f, thisArg, args, what) =>
    workerErrorReport ? invokeCatching(where, f, thisArg, args, what) : nativeInvoke(where, f, thisArg, args, what, REPORTED);
  function invokeCatching(where, f, thisArg, args, what) {
    try {
      return reflectApply(f, thisArg, args);
    } catch (e) {
      reportException(e, what, where);
      return REPORTED;
    }
  }
  function reportException(e, what, where = global) {
    if (workerErrorReport) workerErrorReport(e);
    else nativeReportException(where, e, what);
  }
  // The runtime's own console reports (an uncaught exception, a failed load, a navigation not made):
  // written with this window's console methods as the C++ layer made them, not through the page's
  // console object, which a page may replace (Firefox's reports never pass it). The runtime's report
  // observer (__mrt.observeReports, one for all its windows: the driver's helper) is given each,
  // with its kind ("uncaught" or "console"), level, arguments and window (the one whose script it
  // was, when the runtime knows: a timer's, a listener's); it keeps nothing here.
  const nativeConsole = { error: global.console.error, warn: global.console.warn }, applyNative = reflectApply;
  function report(kind, level, args, win = global) {
    applyNative(nativeConsole[level], undefined, args);
    notifyReport(kind, level, args, win);
  }
  // Document::WarnOnceAbout(ePreventDefaultFromPassiveListener): the first preventDefault() in a
  // passive listener of this window's document (dom.properties' wording)
  let warnedPassivePreventDefault = false;
  function warnPassivePreventDefault(type) {
    if (warnedPassivePreventDefault || isWorker) return;
    warnedPassivePreventDefault = true;
    report("console", "warn", [`Ignoring \u2018preventDefault()\u2019 call on event of type \u2018${type}\u2019 from a listener registered as \u2018passive\u2019.`]);
  }
  function notifyReport(kind, level, args, win = global) {
    const observer = shared.reportObserver;
    if (typeof observer === "function") try { observer(kind, level, args, win); } catch (_) {}
  }
  // HTML's "clean up after running script" (Gecko's nsAutoMicroTask and CallbackObject::CallSetup,
  // EnterMicroTask and LeaveMicroTask): each call of page code by the runtime (a listener, a timer, a
  // script element, an observer's callback) counts in the C++ layer, and when the outermost one
  // returns there is a microtask checkpoint. So a promise callback queued in one listener of an event
  // the runtime fires runs before the next listener; in an event a script dispatches, it waits for
  // that script. The windows share the count (a script dispatching at a node in a frame is still on
  // the stack).
  const enterCallback = __mrtEnterCallback, leaveCallback = __mrtLeaveCallback;
  // A page callback whose exception goes to the caller, after the checkpoint (CallSetup's
  // eRethrowExceptions)
  function callPage(f, thisArg, args) {
    enterCallback();
    try {
      return reflectApply(f, thisArg, args);
    } finally {
      leaveCallback();
    }
  }
  // A node in a shadow tree, not the shadow root itself (nsIContent::GetEventTargetParent's
  // mItemInShadowTree, taken as the path is built: a node moved during dispatch keeps it): its
  // listeners set no window.event (WindowFromListener).
  const inShadowTree = target => isNode(target) && target.nodeType !== 11 && !!shadowHost(rootOf(target));
  // The window.event setter of a listener's window: the window of `callback`'s realm (DOM inner
  // invoke's "listener's callback's associated realm's global"; a function's own realm, seen through
  // wrappers: a bound function is the realm that called bind, not its target's), or none for a
  // listener in a shadow tree (`shadow`), in a worker, or of a realm with no window. Gecko takes the
  // listener's incumbent global instead (WindowFromListener), the window whose script added it.
  function eventSwapOf(callback, shadow) {
    if (isWorker || shadow) return undefined;
    const r = realmOf(callback);
    return (r !== null ? r : ownRealm).swapEvent;
  }
  // (`s` is the event's record, eventStates; `shadow`: the target's inShadowTree in the path)
  function invoke(target, event, s, capturePhase, shadow) {
    // (a content attribute's handler no read or listener found yet goes last)
    if (!capturePhase) placeUnseenHandler(target, s.type);
    const list = listenersOf(target, false) || [];
    // the listeners of this type when dispatch reaches the target (a copy: listeners may change it)
    const now = [];
    for (let i = 0; i < list.length; i += STRIDE) {
      if (list[i] === s.type) now.push(list[i + 1], list[i + 2], list[i + 3]);
    }
    // (no listener of the type at all, in either phase: the legacy type's, under that type)
    const legacy = !now.length && s.isTrusted ? LEGACY_EVENT_TYPES[s.type] : undefined;
    if (legacy !== undefined) {
      const type = s.type;
      s.type = legacy;
      try { invoke(target, event, s, capturePhase, shadow); } finally { s.type = type; }
      return;
    }
    s.currentTarget = target;
    // (removeEntry marks in `now` what an earlier listener removes)
    const dispatch = { target, type: s.type, now };
    dispatching.push(dispatch);
    try {
      for (let i = 0; i < now.length; i += 3) {
        if (s._stopNow) break;
        const callback = now[i], flags = now[i + 1];
        if (flags & REMOVED) continue;
        if (flags & HANDLER) {
          // (a handler runs in the bubbling and target phases only)
          if (!capturePhase) runHandler(target, event, s, eventHandlerOf(target, "on" + handlerSuffix(s.type)), !!(flags & PASSIVE), shadow);
          continue;
        }
        if (!!(flags & CAPTURE) !== capturePhase) continue;
        if (flags & ONCE) removeEventListener.call(target, s.type, callback, !!(flags & CAPTURE));
        // the listener's realm's window's event while it runs
        const swap = eventSwapOf(callback, shadow);
        const old = swap && swap(event);
        enterCallback();
        // (HandleEventSingleListener sets mInPassiveListener around the call)
        s._inPassiveListener = !!(flags & PASSIVE);
        // WidgetEvent::mFlags.mExceptionWasRaised: IndexedDB aborts a transaction on it
        INCUMBENTS.push(now[i + 2]);
        try {
          if (callListener(callback, target, event, "uncaught exception in a listener:", REPORTED) === REPORTED) s._exceptionWasRaised = true;
        } finally { INCUMBENTS.pop(); }
        s._inPassiveListener = false;
        // the checkpoint with window.event still this event (nsAutoMicroTask's scope ends before
        // HandleEventSingleListener puts the old one back)
        leaveCallback();
        if (swap) swap(old);
      }
    } finally {
      dispatching.splice(dispatching.lastIndexOf(dispatch), 1);
    }
    // A handler the runtime's own objects keep as an own data property (TextTrack's oncuechange),
    // which has no place in the list: after the listeners. Only an own property is read, so that the
    // missing-API log does not count the lookup.
    if (capturePhase === true || s._stopNow) return;
    const d = objectGetOwnPropertyDescriptor(target, "on" + s.type);
    if (d && "value" in d) runHandler(target, event, s, d.value, false, shadow);
  }
  // Calls `handler`, the current value of `target`'s handler for event `event` (record `s`), if it
  // is a function (an object is not called: JSEventHandler needs a callable); `passive`: its entry's
  // flag, under which its returning false cancels nothing either; `shadow`: as invoke's
  function runHandler(target, event, s, handler, passive, shadow) {
    if (typeof handler !== "function") return;
    s.currentTarget = target;
    // the window of the handler function's realm (a content attribute's handler: the target's;
    // a function of another window assigned to it: that window's)
    const swap = eventSwapOf(handler, shadow);
    const old = swap && swap(event);
    enterCallback();
    // an ErrorEvent at a global calls its onerror with the error's parts, and true cancels it
    // (OnErrorEventHandlerNonNull, JSEventHandler::HandleEvent); every other handler gets the event,
    // and false cancels it
    const parts = s._onErrorArgs, onError = parts && s.type === "error";
    // a window's onbeforeunload is an OnBeforeUnloadEventHandler: its result is a DOMString?, converted
    // in the call (window.event still this event); a string cancels a BeforeUnloadEvent and becomes
    // its returnValue unless one was set (JSEventHandler::HandleEvent; another event: nothing)
    const beforeUnload = s.type === "beforeunload" && !isWorker && target === global;
    const f = beforeUnload ? function () { const r = reflectApply(handler, this, arguments); return r === null || r === undefined ? null : `${r}`; } : handler;
    s._inPassiveListener = passive;
    const result = invokeReporting(handler, f, target, onError ? parts : [event], "uncaught exception in a listener:");
    if (result === REPORTED) s._exceptionWasRaised = true;
    else if (beforeUnload) {
      if (result !== null && s._beforeUnload) {
        event.preventDefault();
        if (event.returnValue === "") event.returnValue = result;
      }
    } else if (onError ? result === true : result === false) event.preventDefault();
    s._inPassiveListener = false;
    leaveCallback();
    if (swap) swap(old);
  }
  // ---- the event path across shadow trees (the DOM's dispatch; Gecko's GetEventTargetParent) ----
  const LINK_HOST = 5, LINK_ASSIGNED_SLOT = 8;
  // a worker has no nodes
  const isNode = isWorker ? () => false : n => n instanceof Node;
  const shadowHost = n => __mrtLink(n, LINK_HOST);
  const rootOf = n => n.getRootNode();
  // A is a shadow-including inclusive ancestor of B
  function shadowIncludingContains(a, b) {
    for (let n = b; n; n = n.parentNode || shadowHost(n)) if (n === a) return true;
    return false;
  }
  // retarget(A, B): A, or the host of the shadow tree that hides it from B
  function retarget(a, b) {
    for (;;) {
      if (!isNode(a)) return a;
      const root = rootOf(a);
      const host = shadowHost(root);
      if (!host || (isNode(b) && shadowIncludingContains(root, b))) return a;
      a = host;
    }
  }
  // "get the parent": a slotted node's slot, a shadow root's host (not for an event that is not
  // composed and started in that tree), the window after the document, except for a load event
  // (Document::GetEventTargetParent: load events must not propagate to the window, bug 335251)
  function parentInPath(n, event, firstRoot) {
    if (n === global) return null;
    const host = shadowHost(n);
    if (host) return !event.composed && n === firstRoot ? null : host;
    const slot = __mrtLink(n, LINK_ASSIGNED_SLOT);
    if (slot) return slot;
    const p = n.parentNode;
    if (p) return p;
    return n === document && event.type !== "load" ? global : null;
  }
  // A node in a shadow tree, the shadow root included (nsINode::IsInShadowTree)
  const isInShadowTree = n => isNode(n) && !!shadowHost(rootOf(n));
  // A node other than a document or an attribute: what retargets the relatedTarget as the path is
  // built (nsIContent::GetEventTargetParent; a document's and a window's do not)
  const isContent = n => isNode(n) && n.nodeType !== 9 && n.nodeType !== 2;
  // DOM #concept-event-dispatch as Gecko's EventDispatcher::Dispatch does it. The propagation path
  // is the target and its parents as above; `target` is retargeted against each entry. A
  // MouseEvent's or FocusEvent's relatedTarget is retargeted against each content entry (an entry
  // with none keeps the nearest inner one's), and the path ends below an entry that is its own
  // retargeted relatedTarget; nothing is dispatched when the target is (and is not the relatedTarget
  // itself). After dispatch the flags are cleared, and the target and relatedTarget are null if,
  // when the path was built, the last ones were in a shadow tree (ShouldClearTargets).
  function dispatchEvent(event) {
    if (this == null) return dispatchEvent.call(global, event);
    const s = typeof event === "object" && event !== null ? eventStates.get(event) : undefined;
    if (s === undefined) {
      throw new TypeError(arguments.length < 1 ? "EventTarget.dispatchEvent: At least 1 argument required, but only 0 passed"
        : "EventTarget.dispatchEvent: Argument 1 does not implement interface Event.");
    }
    // (NS_ERROR_DOM_INVALID_STATE_ERR, domerr.msg's text)
    if (s._dispatching || !s._initialized) throw new DOMException("An attempt was made to use an object that is not, or is no longer, usable", "InvalidStateError");
    if (s._trustedDispatch) s._trustedDispatch = false;
    else s.isTrusted = false;
    const target = this;
    const path = [target];
    const isClosedRoot = n => isNode(n) && n.nodeType === 11 && !!shadowHost(n) && n.mode === "closed";
    const closedRoot = [isClosedRoot(target)], closedSlot = [false];
    // the relatedTarget each entry set (undefined: none), when the event has one that is a node
    const hasRelated = "relatedTarget" in s, related = hasRelated ? s.relatedTarget : null;
    const relatedAt = isNode(related) ? [] : null;
    let skip = false;
    // DOM retargets the relatedTarget against any target (a window, a document, an XHR), where
    // Gecko does it for content only
    if (relatedAt) {
      const r = retarget(related, target);
      if (r === target && r !== related) skip = true;
      else relatedAt[0] = r;
    }
    if (skip) {
      // (the target cannot handle it: no path)
    } else if (isNode(target)) {
      const firstRoot = rootOf(target);
      for (let n = parentInPath(target, event, firstRoot); n; n = parentInPath(n, event, firstRoot)) {
        if (relatedAt && isContent(n)) {
          const r = retarget(related, n), known = retarget(target, path[path.length - 1]);
          if (!(isNode(known) && shadowIncludingContains(rootOf(known), n)) && n === r) break;
          relatedAt[path.length] = r;
        }
        const prev = path[path.length - 1];
        const viaSlot = !shadowHost(prev) && __mrtLink(prev, LINK_ASSIGNED_SLOT) === n;
        closedRoot.push(isClosedRoot(n));
        closedSlot.push(viaSlot && rootOf(n).mode === "closed");
        path.push(n);
      }
    } else {
      // targets that are not nodes name their parent as Gecko's GetEventTargetParent does (an
      // IndexedDB request's events go on to its transaction, then its database)
      for (let n = target; n && typeof n._eventTargetParent === "function" && (n = n._eventTargetParent()); ) path.push(n);
    }
    // the relatedTarget at entry i: the nearest one set at or inside it
    const relatedOf = i => {
      if (relatedAt) for (let j = i; j >= 0; j--) if (relatedAt[j] !== undefined) return relatedAt[j];
      return related;
    };
    const setRelated = i => { if (hasRelated) s.relatedTarget = relatedOf(i); };
    const lastTarget = skip ? target : s._legacyTarget || retarget(target, path[path.length - 1]);
    const lastRelated = skip ? related : relatedOf(path.length - 1);
    const clearTargets = isInShadowTree(lastTarget) || isInShadowTree(lastRelated);
    const shadowAt = path.map(inShadowTree);
    // each entry's retargeted target, as the path was built (DOM's shadow-adjusted target; Gecko's
    // EventTargetChainItem keeps its new target), so a listener that moves nodes changes neither
    const adjustedAt = path.map(n => retarget(target, n));
    s._dispatching = true;
    try {
      if (!skip) {
        s._path = path;
        s._closedRoot = closedRoot;
        s._closedSlot = closedSlot;
        // A host the target was retargeted to is at the target too: eventPhase 2 there in both
        // passes, and its non-capture listeners run even for a non-bubbling event (Gecko's
        // Event::EventPhase is AT_TARGET when currentTarget is target; HandleEventTargetChain runs
        // an item with a new target whether or not the event bubbles).
        for (let i = path.length - 1; i > 0 && !s._stop; i--) {
          const adjusted = adjustedAt[i];
          s.eventPhase = adjusted === path[i] ? 2 : 1;
          s.target = adjusted;
          setRelated(i);
          invoke(path[i], event, s, true, shadowAt[i]);
        }
        // At the target, its capture listeners first, then the others (Gecko's
        // HandleEventTargetChain calls the target item twice, in the capture and the bubbling phase);
        // a capture listener that stops propagation there keeps the others from running.
        if (!s._stop) {
          s.eventPhase = 2;
          s.target = s._legacyTarget || target;
          setRelated(0);
          invoke(target, event, s, true, shadowAt[0]);
          if (!s._stop) invoke(target, event, s, false, shadowAt[0]);
        }
        // A submit or reset event stops at an HTML form that is not its target, before that form's
        // listeners: a nested form's submission is not the outer form's (Gecko's
        // HTMLFormElement::WillHandleEvent; Blink does the same, the HTML text lets it bubble)
        const formEvent = s.type === "submit" || s.type === "reset";
        for (let i = 1; i < path.length && !s._stop; i++) {
          const adjusted = adjustedAt[i];
          const atTarget = adjusted === path[i];
          if (!atTarget && !s.bubbles) continue;
          if (formEvent && path[i] !== target && isNode(path[i]) && path[i] instanceof Element &&
              reflectApply(localNameOf, path[i], []) === "form" && reflectApply(namespaceOf, path[i], []) === HTML_NS) {
            s._stop = true;
            break;
          }
          s.eventPhase = atTarget ? 2 : 3;
          s.target = adjusted;
          setRelated(i);
          invoke(path[i], event, s, false, shadowAt[i]);
        }
      }
    } finally {
      s.target = clearTargets ? null : lastTarget;
      if (hasRelated) s.relatedTarget = clearTargets ? null : lastRelated;
      s.eventPhase = 0;
      s.currentTarget = null;
      s._path = [];
      s._closedRoot = [];
      s._closedSlot = [];
      s._dispatching = s._stop = s._stopNow = false;
    }
    return !s.defaultPrevented;
  }
  // The window's load event: dispatched at the window, its target the document (the legacy target
  // override; nsDocumentViewer::LoadComplete sets the event's mTarget to the document)
  function fireWindowLoad() {
    const event = new Event("load");
    eventStates.get(event)._legacyTarget = global.document;
    global.dispatchEvent(trustEvent(event));
  }
  // the window gets them through its prototype chain (Window.prototype, then EventTarget.prototype)
  // in a window the C++ layer's wrapper gives addEventListener its caller's window; a worker's
  // listeners have none
  define(EventTarget.prototype, "addEventListener", isWorker
    ? function addEventListener(type, callback) { return reflectApply(addListener, this, [undefined, ...arguments]); }
    : __mrtWithIncumbent(addListener, "addEventListener", 2));
  define(EventTarget.prototype, "removeEventListener", removeEventListener);
  // (they check `this` themselves: targetOf)
  nativeMembers.add(EventTarget.prototype.addEventListener);
  nativeMembers.add(removeEventListener);
  define(EventTarget.prototype, "dispatchEvent", dispatchEvent);

  // ---- timers, on the real clock (the driver runs them as they come due) ----

  // One clock and one queue of timers for all the runtime's windows (one event loop); each timer
  // knows its window, and a closed window's are dropped (TimeoutManager is per window in Gecko). The
  // clock: the time last read, the next timer id, the nesting level, whether the last timer run was
  // an animation frame callback, the wall-clock time it counts from, and the time spent blocked in
  // bridge requests; and the time the running task started (`taskAt`), which Element.animate's
  // timeline reads, as Gecko's document timeline reads the refresh tick's and stands still in a task.
  // (the wall clock as the runtime found it: a page may replace Date, as the replay's deterministic
  // script does)
  const wallNow = share("wallNow", () => Date.now);
  const clock = share("clock", () => ({ now: 0, next: 1, nesting: 0, ranFrame: false, realFrom: wallNow(), blocked: 0, taskAt: 0 }));
  // The time now (task 8586b, GAPS B56): the wall clock since the runtime started, less the time its
  // global waited for the bridge's answers (__mrt.bridgeTime). Firefox answers those calls in
  // process, so the bridge's slowness stays out of the page's timing; the wait is reported apart
  // (realsite's bridge_wait_ms). Never goes back.
  const clockNow = () => {
    clock.now = mathMax(clock.now, wallNow() - clock.realFrom - clock.blocked);
    return clock.now;
  };
  const timers = share("timers", () => new Map());
  // Gecko's TimeoutManager: a timeout's nesting level is its creator's plus one, up to
  // dom.clamp.timeout.nesting.level (5); from that level its delay is at least dom.min_timeout_value
  // (4 ms) (CalculateDelay); an interval's level grows with each repetition. A chain of zero-delay
  // timeouts thus moves the clock 4 ms a link from the fifth on. Not for the runtime's own tasks
  // (queueTask) or animation frames.
  const CLAMP_NESTING_LEVEL = 5, MIN_TIMEOUT_MS = 4;
  const clampedDelay = (delay, nesting) => (nesting >= CLAMP_NESTING_LEVEL ? mathMax(delay, MIN_TIMEOUT_MS) : delay);
  // Each task has a priority, Gecko's EventQueuePriority as the scheduler's tasks use it
  // (WebTaskScheduler::GetEventQueuePriority): 2 MediumHigh, 1 Normal (every other task), 0 Low.
  // Among the tasks due at one time the higher priority runs first, then the earlier `order` (the
  // id, unless the task was put back, below).
  const PRIORITY_NORMAL = 1;
  // `nested`: a timeout whose nesting level counts (setTimeout's); AbortSignal.timeout's has none
  function addTimer(callback, ms, args, repeat, timeout = false, priority = PRIORITY_NORMAL, nested = timeout) {
    const id = clock.next++;
    const nesting = nested ? (clock.nesting < CLAMP_NESTING_LEVEL ? clock.nesting + 1 : clock.nesting) : 0;
    const delay = timeout ? clampedDelay(mathMax(0, Number(ms) || 0), nesting) : mathMax(0, Number(ms) || 0);
    const now = clockNow();
    timers.set(id, { callback, args, at: now + delay, delay, every: repeat ? mathMax(delay, 1) : 0, win: global, nesting, timeout, priority, order: id });
    if (timeout && visibility.background) backgroundTimeoutAdded(id, global, now + delay);
    return id;
  }
  // A task of the runtime's own, of no window (the refresh tick; bridge.js's opens and closes of
  // root windows): it stays when the window that queued it closes, as a frame runtime's first window
  // may while the runtime runs others (GAPS B257)
  function runtimeTask(id) {
    timers.get(id).win = null;
    return id;
  }
  // A hibernated page is a background tab (SPEC decision 22, GAPS B79): `background` from
  // __mrt.hide() on, for every window of the runtime (nsDocShell::ActivenessMaybeChanged's
  // SetIsBackground). A background window's TimeoutManager has a minimum scheduling delay of
  // dom.min_background_timeout_value (1000 ms): its executor fires no sooner than 1 s after it was
  // last scheduled, and then runs, as one batch, every timeout of the window due by then that was
  // there when it started (RunTimeout's firing id). The executor is scheduled again at the hide
  // (UpdateBackgroundState), at each batch's start, and when a timeout comes due before every one
  // waiting. `gates`: by window, the earliest time its next batch may start; `batches`: by window,
  // its last batch (the time and the first timer id not in it). Budget throttling starts only 30 s
  // after load (dom.timeout.throttling_delay) and is not modelled (GAPS B120); workers are not
  // throttled on release (dom.workers.throttling.enabled is nightly only).
  const visibility = share("visibility", () => ({ background: false, gates: new WeakMap(), batches: new WeakMap() }));
  const BACKGROUND_TIMEOUT_MS = 1000;
  // this window's document's visibility state, "hidden" once the task of __mrt.windowHidden ran
  let documentHidden = false;
  if (!isWorker) defineOwn(Document.prototype, "hidden", { get() { return documentHidden; }, configurable: true, enumerable: true });
  if (!isWorker) defineOwn(Document.prototype, "visibilityState", { get() { return documentHidden ? "hidden" : "visible"; }, configurable: true, enumerable: true });
  const backgroundTimeout = t => visibility.background && t.timeout;
  // when timer `id` runs: its own time, or for a background timeout its batch's
  function dueAt(id, t) {
    if (!backgroundTimeout(t)) return t.at;
    const batch = visibility.batches.get(t.win);
    if (batch && t.at <= batch.at && id < batch.next) return batch.at;
    return mathMax(t.at, visibility.gates.get(t.win) ?? 0);
  }
  // a timeout of window `win` due at `at` was added: the executor is scheduled again, 1 s on, when
  // the timeout is due before every other one of the window (TimeoutExecutor::MaybeReschedule)
  function backgroundTimeoutAdded(id, win, at) {
    for (const [other, t] of timers) {
      if (other !== id && t.win === win && t.timeout && t.at <= at) return;
    }
    visibility.gates.set(win, clock.now + BACKGROUND_TIMEOUT_MS);
  }
  // (`aAt`, `bAt`: when each runs, dueAt)
  const runsBefore = (aAt, a, bAt, b) => aAt !== bAt ? aAt < bAt : a.priority !== b.priority ? a.priority > b.priority : a.order < b.order;
  // Timeouts wait for the scheduler's user-visible and user-blocking tasks (Gecko's
  // HasScheduledNormalOrHighPriorityWebTasks, kept by bridge.js's scheduler): in a window,
  // TimeoutManager::RunTimeout stops after a timeout while one is queued and queues itself again
  // behind them; in a worker it runs none while one is queued. Here such a timeout goes back behind
  // the tasks queued so far. A run of the executor: the timeouts due when its first ran, queued
  // before it (`run`: when and the queue order then; null once another kind of task ran).
  const webTasks = share("webTasks", () => ({ scheduled: 0, run: null }));
  const inExecutorRun = t => webTasks.run !== null && t.at <= webTasks.run.at && t.order < webTasks.run.order;
  const timeoutWaits = t => t.timeout && webTasks.scheduled > 0 && (isWorker || inExecutorRun(t));
  // after a task ran: a timeout starts a run unless it is part of the one going on
  const ranTask = t => { webTasks.run = !t.timeout ? null : inExecutorRun(t) ? webTasks.run : { at: t.at, order: clock.next }; };
  const windowClosed = win => win !== undefined && typeof __mrtWindows === "function" && __mrtWindows(5, win);

  // The refresh tick for the frames (DESIGN, "The frames' layout (S5)"). Gecko's refresh driver, on
  // each tick, runs the resize steps (a `resize` at each window whose document's size changed since
  // the last tick, PresShell::RunResizeSteps) and then flushes layout, which finds the next changes of
  // the frames' sizes. A layout read finds them too, as the parent's flush sizes the frames. Here a
  // tick is a task at the next animation frame (nextDueTimer) once it is wanted: when a resize is
  // waiting, when a cross-origin frame waits for its size, when the DOM changed since the last tick
  // and a frame window listens for `resize`, when an observe() asked for one, or when the DOM changed
  // and a document has ResizeObservers or IntersectionObservers (the layout phase is only for them: a
  // flush per tick otherwise changes nothing a page sees). The ResizeObserver loop runs after the
  // resize steps, then the intersection observations are updated. A hibernated page has no tick
  // (its documents have no PresShell, so no refresh driver) but for the cross-origin frames inserted
  // meanwhile, whose runtimes still start.
  function refreshWanted() {
    // a worker has no document to lay out
    if (isWorker || refresh.at >= 0) return false;
    if (visibility.background) return refresh.opens.length > 0;
    if (refresh.opens.length > 0 || refresh.paints.size > 0 || refresh.scrolls.length > 0 || __mrtRefresh(0)) return true;
    if (animationEvents.enabled && __mrtRefresh(1) !== animationEvents.generation) return true;
    if (animationsRunning()) return true;
    if (resizeObservers.scheduled) return true;
    if (resizeObservers.docs.some(d => d.observers.length > 0) && __mrtRefresh(1) !== resizeObservers.generation) return true;
    if (intersectionObservers.scheduled) return true;
    if (intersectionObservers.docs.some(d => d.observers.length > 0) && __mrtRefresh(1) !== intersectionObservers.generation) return true;
    return refresh.watchers > 0 && __mrtRefresh(1) !== refresh.generation;
  }
  function refreshTick() {
    refresh.at = -1;
    if (visibility.background) {
      for (const open of refresh.opens.splice(0)) open();
      return;
    }
    __mrtRefresh(3);
    // the animation timeline at the tick's time: the documents with animations restyled at it,
    // then the events of their changes of state (HTML's "update animations and send events")
    const animating = animationsRunning();
    if (refresh.watchers > 0 || animationEvents.enabled || animating) {
      if (animationEvents.enabled || animating) nativeComputed(6, null, "", String(clock.now)); else __mrtRefresh(2);
      refresh.generation = __mrtRefresh(1);
      animationEvents.generation = refresh.generation;
      dispatchAnimationEvents();
    }
    // the cross-origin frames inserted since the last tick get their size from this layout, and their
    // runtimes
    for (const open of refresh.opens.splice(0)) open();
    // the scroll steps: the scroll events posted since the last tick (PresShell::PostScrollEvent)
    for (const scroll of refresh.scrolls.splice(0)) {
      try { scroll(); } catch (e) { reportException(e, "uncaught exception in a scroll event:"); }
    }
    // the layout phase's ResizeObserver loop, document by document (a closed window's dropped)
    resizeObservers.scheduled = false;
    resizeObservers.docs = resizeObservers.docs.filter(d => !windowClosed(d.win));
    for (const d of resizeObservers.docs.slice()) {
      if (d.observers.length > 0) d.notify();
    }
    resizeObservers.generation = __mrtRefresh(1);
    // the update intersection observations steps (step 19, after the layout phase), each document
    // queueing the task that delivers its entries
    intersectionObservers.scheduled = false;
    intersectionObservers.docs = intersectionObservers.docs.filter(d => !windowClosed(d.win));
    for (const d of intersectionObservers.docs.slice()) {
      if (d.observers.length > 0) d.update();
    }
    intersectionObservers.generation = __mrtRefresh(1);
    // the paint, after the layout phase (WebGL's queued commands sent)
    const paints = [...refresh.paints];
    refresh.paints.clear();
    for (const paint of paints) {
      try { paint(); } catch (e) { reportException(e, "uncaught exception in a paint:"); }
    }
  }
  // The task due first of the runtime's dedicated workers (bridge.js's Worker, worker.rs), as one of
  // this loop's: running it runs the worker's task on the worker's thread, then hands what the worker
  // posted to the Worker object that owns it (shared.workers, by worker id). Not a timer: its id 0 is
  // never in `timers`. A worker's own global has no workers of its own (no nested workers yet).
  const workers = share("workers", () => new Map());
  function runWorkerTask(id) {
    const out = jsonParse(__mrtWorker(3, id));
    const deliver = workers.get(id);
    if (deliver) deliver(out);
  }
  function workerTask() {
    const w = !isWorker && typeof __mrtWorker === "function" ? __mrtWorker(2) : null;
    return w && { callback: runWorkerTask, args: [w[0]], at: w[1], every: 0, nesting: 0, timeout: false };
  }
  // The earliest timer due, as [id, timer, when it runs], a closed window's dropped on the way, and
  // in a hibernated page the animation frame callbacks left waiting (a document without a PresShell
  // runs none; Gecko runs them once the page is shown); a refresh tick queued first if one is
  // wanted; a worker's task when it is due before every timer. The tick is the next animation
  // frame's, after its callbacks, as Gecko's refresh driver runs them before the layout phase: now
  // when the task that just ran was one of them, else with the earliest frame callback waiting, else
  // 16 ms on.
  // The CSS animation and transition events the flushes reported since the last tick, each at its
  // target (the element; a pseudo-element's at its element, with its name as pseudoElement), as a
  // trusted TransitionEvent or AnimationEvent: Event constructed with a new.target whose prototype
  // is the window's interface prototype, its fields in its record (bridge.js), without invoking a
  // page constructor. Legacy webkit types are the dispatch's (LEGACY_EVENT_TYPES).
  function dispatchAnimationEvents() {
    const rows = nativeComputed(3, null, "", "");
    for (const [node, pseudo, type, name, elapsed] of rows) {
      if (!node || !node.isConnected) continue;
      const doc = node.ownerDocument;
      const win = doc.defaultView || (doc === global.document ? global : null);
      if (!win || windowClosed(win)) continue;
      const iface = type.startsWith("transition") ? "TransitionEvent" : "AnimationEvent";
      const proto = animationEventPrototypes.get(win)?.[iface];
      const newTarget = function () {};
      if (proto) newTarget.prototype = proto;
      // (CSS Animations and Transitions: every one bubbles and none is cancelable)
      const event = proto ? reflectConstruct(Event, [type, { bubbles: true }], newTarget) : new Event(type, { bubbles: true });
      const fields = iface === "TransitionEvent" ? { propertyName: name, elapsedTime: elapsed, pseudoElement: pseudo }
        : { animationName: name, elapsedTime: elapsed, pseudoElement: pseudo };
      // (without bridge.js, as in the bindings tests, there are no such interfaces: own fields)
      if (proto) { objectAssign(eventStates.get(event), fields); eventStates.get(event).ifaces[iface] = true; }
      else setEventFields(event, fields);
      trustEvent(event);
      try { node.dispatchEvent(event); } catch (e) { reportException(e, "uncaught exception in an animation event:"); }
    }
  }
  function nextDueTimer() {
    if (refreshWanted()) {
      let at = clock.now + 16;
      if (clock.ranFrame) at = clock.now;
      else if (!visibility.background) for (const t of timers.values()) if (t.frame && t.at < at) at = mathMax(t.at, clock.now);
      refresh.at = at;
      runtimeTask(addTimer(refreshTick, at - clock.now, [], false));
    }
    // a timeout that waits goes behind the others once (twice, the count is wrong: it runs)
    let next = null;
    const waited = new Set();
    for (;;) {
      next = null;
      for (const [id, t] of timers) {
        if (windowClosed(t.win)) { timers.delete(id); continue; }
        if (t.frame && visibility.background) continue;
        const at = dueAt(id, t);
        if (!next || runsBefore(at, t, next[2], next[1])) next = [id, t, at];
      }
      if (!next || !timeoutWaits(next[1]) || waited.has(next[0])) break;
      waited.add(next[0]);
      next[1].order = clock.next++;
    }
    // the owner's input goes ahead of a task queued before it came (queueInputTask), but not of the
    // refresh driver's (Gecko's Vsync priority is above InputHigh)
    if (next && next[1].ahead === undefined && !next[1].frame && next[1].callback !== refreshTick) {
      for (const [id, t] of timers) if (t.ahead !== undefined && next[1].order < t.ahead) { next = [id, t, t.at]; break; }
    }
    const w = workerTask();
    if (w && (!next || w.at < next[2])) return [0, w, w.at];
    return next;
  }
  // A handler that is not a function is a string (or a TrustedScript), compiled when the timer runs
  // (nsGlobalWindowInner::SetTimeoutOrInterval's string handler): checked against the document's
  // Trusted Types when it is set, evaluated in the global scope, with no second check. In a window it
  // is named after the place that set the timer, the first frame outside the glue
  // (WindowScriptTimeoutHandler::Call: its mCaller's file and line); a worker's still runs in an
  // eval.
  const timerHandler = (callback, sink) => {
    if (typeof callback === "function") return callback;
    const scope = isWorker ? "WorkerGlobalScope" : "Window";
    const code = global.__mrt.trustedTypes.compliant(callback, "TrustedScript", `${scope} ${sink}`, `${scope}.${sink}`);
    if (!isWorker) {
      const caller = String(new Error().stack).split("\n").map(f => /@(.*):(\d+):\d+$/.exec(f))
        .find(at => at && at[1] !== "bridge.js" && at[1] !== "prelude.js");
      return () => __mrtClassicScript(code, caller ? caller[1] : "", caller ? +caller[2] : 1, 0, undefined, undefined, "uncaught exception in a timer:");
    }
    return () => { global.__mrt.trustedTypes.exemptNextEval(); (0, eval)(code); };
  };
  // Where a timer's uncaught exception is reported: a page's callback at its realm's window (an
  // animation frame's: the callback its task calls, `reportAt`), a string's or the runtime's own
  // task at the timer's window
  const timerRealm = t => t.reportAt ?? (t.page && typeof t.callback === "function" ? t.callback : t.win || global);
  // a timer that calls page code (runTimers and runNextTimer count it as a callback)
  const pageTimer = id => {
    timers.get(id).page = true;
    return id;
  };
  define(global, "setTimeout", (callback, ms, ...args) => pageTimer(addTimer(timerHandler(callback, "setTimeout"), ms, args, false, true)));
  define(global, "setInterval", (callback, ms, ...args) => pageTimer(addTimer(timerHandler(callback, "setInterval"), ms, args, true, true)));
  define(global, "clearTimeout", id => { timers.delete(id); });
  define(global, "clearInterval", id => { timers.delete(id); });
  // an animation frame callback: a timer 16 ms on, marked as a frame's (the refresh tick follows it)
  define(global, "requestAnimationFrame", callback => {
    const id = pageTimer(addTimer(() => callback(clock.now), 16, [], false));
    timers.get(id).frame = true;
    if (callback !== null && (typeof callback === "object" || typeof callback === "function")) timers.get(id).reportAt = callback;
    return id;
  });
  define(global, "cancelAnimationFrame", id => { timers.delete(id); });
  define(global, "queueMicrotask", callback => { promiseResolve().then(callback); });
  define(global, "performance", { now: clockNow });

  // An interval's next run, counted from now, the time its callback runs (its nesting level up by
  // one, to the clamp level, and its delay clamped as a timeout's: TimeoutManager::RescheduleTimeout),
  // or the timer gone.
  function rescheduleOrDelete(id, t) {
    if (!t.every) {
      timers.delete(id);
      return;
    }
    if (t.timeout && t.nesting < CLAMP_NESTING_LEVEL) t.nesting += 1;
    t.at = clock.now + (t.timeout ? clampedDelay(t.every, t.nesting) : t.every);
  }

  // Timer `id`, due at `at` (nextDueTimer's), is about to run: the clock is read, and a background
  // timeout outside its window's last batch starts a new one, which schedules the window's
  // executor again 1 s on (RunTimeout's MaybeSchedule at its start).
  function startTimer(id, t, at) {
    clock.taskAt = clockNow();
    if (!backgroundTimeout(t)) return;
    const batch = visibility.batches.get(t.win);
    if (batch && t.at <= batch.at && id < batch.next) return;
    visibility.batches.set(t.win, { at, next: clock.next });
    visibility.gates.set(t.win, at + BACKGROUND_TIMEOUT_MS);
  }

  // Runs due timers in time order, then priority and queue order, until none is left due by now
  // and before `limit` ms. Returns how many callbacks ran.
  function runTimers(limit) {
    let ran = 0;
    for (;;) {
      const next = nextDueTimer();
      if (!next || next[2] > limit || next[2] > clockNow()) return ran;
      const [id, t, at] = next;
      startTimer(id, t, at);
      const nesting = t.nesting;
      rescheduleOrDelete(id, t);
      ranTask(t);
      clock.ranFrame = !!t.frame;
      ran++;
      const outer = clock.nesting;
      clock.nesting = t.timeout ? nesting : 0;
      if (t.page) enterCallback();
      if (typeof t.callback === "function") invokeReporting(timerRealm(t), t.callback, undefined, t.args, "uncaught exception in a timer:");
      if (t.page) leaveCallback();
      clock.nesting = outer;
    }
  }

  // One due timer (the earliest), for the driver's stepwise loop (Page::run_timers_stepwise): 1 if
  // one ran, 0 if none is left before `limit`. The driver waits until it is due on the clock; one run
  // sooner (a worker's, whose clock lags its page's a little) starts late on neither.
  function runNextTimer(limit) {
    const next = nextDueTimer();
    if (!next || next[2] > limit) return 0;
    const [id, t, at] = next;
    if (clock.profile) { clock.lastRun = t; clock.lastLate = clockNow() - at; }
    startTimer(id, t, at);
    const nesting = t.nesting;
    rescheduleOrDelete(id, t);
    ranTask(t);
    clock.ranFrame = !!t.frame;
    const outer = clock.nesting;
    clock.nesting = t.timeout ? nesting : 0;
    // A page's timer is a callback of its own; the runtime's own tasks are not, the page code they
    // call counts itself. Its microtasks run at the timer's nesting level (the handler's Call ends
    // with the checkpoint, before nsGlobalWindowInner::RunTimeoutHandler puts the level back), so
    // a timeout set in one is nested one deeper.
    if (t.page) enterCallback();
    if (typeof t.callback === "function") invokeReporting(timerRealm(t), t.callback, undefined, t.args, "uncaught exception in a timer:");
    if (t.page) leaveCallback();
    clock.nesting = outer;
    return 1;
  }

  // ---- CSSStyleDeclaration, CSSStyleProperties: element.style and getComputedStyle ----

  // Gecko's CSSStyleDeclaration (dom/webidl/CSSStyleDeclaration.webidl) and its generated subclass
  // CSSStyleProperties, one accessor per property name (layout/style/GenerateCSSProperties.py,
  // gen_webidl; the names are release Firefox's, glue/css_properties.js). Both element.style and
  // getComputedStyle's result are CSSStyleProperties, as in Gecko, so a page that wraps
  // CSSStyleDeclaration.prototype.setProperty (Facebook's Hyperion) sees every call made through it.
  //
  // Each object stands for a backend, Gecko's nsDOMCSSDeclaration subclass: the style attribute
  // (nsDOMCSSAttributeDeclaration) or the element's current values (nsComputedDOMStyle). The object
  // is a Proxy only for the indexed getter (`style[0]`, a legacy platform object's); every other
  // property is looked up on its target, whose prototype is CSSStyleProperties.prototype.

  // @CSS_PROPERTIES@

  const toCSS = name => (name.startsWith("--") ? name : name.replace(/[A-Z]/g, c => "-" + c.toLowerCase()));
  // the CSS name of an attribute: dashed names as they are, camelCase (cssFloat, webkitX, WebkitX,
  // MozX) as nsCSSProps::PropertyIDLName spells it
  const cssName = name => name === "cssFloat" ? "float" : /^webkit[A-Z]/.test(name) ? "-" + toCSS(name) : toCSS(name);

  const STYLE = { get: 0, priority: 1, set: 2, remove: 3, text: 4, length: 5, item: 6 };
  const COMPUTED = { value: 0, length: 1, item: 2 };
  const noModification = what => { throw new DOMException(what, "NoModificationAllowedError"); };

  // nsDOMCSSAttributeDeclaration: the element's declaration block, which the C++ layer parses and
  // serializes with Stylo (__mrtStyle, mrt_style::cssom); a change is written back to the attribute
  function inlineDeclaration(el) {
    const css = () => el.getAttribute("style") || "";
    const write = next => { if (next !== null) el.setAttribute("style", next); };
    const backend = {
      get: name => __mrtStyle(STYLE.get, css(), name, "", false),
      priority: name => __mrtStyle(STYLE.priority, css(), name, "", false),
      // nsDOMCSSDeclaration::SetProperty: an empty value removes; a priority other than "" or
      // "important" is ignored
      set(name, value, priority) {
        if (value === "") return void backend.remove(name);
        if (priority !== "" && priority.toLowerCase() !== "important") return;
        write(__mrtStyle(STYLE.set, css(), name, value, priority !== ""));
      },
      remove(name) {
        const text = css(), old = __mrtStyle(STYLE.get, text, name, "", false);
        write(__mrtStyle(STYLE.remove, text, name, "", false));
        return old;
      },
      text: () => __mrtStyle(STYLE.text, css(), "", "", false),
      setText: text => el.setAttribute("style", __mrtStyle(STYLE.text, text, "", "", false)),
      length: () => Number(__mrtStyle(STYLE.length, css(), "", "", false)),
      item: i => __mrtStyle(STYLE.item, css(), "", String(i), false),
    };
    return backend;
  }

  // nsComputedDOMStyle: a read-only declaration whose every read asks for the element's current
  // value (__mrtComputed: style and layout flushed, the value from Stylo or the frames,
  // mrt_layout's nsComputedDOMStyle). The pseudo-element is kept as given and parsed on the Rust side.
  function computedDeclaration(elt, pseudo) {
    return {
      get: name => {
        // a property an animation is changing has the animation's value (Element.animate, below)
        const animated = animatedStyle(elt, pseudo, name);
        return animated !== null ? animated : __mrtComputed(COMPUTED.value, elt, pseudo, name);
      },
      priority: () => "",
      set(name) { noModification(`Can't set value for property '${name}' in computed style`); },
      remove(name) { noModification(`Can't remove property '${name}' from computed style`); },
      text: () => "",
      setText() { noModification("Can't set cssText on computed style"); },
      length: () => Number(__mrtComputed(COMPUTED.length, null, "", "")),
      item: i => __mrtComputed(COMPUTED.item, null, "", String(i)),
    };
  }

  // the backend of each declaration object, by the object and by its Proxy's target (shared by the
  // runtime's windows, like the elements' style objects)
  const declarations = share("declarations", () => new WeakMap());
  const declarationTargets = share("declarationTargets", () => new WeakMap());
  const backendOf = (obj, what) => {
    const backend = declarations.get(obj);
    if (!backend) throw new TypeError(`'${what}' called on an object that does not implement interface CSSStyleDeclaration.`);
    return backend;
  };
  const illegalConstructor = () => { throw new TypeError("Illegal constructor."); };
  const defineInterface = (name, parent, members) => {
    const C = { [name]: function () { illegalConstructor(); } }[name];
    if (parent) {
      objectSetPrototypeOf(C, parent);
      objectSetPrototypeOf(C.prototype, parent.prototype);
    }
    // WebIDL: operations and attributes are enumerable, the constructor is not
    for (const [key, desc] of objectEntries(objectGetOwnPropertyDescriptors(members)))
      defineOwn(C.prototype, key, { ...desc, enumerable: true });
    defineOwn(C.prototype, Symbol.toStringTag, { value: name, configurable: true });
    define(global, name, C);
    return C;
  };

  const CSSStyleDeclaration = defineInterface("CSSStyleDeclaration", null, {
    get cssText() { return backendOf(this, "cssText").text(); },
    set cssText(text) { backendOf(this, "cssText").setText(String(text)); },
    get length() { return backendOf(this, "length").length(); },
    item(index) { return backendOf(this, "item").item(Number(index) >>> 0); },
    getPropertyValue(property) { return backendOf(this, "getPropertyValue").get(String(property)); },
    getPropertyPriority(property) { return backendOf(this, "getPropertyPriority").priority(String(property)); },
    setProperty(property, value, priority = "") {
      const backend = backendOf(this, "setProperty");
      backend.set(String(property), value === null ? "" : String(value), priority === null ? "" : String(priority));
    },
    removeProperty(property) { return backendOf(this, "removeProperty").remove(String(property)); },
    get parentRule() { return backendOf(this, "parentRule").parentRule || null; },
  });
  const CSSStyleProperties = defineInterface("CSSStyleProperties", CSSStyleDeclaration, {});
  // The property accessors, GetPropertyValue and SetPropertyValue by property id as the generated
  // ones call them: not through the JS-visible methods, and with no priority. 1,159 accessor pairs
  // cost about 0.46 MB a window, so they are made when the interface is first used, as Gecko makes
  // an interface's prototype on first use: the first declaration object, or the first read of the
  // CSSStyleProperties global (which then becomes a plain value).
  let accessorsMade = false;
  const makePropertyAccessors = () => {
    if (accessorsMade) return;
    accessorsMade = true;
    const proto = CSSStyleProperties.prototype;
    for (const attr of CSS_PROPERTY_ATTRIBUTES) {
      const property = cssName(attr);
      defineOwn(proto, attr, {
        get() { return backendOf(this, attr).get(property); },
        set(value) { backendOf(this, attr).set(property, value === null ? "" : String(value), ""); },
        enumerable: true,
        configurable: true,
      });
    }
  };
  defineOwn(global, "CSSStyleProperties", {
    get() { makePropertyAccessors(); define(global, "CSSStyleProperties", CSSStyleProperties); return CSSStyleProperties; },
    set(v) { define(global, "CSSStyleProperties", v); },
    configurable: true,
    enumerable: false,
  });

  // the indexed getter: `obj[i]` is item(i) while i < length, read-only
  const arrayIndex = name => typeof name === "string" && /^(0|[1-9]\d*)$/.test(name) && Number(name) < 4294967295;
  const indexed = (target, name) => {
    if (!arrayIndex(name)) return undefined;
    const backend = declarationTargets.get(target), i = Number(name);
    return i < backend.length() ? backend.item(i) : undefined;
  };
  const declarationHandler = {
    get(target, name, receiver) { return arrayIndex(name) ? indexed(target, name) : reflectGet(target, name, receiver); },
    has(target, name) { return arrayIndex(name) ? indexed(target, name) !== undefined : reflectHas(target, name); },
    getOwnPropertyDescriptor(target, name) {
      if (!arrayIndex(name)) return reflectGetOwnPropertyDescriptor(target, name);
      const value = indexed(target, name);
      return value === undefined ? undefined : { value, writable: false, enumerable: true, configurable: true };
    },
    ownKeys(target) {
      const n = declarationTargets.get(target).length(), keys = [];
      for (let i = 0; i < n; i++) keys.push(String(i));
      return keys.concat(reflectOwnKeys(target));
    },
    set(target, name, value, receiver) { return arrayIndex(name) ? false : reflectSet(target, name, value, receiver); },
    defineProperty(target, name, desc) { return arrayIndex(name) ? false : reflectDefineProperty(target, name, desc); },
    deleteProperty(target, name) { return arrayIndex(name) ? indexed(target, name) === undefined : reflectDeleteProperty(target, name); },
  };
  const makeDeclaration = backend => {
    makePropertyAccessors();
    const target = objectCreate(CSSStyleProperties.prototype);
    const obj = new Proxy(target, declarationHandler);
    declarations.set(obj, backend);
    declarationTargets.set(target, backend);
    return obj;
  };

  // ElementCSSInlineStyle: [SameObject, PutForwards=cssText] style, one object per element; HTML,
  // SVG and MathML elements include it (YouTube sets the style of its SVG icons and ad controls)
  const styles = share("styles", () => new WeakMap());
  if (!isWorker) for (const iface of [HTMLElement, global.SVGElement, global.MathMLElement]) {
    if (!iface) continue;
    defineOwn(iface.prototype, "style", {
      configurable: true,
      enumerable: true,
      get() {
        let style = styles.get(this);
        if (!style) styles.set(this, (style = makeDeclaration(inlineDeclaration(this))));
        return style;
      },
      // (PutForwards: Set(Q, "cssText", V, false), so a false [[Set]] does not throw)
      set(text) {
        const style = this.style;
        if (style === null || (typeof style !== "object" && typeof style !== "function")) throw new TypeError("Value being assigned to style is not an object.");
        reflectSet(style, "cssText", text);
      },
    });
  }

  define(global, "getComputedStyle", function getComputedStyle(elt, pseudoElt) {
    if (!(elt instanceof Element)) throw new TypeError("Window.getComputedStyle: Argument 1 does not implement interface Element.");
    const pseudo = pseudoElt === undefined || pseudoElt === null ? "" : String(pseudoElt);
    return makeDeclaration(computedDeclaration(elt, pseudo));
  });

  // ---- classList, and the ChildNode and ParentNode helpers ----

  // DOMException, as Web IDL defines it (#idl-DOMException, #es-DOMException-specialness): an
  // interface object whose [[Prototype]] is Function.prototype and a prototype object whose
  // [[Prototype]] is Error.prototype. Each instance is made by Error itself (Reflect.construct), so it
  // has [[ErrorData]] (Error.isError, the engine's Error.prototype.stack accessor) and no own
  // properties; its name and message are internal slots read by the prototype's getters, which
  // brand-check their receiver. The slots live in one WeakMap every window shares, so a frame's
  // getters accept the page's exceptions, as a platform object of another realm.
  // The error names table's legacy codes (#dfn-error-names-table).
  const DOM_EXCEPTION_CODES = { __proto__: null, IndexSizeError: 1, HierarchyRequestError: 3, WrongDocumentError: 4,
    InvalidCharacterError: 5, NoModificationAllowedError: 7, NotFoundError: 8, NotSupportedError: 9,
    InUseAttributeError: 10, InvalidStateError: 11, SyntaxError: 12, InvalidModificationError: 13, NamespaceError: 14,
    InvalidAccessError: 15, TypeMismatchError: 17, SecurityError: 18, NetworkError: 19, AbortError: 20,
    URLMismatchError: 21, QuotaExceededError: 22, TimeoutError: 23, InvalidNodeTypeError: 24, DataCloneError: 25 };
  const DOM_EXCEPTION_CONSTANTS = ["INDEX_SIZE_ERR", "DOMSTRING_SIZE_ERR", "HIERARCHY_REQUEST_ERR",
    "WRONG_DOCUMENT_ERR", "INVALID_CHARACTER_ERR", "NO_DATA_ALLOWED_ERR", "NO_MODIFICATION_ALLOWED_ERR",
    "NOT_FOUND_ERR", "NOT_SUPPORTED_ERR", "INUSE_ATTRIBUTE_ERR", "INVALID_STATE_ERR", "SYNTAX_ERR",
    "INVALID_MODIFICATION_ERR", "NAMESPACE_ERR", "INVALID_ACCESS_ERR", "VALIDATION_ERR", "TYPE_MISMATCH_ERR",
    "SECURITY_ERR", "NETWORK_ERR", "ABORT_ERR", "URL_MISMATCH_ERR", "QUOTA_EXCEEDED_ERR", "TIMEOUT_ERR",
    "INVALID_NODE_TYPE_ERR", "DATA_CLONE_ERR"];
  const domExceptionSlots = share("domExceptionSlots", () => new WeakMap());
  const ErrorConstructor = Error, reflectConstruct = Reflect.construct;
  const toDOMString = v => `${v}`; // ToString: throws on a Symbol, as Web IDL's DOMString conversion
  const exceptionSlots = (self, what) => {
    const slots = self !== null && (typeof self === "object" || typeof self === "function") ? domExceptionSlots.get(self) : undefined;
    if (!slots) throw new TypeError(`'${what}' called on an object that does not implement interface DOMException.`);
    return slots;
  };
  // Makes the instance for `new.target`: an Error object with no own properties (SpiderMonkey gives
  // each Error its own fileName, lineNumber and columnNumber; a platform object has none).
  const ERROR_OWN_PROPERTIES = ["fileName", "lineNumber", "columnNumber"];
  const newException = (newTarget, slots) => {
    const self = reflectConstruct(ErrorConstructor, [], newTarget);
    for (const key of ERROR_OWN_PROPERTIES) delete self[key];
    domExceptionSlots.set(self, slots);
    return self;
  };
  // An interface object's "prototype" and its prototype object's "constructor" (#interface-object).
  const linkInterface = (ctor, proto) => {
    defineOwn(ctor, "prototype", { value: proto, writable: false, enumerable: false, configurable: false });
    defineOwn(proto, "constructor", { value: ctor, writable: true, enumerable: false, configurable: true });
    defineOwn(proto, Symbol.toStringTag, { value: ctor.name, writable: false, enumerable: false, configurable: true });
  };
  // Reads an own accessor's getter out of an object literal, so it has the name "get <attribute>".
  const attributes = (proto, literal) => {
    for (const key of Object.keys(literal)) {
      const getter = Object.getOwnPropertyDescriptor(literal, key).get;
      defineOwn(proto, key, { get: getter, set: undefined, enumerable: true, configurable: true });
    }
  };
  const DOMException = function DOMException(message = "", name = "Error") {
    if (new.target === undefined) throw new TypeError("DOMException constructor: 'new' is required");
    return newException(new.target, { __proto__: null, message: toDOMString(message), name: toDOMString(name) });
  };
  linkInterface(DOMException, Object.create(Error.prototype));
  attributes(DOMException.prototype, {
    get name() { return exceptionSlots(this, "get name").name; },
    get message() { return exceptionSlots(this, "get message").message; },
    get code() { return DOM_EXCEPTION_CODES[exceptionSlots(this, "get code").name] || 0; },
  });
  DOM_EXCEPTION_CONSTANTS.forEach((constant, i) => {
    const desc = { value: i + 1, writable: false, enumerable: true, configurable: false };
    defineOwn(DOMException, constant, desc);
    defineOwn(DOMException.prototype, constant, desc);
  });
  define(global, "DOMException", DOMException);

  // QuotaExceededError (Web IDL #quotaexceedederror): a DOMException named "QuotaExceededError" with
  // the quota and the amount requested, each a double or null.
  const optionalDouble = (options, key) => {
    const v = options[key];
    if (v === undefined) return null;
    const d = +v;
    if (!Number.isFinite(d)) throw new TypeError(`QuotaExceededError constructor: '${key}' member of QuotaExceededErrorOptions is not a finite floating-point value.`);
    if (d < 0) throw new RangeError(`QuotaExceededError constructor: '${key}' must not be negative.`);
    return d;
  };
  const QuotaExceededError = function QuotaExceededError(message = "", options = undefined) {
    if (new.target === undefined) throw new TypeError("QuotaExceededError constructor: 'new' is required");
    message = toDOMString(message);
    if (options === null || options === undefined) options = {};
    else if (typeof options !== "object" && typeof options !== "function") throw new TypeError("QuotaExceededError constructor: Value can't be converted to a dictionary.");
    // dictionary members are read in lexicographic order (#es-dictionary)
    const quota = optionalDouble(options, "quota"), requested = optionalDouble(options, "requested");
    if (quota !== null && requested !== null && requested < quota)
      throw new RangeError("QuotaExceededError constructor: 'requested' must not be less than 'quota'.");
    return newException(new.target, { __proto__: null, message, name: "QuotaExceededError", quota, requested });
  };
  Object.setPrototypeOf(QuotaExceededError, DOMException);
  linkInterface(QuotaExceededError, Object.create(DOMException.prototype));
  const quotaSlots = (self, what) => {
    const slots = self !== null && (typeof self === "object" || typeof self === "function") ? domExceptionSlots.get(self) : undefined;
    if (!slots || !descOwn(slots, "quota")) throw new TypeError(`'${what}' called on an object that does not implement interface QuotaExceededError.`);
    return slots;
  };
  attributes(QuotaExceededError.prototype, {
    get quota() { return quotaSlots(this, "get quota").quota; },
    get requested() { return quotaSlots(this, "get requested").requested; },
  });
  define(global, "QuotaExceededError", QuotaExceededError);

  // Gecko: dom/base/nsDOMTokenList.cpp. A list reads and writes its attribute itself (`class`, not
  // `className`: a Polymer element that declares a `className` property shadows it with an accessor
  // that reads undefined, which threw in YouTube's ytd-watch-flexy.updatePageData_ and left the
  // watch page without its data). One list per element and attribute ([SameObject]). Web IDL: an
  // interface with an indexed getter and `iterable<DOMString>`, so it is a proxy whose indices are
  // read-only own properties, and forEach, keys, values, entries and @@iterator are Array.prototype's
  // (#es-iterable). `supported` is the attribute's supported tokens (lowercase), or null.
  const tokenLists = share("tokenLists", () => new WeakMap());  // element -> Map(attr -> list)
  const tokenListStates = new WeakMap();  // list -> { element, attr, supported }
  const isHTMLWhitespace = c => c === " " || c === "\t" || c === "\n" || c === "\f" || c === "\r";
  const tokenState = (self, what) => {
    const st = self !== null && typeof self === "object" ? tokenListStates.get(self) : undefined;
    if (!st) throw new TypeError(`'${what}' called on an object that does not implement interface DOMTokenList.`);
    return st;
  };
  // GetParsedAttr and RemoveDuplicates: the attribute's tokens, each once, or null without one
  const tokensOf = st => {
    const value = st.element.getAttribute(st.attr);
    if (value === null) return null;
    const tokens = [];
    for (const t of value.split(/[ \t\n\f\r]+/)) if (t && !tokens.includes(t)) tokens.push(t);
    return tokens;
  };
  const writeTokens = (st, tokens) => st.element.setAttribute(st.attr, tokens.join(" "));
  // CheckToken
  const checkToken = (token, method) => {
    if (token === "") throw new DOMException(`DOMTokenList.${method}: The empty string is not a valid token.`, "SyntaxError");
    for (const c of token) {
      if (isHTMLWhitespace(c)) throw new DOMException(`DOMTokenList.${method}: The token can not contain whitespace.`, "InvalidCharacterError");
    }
  };
  const DOMTokenList = { DOMTokenList: function () { throw new TypeError("Illegal constructor."); } }.DOMTokenList;
  for (const [key, desc] of Object.entries(Object.getOwnPropertyDescriptors({
    get length() { const t = tokensOf(tokenState(this, "get length")); return t ? t.length : 0; },
    item(index) {
      const st = tokenState(this, "item");
      if (arguments.length < 1) throw new TypeError("DOMTokenList.item: At least 1 argument required, but only 0 passed");
      const t = tokensOf(st), i = Number(index) >>> 0;
      return t && i < t.length ? t[i] : null;
    },
    contains(token) {
      const st = tokenState(this, "contains");
      if (arguments.length < 1) throw new TypeError("DOMTokenList.contains: At least 1 argument required, but only 0 passed");
      const t = tokensOf(st);
      return !!t && t.includes(String(token));
    },
    // AddInternal
    add(...tokens) {
      const st = tokenState(this, "add");
      tokens = tokens.map(String);
      for (const t of tokens) checkToken(t, "add");
      const result = tokensOf(st) || [];
      for (const t of tokens) if (!result.includes(t)) result.push(t);
      writeTokens(st, result);
    },
    // RemoveInternal: nothing is written without the attribute
    remove(...tokens) {
      const st = tokenState(this, "remove");
      tokens = tokens.map(String);
      for (const t of tokens) checkToken(t, "remove");
      const current = tokensOf(st);
      if (!current) return;
      writeTokens(st, current.filter(t => !tokens.includes(t)));
    },
    // (force is read from arguments: Web IDL's length counts the required arguments only)
    toggle(token) {
      const force = arguments[1];
      const st = tokenState(this, "toggle");
      if (arguments.length < 1) throw new TypeError("DOMTokenList.toggle: At least 1 argument required, but only 0 passed");
      token = String(token);
      checkToken(token, "toggle");
      const forceOn = force !== undefined && !!force, forceOff = force !== undefined && !force;
      const current = tokensOf(st);
      let present = !!current && current.includes(token);
      if (present) {
        if (!forceOn) { writeTokens(st, current.filter(t => t !== token)); present = false; }
      } else if (!forceOff) {
        writeTokens(st, [...(current || []), token]);
        present = true;
      }
      return present;
    },
    // Replace and ReplaceInternal: the first of the old or new token becomes the new one, the
    // attribute is not touched when the old token is absent
    replace(token, newToken) {
      const st = tokenState(this, "replace");
      if (arguments.length < 2) throw new TypeError(`DOMTokenList.replace: At least 2 arguments required, but only ${arguments.length} passed`);
      token = String(token); newToken = String(newToken);
      // both checked for the empty string before either for whitespace (DOM #dom-domtokenlist-replace)
      if (token === "" || newToken === "") throw new DOMException("DOMTokenList.replace: The empty string is not a valid token.", "SyntaxError");
      checkToken(token, "replace");
      checkToken(newToken, "replace");
      const current = tokensOf(st);
      if (!current || !current.includes(token)) return false;
      const result = [];
      let sawIt = false;
      for (const t of current) {
        if (t === token || t === newToken) {
          if (!sawIt) { sawIt = true; result.push(newToken); }
          continue;
        }
        result.push(t);
      }
      writeTokens(st, result);
      return true;
    },
    // DOM #concept-domtokenlist-validation: a TypeError without supported tokens, else the token
    // ASCII-lowercased among them
    supports(token) {
      const st = tokenState(this, "supports");
      if (arguments.length < 1) throw new TypeError("DOMTokenList.supports: At least 1 argument required, but only 0 passed");
      if (!st.supported) throw new TypeError(`DOMTokenList.supports: ${st.attr} attribute has no supported tokens`);
      return st.supported.includes(String(token).replace(/[A-Z]/g, c => c.toLowerCase()));
    },
    get value() { const st = tokenState(this, "get value"); return st.element.getAttribute(st.attr) ?? ""; },
    set value(v) { const st = tokenState(this, "set value"); st.element.setAttribute(st.attr, String(v)); },
    toString() { const st = tokenState(this, "toString"); return st.element.getAttribute(st.attr) ?? ""; },
  }))) Object.defineProperty(DOMTokenList.prototype, key, { ...desc, enumerable: true });
  for (const name of ["forEach", "keys", "values", "entries"])
    defineOwn(DOMTokenList.prototype, name, { value: Array.prototype[name], writable: true, enumerable: true, configurable: true });
  defineOwn(DOMTokenList.prototype, Symbol.iterator, { value: Array.prototype.values, writable: true, configurable: true });
  defineOwn(DOMTokenList.prototype, Symbol.toStringTag, { value: "DOMTokenList", configurable: true });
  defineOwn(DOMTokenList, "prototype", { writable: false });
  define(global, "DOMTokenList", DOMTokenList);
  const tokenIndex = k => typeof k === "string" && /^(0|[1-9][0-9]*)$/.test(k) && Number(k) < 4294967295 ? Number(k) : -1;
  const tokenAt = (list, k) => { const i = tokenIndex(k); if (i < 0) return undefined; const t = tokensOf(tokenListStates.get(list)); return t && i < t.length ? t[i] : undefined; };
  // element's list for `attr` (made on first use)
  const tokenListFor = (element, attr, supported = null) => {
    let lists = tokenLists.get(element);
    if (!lists) tokenLists.set(element, (lists = new Map()));
    let list = lists.get(attr);
    if (list) return list;
    const handler = {
      get(t, k, receiver) { return tokenIndex(k) >= 0 ? tokenAt(list, k) : reflectGet(t, k, receiver); },
      has(t, k) { return tokenIndex(k) >= 0 ? tokenAt(list, k) !== undefined : reflectHas(t, k); },
      getOwnPropertyDescriptor(t, k) {
        if (tokenIndex(k) < 0) return reflectGetOwnPropertyDescriptor(t, k);
        const value = tokenAt(list, k);
        return value === undefined ? undefined : { value, writable: false, enumerable: true, configurable: true };
      },
      ownKeys(t) {
        const n = (tokensOf(tokenListStates.get(list)) || []).length, keys = [];
        for (let i = 0; i < n; i++) keys.push(String(i));
        return keys.concat(reflectOwnKeys(t));
      },
      set(t, k, v, receiver) { return tokenIndex(k) >= 0 ? false : reflectSet(t, k, v, receiver); },
      defineProperty(t, k, desc) { return tokenIndex(k) >= 0 ? false : reflectDefineProperty(t, k, desc); },
      deleteProperty(t, k) { return tokenIndex(k) >= 0 ? tokenAt(list, k) === undefined : reflectDeleteProperty(t, k); },
    };
    list = new Proxy(objectCreate(DOMTokenList.prototype), handler);
    tokenListStates.set(list, { element, attr, supported });
    lists.set(attr, list);
    return list;
  };
  // a [PutForwards=value] DOMTokenList attribute on `proto`
  const tokenListAttribute = (proto, prop, attr, supported = null, applies = () => true) => {
    if (!proto) return;
    defineOwn(proto, prop, {
      configurable: true,
      enumerable: true,
      get() { return applies(this) ? tokenListFor(this, attr, supported) : undefined; },
      set(v) { if (applies(this)) reflectSet(tokenListFor(this, attr, supported), "value", v); },
    });
  };
  // (bridge.js's HTML attributes; __mrt does not exist yet)
  if (!isWorker) defineOwn(global, "__mrtTokenListAttribute", { value: tokenListAttribute, configurable: true });
  if (!isWorker) {
    tokenListAttribute(Element.prototype, "classList", "class");
  }
  // document.implementation (DOMImplementation, DOM #interface-domimplementation): one per document
  // ([SameObject]), whose associated document it is; the new documents are in the same arena. A
  // document it makes has the URL about:blank (bridge.js's URL getter reads DOC_ABOUT_BLANK).
  const DOMImplementation = { DOMImplementation: function () { throw new TypeError("Illegal constructor."); } }.DOMImplementation;
  // (shared by the windows: one window's method works on another's DOMImplementation)
  const implementationDocs = share("implementationDocs", () => new WeakMap()), implementations = share("implementations", () => new WeakMap());
  const doctypeTypeOf = isWorker ? null : objectGetOwnPropertyDescriptor(Node.prototype, "nodeType").get;
  const DOC_XML = 1, CT_XML = 2, CT_XHTML = 4, CT_SVG = 6, DOC_XML_INTERFACE = 16, DOC_ABOUT_BLANK = 32;
  const implementationDoc = (self, what) => {
    const doc = implementationDocs.get(self);
    if (doc === undefined) throw new TypeError(`'${what}' called on an object that does not implement interface DOMImplementation.`);
    return doc;
  };
  const requireImplArgs = (n, have, what) => {
    if (have < n) throw new TypeError(`DOMImplementation.${what}: At least ${n} argument${n > 1 ? "s" : ""} required, but only ${have} passed`);
  };
  const implementationOps = {
    createDocumentType(name, publicId, systemId) {
      const doc = implementationDoc(this, "createDocumentType");
      requireImplArgs(3, arguments.length, "createDocumentType");
      return __mrtCreateDocumentType(doc, `${name}`, `${publicId}`, `${systemId}`);
    },
    createDocument(namespace, qualifiedName, doctype = null) {
      implementationDoc(this, "createDocument");
      requireImplArgs(2, arguments.length, "createDocument");
      namespace = namespace === null || namespace === undefined ? null : `${namespace}`;
      qualifiedName = qualifiedName === null ? "" : `${qualifiedName}`;
      let isDoctype = false;
      try { isDoctype = doctypeTypeOf.call(doctype) === 10; } catch (e) {}
      if (doctype !== null && doctype !== undefined && !isDoctype) {
        throw new TypeError("DOMImplementation.createDocument: Argument 3 is not an object.");
      }
      const type = namespace === "http://www.w3.org/1999/xhtml" ? CT_XHTML : namespace === "http://www.w3.org/2000/svg" ? CT_SVG : CT_XML;
      const doc = __mrtNewDocument(DOC_XML | type | DOC_XML_INTERFACE | DOC_ABOUT_BLANK, implementationDocs.get(this));
      // the internal createElementNS steps first: their errors leave the doctype where it was
      const element = qualifiedName === "" ? null : xmlDom.createElementNS.call(doc, namespace, qualifiedName);
      if (doctype !== null && doctype !== undefined) xmlDom.appendChild.call(doc, doctype);
      if (element !== null) xmlDom.appendChild.call(doc, element);
      return doc;
    },
    createHTMLDocument() {
      return __mrtCreateHTMLDocument(arguments[0], implementationDoc(this, "createHTMLDocument"));
    },
    hasFeature() {
      implementationDoc(this, "hasFeature");
      return true;
    },
  };
  for (const name of reflectOwnKeys(implementationOps)) {
    defineOwn(DOMImplementation.prototype, name, { __proto__: null, value: implementationOps[name], writable: true, configurable: true, enumerable: true });
  }
  defineOwn(DOMImplementation.prototype, Symbol.toStringTag, { value: "DOMImplementation", configurable: true });
  if (!isWorker) defineOwn(Document.prototype, "implementation", {
    configurable: true, enumerable: true,
    get: { implementation() {
      if (!(this instanceof Document)) throw new TypeError("'get implementation' called on an object that does not implement interface Document.");
      let impl = implementations.get(this);
      if (impl === undefined) {
        impl = objectCreate(DOMImplementation.prototype);
        implementations.set(this, impl);
        implementationDocs.set(impl, this);
      }
      return impl;
    } }.implementation,
  });
  defineOwn(DOMImplementation, "prototype", { writable: false, enumerable: false, configurable: false });
  define(global, "DOMImplementation", DOMImplementation);
  // DOMParser (dom/base/DOMParser.cpp): text/html into a new document, scripts not run and no
  // declarative shadow roots; the XML types into an XMLDocument by mrt-dom's XML parser (its error
  // document when the string is not well-formed, with the page's URL as its location).
  class DOMParser {
    constructor() { brand(this, DOMParser); }
    parseFromString(str, type) {
      type = String(type);
      if (!["text/html", "text/xml", "application/xml", "application/xhtml+xml", "image/svg+xml"].includes(type)) {
        throw new TypeError(`DOMParser.parseFromString: '${type}' (value of argument 2) is not a valid value for enumeration SupportedType.`);
      }
      const doc = type === "text/html" ? __mrtParseDocument(String(str)) : __mrtParseXML(String(str), type, global.document.URL, false);
      preventExecution(doc);
      return doc;
    }
  }
  define(global, "DOMParser", DOMParser);

  // The DOM methods createDocument builds with, taken before the page can replace them.
  const xmlDom = isWorker ? null : {
    createElementNS: Document.prototype.createElementNS, appendChild: Node.prototype.appendChild,
  };

  // Interfaces made on first use, as a Firefox window makes its interface objects (its resolve hook,
  // WebIDLGlobalNameHash): a page that never names them pays nothing for them (GAPS D9). The names
  // are on the global from the start (`in` and `typeof` see them); reading one runs `make`, which
  // defines the whole group.
  // the lazy globals whose constructors register their objects (brand), for their receiver checks
  const GUARDED_LAZY_INTERFACES = {
    __proto__: null, Animation: true, KeyframeEffect: true, ByteLengthQueuingStrategy: true, CountQueuingStrategy: true,
    ReadableStream: true, ReadableStreamDefaultController: true, ReadableStreamDefaultReader: true, TextDecoder: true,
    TextEncoder: true, TransformStreamDefaultController: true, WritableStream: true, WritableStreamDefaultController: true,
    WritableStreamDefaultWriter: true,
  };
  // `guarded`: more names whose members are guarded once made (bridge.js's GUARDED_INTERFACES).
  // Returns the maker, which a caller runs itself when something other than a name needs the group.
  const lazyGlobals = (names, make, guarded = []) => {
    let made = false;
    // the members of those whose objects are registered (GUARDED_LAZY_INTERFACES) are guarded once made
    const ensure = () => {
      if (made) return;
      made = true;
      make();
      for (const name of names) {
        const C = GUARDED_LAZY_INTERFACES[name] === true || guarded.includes(name) ? global[name] : undefined;
        if (typeof C === "function" && C.prototype) guardInterface(C.prototype, name);
        const d = objectGetOwnPropertyDescriptor(global, name);
        if (d !== undefined && typeof d.value === "function" && nameInterface(d.value) !== d.value) replaceInterfaceObjects(global);
      }
    };
    for (const name of names) {
      ownRealm.lazy[name] = ensure;
      defineOwn(global, name, {
        configurable: true,
        enumerable: false,
        get() { ensure(); return global[name]; },
        set(v) { ensure(); define(global, name, v); },
      });
    }
    return ensure;
  };

  lazyGlobals(["ReadableStream", "ReadableStreamDefaultReader", "ReadableStreamDefaultController", "WritableStream",
    "WritableStreamDefaultWriter", "WritableStreamDefaultController", "TransformStream", "TransformStreamDefaultController",
    "CountQueuingStrategy", "ByteLengthQueuingStrategy", "TextEncoder", "TextDecoder", "TextDecoderStream", "TextEncoderStream",
    "CompressionStream", "DecompressionStream"], () => {
    // ---- streams (dom/streams, the WHATWG Streams standard) ----
    //
    // ReadableStream with its default controller and reader, WritableStream, TransformStream, pipes,
    // tee and async iteration, by the standard's algorithms (Gecko's dom/streams follows them with
    // the same names). Not built (GAPS B27): byte streams and BYOB readers, abort signals on pipes,
    // and backpressure between a transform's two sides (a write goes straight to the transform).
    const streamError = msg => new TypeError(msg);
    const settled = p => { p.catch(() => {}); return p; };
    const newPromise = () => { let resolve, reject; const promise = new Promise((a, b) => { resolve = a; reject = b; }); return { promise, resolve, reject }; };
    const sizeOf = strategy => (strategy && typeof strategy.size === "function" ? strategy.size : () => 1);
    const highWaterMark = (strategy, d) => {
      const h = strategy && strategy.highWaterMark !== undefined ? Number(strategy.highWaterMark) : d;
      if (numberIsNaN(h) || h < 0) throw new RangeError("Invalid highWaterMark");
      return h;
    };

    // ReadableStreamClose, ReadableStreamError
    function readableStreamClose(stream) {
      stream._state = "closed";
      const reader = stream._reader;
      if (!reader) return;
      reader._closed.resolve(undefined);
      for (const r of reader._readRequests.splice(0)) r.close();
    }
    function readableStreamError(stream, e) {
      stream._state = "errored";
      stream._storedError = e;
      const reader = stream._reader;
      if (!reader) return;
      reader._closed.reject(e);
      settled(reader._closed.promise);
      for (const r of reader._readRequests.splice(0)) r.error(e);
    }
    // ReadableStreamCancel
    function readableStreamCancel(stream, reason) {
      stream._disturbed = true;
      if (stream._state === "closed") return promiseResolve(undefined);
      if (stream._state === "errored") return promiseReject(stream._storedError);
      readableStreamClose(stream);
      return stream._controller._cancelSteps(reason).then(() => undefined);
    }

    class ReadableStreamDefaultController {
      constructor(stream, source, strategy) {
        brand(this, ReadableStreamDefaultController);
        this._stream = stream;
        this._source = source;
        this._queue = [];
        this._queueTotalSize = 0;
        this._strategySize = sizeOf(strategy);
        this._strategyHWM = highWaterMark(strategy, 1);
        this._started = this._pulling = this._pullAgain = this._closeRequested = false;
      }
      get desiredSize() {
        const state = this._stream._state;
        return state === "errored" ? null : state === "closed" ? 0 : this._strategyHWM - this._queueTotalSize;
      }
      _canCloseOrEnqueue() { return !this._closeRequested && this._stream._state === "readable"; }
      close() {
        if (!this._canCloseOrEnqueue()) throw streamError("ReadableStreamDefaultController.close: The stream is not in a state that permits close");
        this._closeRequested = true;
        if (this._queue.length === 0) { this._clearAlgorithms(); readableStreamClose(this._stream); }
      }
      enqueue(chunk) {
        if (!this._canCloseOrEnqueue()) throw streamError("ReadableStreamDefaultController.enqueue: Enqueue is not permitted");
        const reader = this._stream._reader;
        if (reader && reader._readRequests.length > 0) {
          reader._readRequests.shift().chunk(chunk);
        } else {
          let size;
          try { size = this._strategySize(chunk); } catch (e) { this._error(e); throw e; }
          this._queue.push({ value: chunk, size });
          this._queueTotalSize += size;
        }
        this._callPullIfNeeded();
      }
      error(e) { this._error(e); }
      _error(e) {
        if (this._stream._state !== "readable") return;
        this._queue = [];
        this._queueTotalSize = 0;
        this._clearAlgorithms();
        readableStreamError(this._stream, e);
      }
      _clearAlgorithms() { this._source = {}; }
      _shouldCallPull() {
        if (!this._canCloseOrEnqueue() || !this._started) return false;
        const reader = this._stream._reader;
        if (reader && reader._readRequests.length > 0) return true;
        return this.desiredSize > 0;
      }
      _callPullIfNeeded() {
        if (!this._shouldCallPull()) return;
        if (this._pulling) { this._pullAgain = true; return; }
        this._pulling = true;
        const source = this._source;
        let result;
        try { result = typeof source.pull === "function" ? source.pull.call(source, this) : undefined; } catch (e) { this._error(e); return; }
        promiseResolve(result).then(() => {
          this._pulling = false;
          if (this._pullAgain) { this._pullAgain = false; this._callPullIfNeeded(); }
        }, e => this._error(e));
      }
      _start() {
        const source = this._source;
        let result;
        try { result = typeof source.start === "function" ? source.start.call(source, this) : undefined; } catch (e) { this._error(e); throw e; }
        promiseResolve(result).then(() => { this._started = true; this._callPullIfNeeded(); }, e => this._error(e));
      }
      _cancelSteps(reason) {
        this._queue = [];
        this._queueTotalSize = 0;
        const source = this._source;
        let result;
        try { result = typeof source.cancel === "function" ? source.cancel.call(source, reason) : undefined; } catch (e) { return promiseReject(e); }
        this._clearAlgorithms();
        return promiseResolve(result);
      }
      _pullSteps(readRequest) {
        if (this._queue.length > 0) {
          const { value, size } = this._queue.shift();
          this._queueTotalSize = mathMax(0, this._queueTotalSize - size);
          if (this._closeRequested && this._queue.length === 0) { this._clearAlgorithms(); readableStreamClose(this._stream); }
          else this._callPullIfNeeded();
          readRequest.chunk(value);
        } else {
          this._stream._reader._readRequests.push(readRequest);
          this._callPullIfNeeded();
        }
      }
    }

    class ReadableStreamDefaultReader {
      constructor(stream) {
        brand(this, ReadableStreamDefaultReader);
        if (!(stream instanceof ReadableStream)) throw streamError("ReadableStreamDefaultReader constructor: Argument 1 does not implement interface ReadableStream.");
        if (stream._reader) throw streamError("ReadableStreamDefaultReader constructor: Cannot create a new reader for a readable stream already locked by another reader.");
        this._stream = stream;
        this._readRequests = [];
        stream._reader = this;
        this._closed = newPromise();
        if (stream._state === "closed") this._closed.resolve(undefined);
        else if (stream._state === "errored") { this._closed.reject(stream._storedError); settled(this._closed.promise); }
      }
      get closed() { return this._closed.promise; }
      read() {
        const stream = this._stream;
        if (!stream) return promiseReject(streamError("ReadableStreamDefaultReader.read: Reader is released"));
        stream._disturbed = true;
        if (stream._state === "closed") return promiseResolve({ done: true, value: undefined });
        if (stream._state === "errored") return promiseReject(stream._storedError);
        return new Promise((resolve, reject) => stream._controller._pullSteps({
          chunk: value => resolve({ done: false, value }),
          close: () => resolve({ done: true, value: undefined }),
          error: reject,
        }));
      }
      cancel(reason) {
        if (!this._stream) return promiseReject(streamError("ReadableStreamDefaultReader.cancel: Reader is released"));
        return readableStreamCancel(this._stream, reason);
      }
      releaseLock() {
        const stream = this._stream;
        if (!stream) return;
        const e = streamError("Releasing lock");
        if (stream._state === "readable") this._closed.reject(e);
        else this._closed = { promise: promiseReject(e) };
        settled(this._closed.promise);
        for (const r of this._readRequests.splice(0)) r.error(e);
        stream._reader = null;
        this._stream = null;
      }
    }

    class ReadableStream {
      constructor(source = undefined, strategy = {}) {
        brand(this, ReadableStream);
        if (source === null) throw streamError("ReadableStream constructor: Value can't be converted to a dictionary.");
        source = source === undefined ? {} : source;
        if (source.type !== undefined && String(source.type) === "bytes") global.__mrt.stub("ReadableStream(bytes)");
        this._state = "readable";
        this._reader = null;
        this._storedError = undefined;
        this._disturbed = false;
        this._controller = new ReadableStreamDefaultController(this, source, strategy);
        this._controller._start();
      }
      get locked() { return !!this._reader; }
      getReader(options = {}) {
        if (options && options.mode !== undefined) {
          if (String(options.mode) !== "byob") throw streamError("ReadableStream.getReader: 'mode' member of ReadableStreamGetReaderOptions is not a valid value.");
          throw streamError("ReadableStream.getReader: Cannot get a BYOB reader for a stream that is not a byte stream.");
        }
        return new ReadableStreamDefaultReader(this);
      }
      cancel(reason) {
        if (this._reader) return promiseReject(streamError("ReadableStream.cancel: Cannot cancel a stream locked by a reader."));
        return readableStreamCancel(this, reason);
      }
      pipeThrough(transform, options = {}) {
        if (this._reader) throw streamError("ReadableStream.pipeThrough: Cannot pipe from a locked stream.");
        if (transform.writable._writer) throw streamError("ReadableStream.pipeThrough: Cannot pipe to a locked stream.");
        settled(readableStreamPipeTo(this, transform.writable, options));
        return transform.readable;
      }
      pipeTo(dest, options = {}) {
        if (this._reader) return promiseReject(streamError("ReadableStream.pipeTo: Cannot pipe from a locked stream."));
        if (!(dest instanceof WritableStream)) return promiseReject(streamError("ReadableStream.pipeTo: Argument 1 does not implement interface WritableStream."));
        if (dest._writer) return promiseReject(streamError("ReadableStream.pipeTo: Cannot pipe to a locked stream."));
        return readableStreamPipeTo(this, dest, options);
      }
      // ReadableStreamDefaultTee: both branches get every chunk; a branch's pull reads from the source
      tee() {
        const reader = this.getReader();
        let reading = false, canceled1 = false, canceled2 = false, reason1, reason2, branch1, branch2;
        const cancelDone = newPromise();
        const pull = () => {
          if (reading) return promiseResolve();
          reading = true;
          reader.read().then(({ value, done }) => {
            reading = false;
            if (done) {
              if (!canceled1) branch1._controller.close();
              if (!canceled2) branch2._controller.close();
              cancelDone.resolve(undefined);
              return;
            }
            if (!canceled1) branch1._controller.enqueue(value);
            if (!canceled2) branch2._controller.enqueue(value);
          }, () => { reading = false; });
          return promiseResolve();
        };
        const cancel = which => reason => {
          if (which === 1) { canceled1 = true; reason1 = reason; } else { canceled2 = true; reason2 = reason; }
          if (canceled1 && canceled2) cancelDone.resolve(readableStreamCancel(this, [reason1, reason2]));
          return cancelDone.promise;
        };
        branch1 = new ReadableStream({ pull, cancel: cancel(1) });
        branch2 = new ReadableStream({ pull, cancel: cancel(2) });
        reader.closed.catch(e => { branch1._controller._error(e); branch2._controller._error(e); cancelDone.resolve(undefined); });
        return [branch1, branch2];
      }
      values(options = {}) {
        const reader = this.getReader();
        const preventCancel = !!(options && options.preventCancel);
        const iterator = {
          next() {
            if (!reader._stream) return promiseResolve({ value: undefined, done: true });
            return reader.read().then(r => { if (r.done) reader.releaseLock(); return r; }, e => { reader.releaseLock(); throw e; });
          },
          return(value) {
            if (!reader._stream) return promiseResolve({ value, done: true });
            if (!preventCancel) {
              const p = reader.cancel(value);
              reader.releaseLock();
              return p.then(() => ({ value, done: true }));
            }
            reader.releaseLock();
            return promiseResolve({ value, done: true });
          },
          [Symbol.asyncIterator]() { return this; },
        };
        return iterator;
      }
      [Symbol.asyncIterator](options) { return this.values(options); }
      static from(iterable) {
        const it = iterable[Symbol.asyncIterator] ? iterable[Symbol.asyncIterator]() : iterable[Symbol.iterator]();
        return new ReadableStream({
          pull: c => promiseResolve(it.next()).then(r => (r.done ? c.close() : c.enqueue(r.value))),
          cancel: reason => (typeof it.return === "function" ? promiseResolve(it.return(reason)).then(() => undefined) : undefined),
        }, { highWaterMark: 0 });
      }
    }

    // ReadableStreamPipeTo, one chunk at a time
    function readableStreamPipeTo(source, dest, options) {
      const preventClose = !!options.preventClose, preventAbort = !!options.preventAbort, preventCancel = !!options.preventCancel;
      const reader = source.getReader();
      const writer = dest.getWriter();
      source._disturbed = true;
      const done = () => { writer.releaseLock(); reader.releaseLock(); };
      const step = () => reader.read().then(({ value, done: end }) => {
        if (end) return preventClose ? undefined : writer.close();
        return writer.write(value).then(step, e => { if (!preventCancel) settled(reader.cancel(e)); throw e; });
      }, e => { if (!preventAbort) settled(writer.abort(e)); throw e; });
      return step().then(() => { done(); }, e => { done(); throw e; });
    }

    class WritableStreamDefaultController {
      constructor(stream, sink, strategy) {
        brand(this, WritableStreamDefaultController);
        this._stream = stream;
        this._sink = sink;
        this._queue = [];
        this._queueTotalSize = 0;
        this._strategySize = sizeOf(strategy);
        this._strategyHWM = highWaterMark(strategy, 1);
        this._started = false;
        this._abortController = global.AbortController ? new global.AbortController() : null;
      }
      get signal() { return this._abortController ? this._abortController.signal : undefined; }
      error(e) { if (this._stream._state === "writable") writableStreamError(this._stream, e); }
      get _desiredSize() { return this._strategyHWM - this._queueTotalSize; }
      // WritableStreamDefaultControllerAdvanceQueueIfNeeded: one write or the close at a time
      _advance() {
        const stream = this._stream;
        if (!this._started || stream._inFlight || stream._state === "errored" || this._queue.length === 0) return;
        const item = this._queue.shift();
        const sink = this._sink;
        stream._inFlight = item;
        let result;
        try {
          result = item.close ? (typeof sink.close === "function" ? sink.close.call(sink) : undefined)
            : (typeof sink.write === "function" ? sink.write.call(sink, item.chunk, this) : undefined);
        } catch (e) { result = promiseReject(e); }
        promiseResolve(result).then(() => {
          stream._inFlight = null;
          if (!item.close) this._queueTotalSize = mathMax(0, this._queueTotalSize - item.size);
          item.promise.resolve(undefined);
          if (item.close) {
            stream._state = "closed";
            if (stream._writer) stream._writer._closed.resolve(undefined);
            return;
          }
          this._advance();
        }, e => {
          stream._inFlight = null;
          item.promise.reject(e);
          writableStreamError(stream, e);
        });
      }
    }
    function writableStreamError(stream, e) {
      if (stream._state === "errored") return;
      stream._state = "errored";
      stream._storedError = e;
      const c = stream._controller;
      for (const item of c._queue.splice(0)) { item.promise.reject(e); settled(item.promise.promise); }
      if (stream._writer) { stream._writer._closed.reject(e); settled(stream._writer._closed.promise); }
    }

    class WritableStreamDefaultWriter {
      constructor(stream) {
        brand(this, WritableStreamDefaultWriter);
        if (stream._writer) throw streamError("WritableStreamDefaultWriter constructor: Cannot create a new writer for a writable stream already locked by another writer.");
        this._stream = stream;
        stream._writer = this;
        this._closed = newPromise();
        if (stream._state === "closed") this._closed.resolve(undefined);
        else if (stream._state === "errored") { this._closed.reject(stream._storedError); settled(this._closed.promise); }
      }
      get closed() { return this._closed.promise; }
      get ready() { return this._stream && this._stream._state === "errored" ? promiseReject(this._stream._storedError) : promiseResolve(undefined); }
      get desiredSize() {
        if (!this._stream) throw streamError("WritableStreamDefaultWriter.desiredSize: Writer is released");
        const s = this._stream;
        return s._state === "errored" ? null : s._state === "closed" ? 0 : s._controller._desiredSize;
      }
      write(chunk) {
        const stream = this._stream;
        if (!stream) return promiseReject(streamError("WritableStreamDefaultWriter.write: Writer is released"));
        if (stream._state === "errored") return promiseReject(stream._storedError);
        if (stream._state !== "writable" || stream._closeRequested) return promiseReject(streamError("WritableStreamDefaultWriter.write: Cannot write to a closing or closed stream"));
        const c = stream._controller;
        let size;
        try { size = c._strategySize(chunk); } catch (e) { writableStreamError(stream, e); return promiseReject(e); }
        const promise = newPromise();
        c._queue.push({ chunk, size, promise });
        c._queueTotalSize += size;
        c._advance();
        return promise.promise;
      }
      close() {
        const stream = this._stream;
        if (!stream) return promiseReject(streamError("WritableStreamDefaultWriter.close: Writer is released"));
        return writableStreamClose(stream);
      }
      abort(reason) {
        if (!this._stream) return promiseReject(streamError("WritableStreamDefaultWriter.abort: Writer is released"));
        return writableStreamAbort(this._stream, reason);
      }
      releaseLock() {
        const stream = this._stream;
        if (!stream) return;
        const e = streamError("Releasing lock");
        this._closed = { promise: promiseReject(e) };
        settled(this._closed.promise);
        stream._writer = null;
        this._stream = null;
      }
    }
    function writableStreamClose(stream) {
      if (stream._state !== "writable" || stream._closeRequested) return promiseReject(streamError("Cannot close a stream that is closing, closed or errored"));
      stream._closeRequested = true;
      const promise = newPromise();
      stream._controller._queue.push({ close: true, size: 0, promise });
      stream._controller._advance();
      return promise.promise;
    }
    function writableStreamAbort(stream, reason) {
      if (stream._state === "closed" || stream._state === "errored") return promiseResolve(undefined);
      const c = stream._controller;
      if (c._abortController) c._abortController.abort(reason);
      const sink = c._sink;
      writableStreamError(stream, reason);
      let result;
      try { result = typeof sink.abort === "function" ? sink.abort.call(sink, reason) : undefined; } catch (e) { return promiseReject(e); }
      return promiseResolve(result).then(() => undefined);
    }

    class WritableStream {
      constructor(sink = undefined, strategy = {}) {
        brand(this, WritableStream);
        if (sink === null) throw streamError("WritableStream constructor: Value can't be converted to a dictionary.");
        sink = sink === undefined ? {} : sink;
        this._state = "writable";
        this._writer = null;
        this._inFlight = null;
        this._closeRequested = false;
        this._storedError = undefined;
        const c = this._controller = new WritableStreamDefaultController(this, sink, strategy);
        let result;
        try { result = typeof sink.start === "function" ? sink.start.call(sink, c) : undefined; } catch (e) { writableStreamError(this, e); throw e; }
        promiseResolve(result).then(() => { c._started = true; c._advance(); }, e => writableStreamError(this, e));
      }
      get locked() { return !!this._writer; }
      getWriter() { return new WritableStreamDefaultWriter(this); }
      close() {
        if (this._writer) return promiseReject(streamError("WritableStream.close: Cannot close a stream locked by a writer."));
        return writableStreamClose(this);
      }
      abort(reason) {
        if (this._writer) return promiseReject(streamError("WritableStream.abort: Cannot abort a stream locked by a writer."));
        return writableStreamAbort(this, reason);
      }
    }

    class TransformStreamDefaultController {
      constructor(readableController, stream) { brand(this, TransformStreamDefaultController); this._rc = readableController; this._stream = stream; }
      get desiredSize() { return this._rc.desiredSize; }
      enqueue(chunk) { this._rc.enqueue(chunk); }
      error(e) { this._rc._error(e); writableStreamError(this._stream.writable, e); }
      terminate() {
        if (this._rc._canCloseOrEnqueue()) this._rc.close();
        writableStreamError(this._stream.writable, streamError("The transform stream was terminated"));
      }
    }
    class TransformStream {
      constructor(transformer = undefined, writableStrategy = {}, readableStrategy = { highWaterMark: 0 }) {
        if (transformer === null) throw streamError("TransformStream constructor: Value can't be converted to a dictionary.");
        transformer = transformer === undefined ? {} : transformer;
        let rc;
        this.readable = new ReadableStream({
          start: c => { rc = c; },
          cancel: reason => (typeof transformer.cancel === "function" ? transformer.cancel.call(transformer, reason) : writableStreamError(this.writable, reason)),
        }, readableStrategy);
        const controller = new TransformStreamDefaultController(rc, this);
        let started;
        try { started = typeof transformer.start === "function" ? transformer.start.call(transformer, controller) : undefined; } catch (e) { started = promiseReject(e); }
        this.writable = new WritableStream({
          start: () => started,
          // a transform that throws or rejects errors both sides (PerformTransform's TransformStreamError)
          write: chunk => {
            let result;
            try {
              result = promiseResolve(typeof transformer.transform === "function" ? transformer.transform.call(transformer, chunk, controller) : controller.enqueue(chunk));
            } catch (e) {
              result = promiseReject(e);
            }
            return result.catch(e => { rc._error(e); throw e; });
          },
          close: () => {
            let result;
            try { result = promiseResolve(typeof transformer.flush === "function" ? transformer.flush.call(transformer, controller) : undefined); } catch (e) { result = promiseReject(e); }
            return result.then(() => { if (rc._canCloseOrEnqueue()) rc.close(); }, e => { rc._error(e); throw e; });
          },
          abort: reason => { rc._error(reason); },
        }, writableStrategy);
      }
    }
    class CountQueuingStrategy {
      constructor({ highWaterMark: h }) { brand(this, CountQueuingStrategy); this.highWaterMark = Number(h); }
      get size() { return () => 1; }
    }
    class ByteLengthQueuingStrategy {
      constructor({ highWaterMark: h }) { brand(this, ByteLengthQueuingStrategy); this.highWaterMark = Number(h); }
      get size() { return chunk => chunk.byteLength; }
    }
    // for bridge.js's Response, which takes a stream as its body (no stream exists before this runs)
    global.__mrt.isReadableStream = v => v instanceof ReadableStream;
    for (const c of [ReadableStream, ReadableStreamDefaultReader, ReadableStreamDefaultController, WritableStream,
      WritableStreamDefaultWriter, WritableStreamDefaultController, TransformStream, TransformStreamDefaultController,
      CountQueuingStrategy, ByteLengthQueuingStrategy]) {
      define(global, c.name, c);
    }

    // ---- TextEncoder, TextDecoder and their streams (dom/encoding), UTF-8 only ----
    //
    // Firefox decodes every label encoding_rs knows; here every label decodes as UTF-8 (GAPS B27).
    // The decoder follows the Encoding standard's UTF-8 decoder: U+FFFD for each maximal invalid
    // subpart (or a TypeError when `fatal`), the BOM dropped unless `ignoreBOM`, and with `stream` an
    // incomplete sequence at the end kept for the next call.
    const utf8Encode = str => {
      const out = [];
      for (let i = 0; i < str.length; i++) {
        let c = str.charCodeAt(i);
        if (c >= 0xd800 && c <= 0xdbff && i + 1 < str.length) {
          const d = str.charCodeAt(i + 1);
          if (d >= 0xdc00 && d <= 0xdfff) { c = 0x10000 + ((c - 0xd800) << 10) + (d - 0xdc00); i++; }
        }
        if (c >= 0xd800 && c <= 0xdfff) c = 0xfffd;
        if (c < 0x80) out.push(c);
        else if (c < 0x800) out.push(0xc0 | (c >> 6), 0x80 | (c & 63));
        else if (c < 0x10000) out.push(0xe0 | (c >> 12), 0x80 | ((c >> 6) & 63), 0x80 | (c & 63));
        else out.push(0xf0 | (c >> 18), 0x80 | ((c >> 12) & 63), 0x80 | ((c >> 6) & 63), 0x80 | (c & 63));
      }
      return new Uint8Array(out);
    };
    class TextEncoder {
      constructor() { brand(this, TextEncoder); }
      get encoding() { return "utf-8"; }
      encode(s = "") { return utf8Encode(String(s)); }
      encodeInto(s, dest) {
        s = String(s);
        if (!ArrayBuffer.isView(dest) || dest[Symbol.toStringTag] !== "Uint8Array") throw new TypeError("TextEncoder.encodeInto: Argument 2 does not implement interface Uint8Array.");
        bufferChecks(dest, "TextEncoder.encodeInto: Argument 2", true);
        const bytes = utf8Encode(s);
        const n = mathMin(bytes.length, dest.length);
        dest.set(bytes.subarray(0, n));
        return { read: String(s).length, written: n };
      }
    }
    const toBytes = input => {
      if (input === undefined) return new Uint8Array(0);
      if (input instanceof ArrayBuffer) return new Uint8Array(bufferChecks(input, "TextDecoder.decode: Argument 1", true));
      if (ArrayBuffer.isView(input)) {
        bufferChecks(input, "TextDecoder.decode: Argument 1", true);
        return new Uint8Array(input.buffer, input.byteOffset, input.byteLength);
      }
      throw new TypeError("TextDecoder.decode: Argument 1 could not be converted to any of: ArrayBufferView, ArrayBuffer.");
    };
    class TextDecoder {
      constructor(label = "utf-8", options = {}) {
        brand(this, TextDecoder);
        this._label = String(label).trim().toLowerCase();
        this.fatal = !!(options && options.fatal);
        this.ignoreBOM = !!(options && options.ignoreBOM);
        this._pending = [];
        this._bomSeen = false;
      }
      get encoding() { return "utf-8"; }
      decode(input, options = {}) {
        const stream = !!(options && options.stream);
        const fresh = toBytes(input);
        const bytes = this._pending.length ? Uint8Array.from([...this._pending, ...fresh]) : fresh;
        this._pending = [];
        let out = "", i = 0;
        const fail = () => { if (this.fatal) { this._pending = []; this._bomSeen = false; throw new TypeError("TextDecoder.decode: Decoding failed."); } out += "\ufffd"; };
        while (i < bytes.length) {
          const b = bytes[i];
          if (b < 0x80) { out += stringFromCharCode(b); i++; continue; }
          let need, lower = 0x80, upper = 0xbf, cp;
          if (b >= 0xc2 && b <= 0xdf) { need = 1; cp = b & 0x1f; }
          else if (b >= 0xe0 && b <= 0xef) { need = 2; cp = b & 0xf; if (b === 0xe0) lower = 0xa0; if (b === 0xed) upper = 0x9f; }
          else if (b >= 0xf0 && b <= 0xf4) { need = 3; cp = b & 7; if (b === 0xf0) lower = 0x90; if (b === 0xf4) upper = 0x8f; }
          else { fail(); i++; continue; }
          let j = 1;
          for (; j <= need; j++) {
            if (i + j >= bytes.length) break;
            const c = bytes[i + j];
            if (c < lower || c > upper) break;
            lower = 0x80; upper = 0xbf;
            cp = (cp << 6) | (c & 0x3f);
          }
          if (j > need) { out += stringFromCodePoint(cp); i += need + 1; continue; }
          if (i + j >= bytes.length && stream) { this._pending = [...bytes.subarray(i)]; break; }
          fail();
          i += j;
        }
        if (!this._bomSeen && out.length > 0) {
          this._bomSeen = true;
          if (!this.ignoreBOM && out.charCodeAt(0) === 0xfeff) out = out.slice(1);
        }
        if (!stream) { this._pending = []; this._bomSeen = false; }
        return out;
      }
    }
    define(global, "TextEncoder", TextEncoder);
    define(global, "TextDecoder", TextDecoder);
    class TextDecoderStream {
      constructor(label = "utf-8", options = {}) {
        const decoder = new TextDecoder(label, options);
        const t = new TransformStream({
          transform(chunk, c) { const s = decoder.decode(chunk, { stream: true }); if (s) c.enqueue(s); },
          flush(c) { const s = decoder.decode(); if (s) c.enqueue(s); },
        });
        objectAssign(this, { encoding: decoder.encoding, fatal: decoder.fatal, ignoreBOM: decoder.ignoreBOM, readable: t.readable, writable: t.writable });
      }
    }
    class TextEncoderStream {
      constructor() {
        let high = "";
        const t = new TransformStream({
          transform(chunk, c) {
            let s = high + String(chunk);
            high = "";
            const last = s.charCodeAt(s.length - 1);
            if (last >= 0xd800 && last <= 0xdbff) { high = s.slice(-1); s = s.slice(0, -1); }
            if (s) c.enqueue(utf8Encode(s));
          },
          flush(c) { if (high) c.enqueue(utf8Encode("\ufffd")); },
        });
        objectAssign(this, { encoding: "utf-8", readable: t.readable, writable: t.writable });
      }
    }
    define(global, "TextDecoderStream", TextDecoderStream);
    define(global, "TextEncoderStream", TextEncoderStream);

    // ---- CompressionStream and DecompressionStream (dom/compression) ----
    //
    // CompressionStream::Constructor and DecompressionStream::Constructor: a TransformStream over
    // the format's algorithms (__mrtCompression, the C++ layer's translation of FormatZlib.cpp and
    // FormatBrotli.cpp), with BaseAlgorithms.cpp's transform and flush around them. "zstd" is in
    // the WebIDL enumeration but refused, as release Firefox refuses it with its pref off.
    const COMPRESSION_FORMATS = ["deflate", "deflate-raw", "gzip", "brotli"];
    // a chunk as WebIDL's BufferSource (OwningBufferSource::Init): the bytes of a view or a buffer
    const bufferSourceBytes = chunk => {
      if (chunk instanceof ArrayBuffer) return new Uint8Array(chunk);
      if (ArrayBuffer.isView(chunk)) return new Uint8Array(chunk.buffer, chunk.byteOffset, chunk.byteLength);
      throw new TypeError("Value could not be converted to any of: ArrayBufferView, ArrayBuffer.");
    };
    const compressionInterface = (name, decompress) => {
      const streams = new WeakMap();
      const C = { [name]: function (format) {
        if (!new.target) throw new TypeError(`${name} constructor: 'new' is required`);
        if (arguments.length < 1) throw new TypeError(`${name} constructor: At least 1 argument required, but only 0 passed`);
        const f = String(format);
        if (!COMPRESSION_FORMATS.includes(f)) throw new TypeError(`${name} constructor: '${f}' (value of argument 1) is not a valid value for enumeration CompressionFormat.`);
        const handle = __mrtCompression(0, COMPRESSION_FORMATS.indexOf(f), decompress);
        // the algorithm's Compress or Decompress: [chunks, fullyConsumed, observedStreamEnd]
        const step = (bytes, flush) => {
          const r = __mrtCompression(1, handle, bytes, flush);
          if (typeof r === "string") throw new TypeError(r);
          return r;
        };
        streams.set(this, new TransformStream({
          // TransformCallbackImpl
          transform(chunk, controller) {
            const [chunks, fullyConsumed, observedStreamEnd] = step(bufferSourceBytes(chunk), false);
            for (const c of chunks) controller.enqueue(c);
            if (decompress && observedStreamEnd && !fullyConsumed) throw new TypeError("Unexpected input after the end of stream");
          },
          // FlushCallbackImpl
          flush(controller) {
            const [chunks, , observedStreamEnd] = step(undefined, true);
            for (const c of chunks) controller.enqueue(c);
            if (decompress && !observedStreamEnd) throw new TypeError("The input is ended without reaching the stream end");
          },
        }));
      } }[name];
      // GenericTransformStream's attributes
      for (const member of ["readable", "writable"]) {
        const { get } = objectGetOwnPropertyDescriptor({
          get [member]() {
            const stream = this !== null && typeof this === "object" ? streams.get(this) : undefined;
            if (!stream) throw new TypeError(`'get ${member}' called on an object that does not implement interface ${name}.`);
            return stream[member];
          },
        }, member);
        defineOwn(C.prototype, member, { get, configurable: true, enumerable: true });
      }
      defineOwn(C.prototype, Symbol.toStringTag, { value: name, configurable: true });
      define(global, name, C);
    };
    compressionInterface("CompressionStream", false);
    compressionInterface("DecompressionStream", true);
  });

  // The runtime's own KeyframeEffect and Animation, for Element.animate: a page may replace the
  // globals (YouTube's web-animations polyfill does, and its Animation calls animate), and Gecko's
  // animate never looks them up (task c5403)
  let NativeKeyframeEffect = null, NativeAnimation = null;
  const ensureAnimations = lazyGlobals(["KeyframeEffect", "Animation", "CSSAnimation", "CSSTransition"], () => {
    // ---- Element.animate (dom/animation): the timing, and some properties' values ----
    //
    // What a page can see of an animation's timing is kept: playState, currentTime on the runtime's
    // clock, the finished promise and the finish and cancel events, for an animation of finite
    // length. Nothing is rendered; getComputedStyle reads the values of color, opacity and transform
    // as the animation has them at its current time (animatedStyle, below), other properties keep
    // their style (GAPS B27).
    const timingOf = options => {
      const o = typeof options === "number" ? { duration: options } : Object(options || {});
      const n = (v, d) => (v === undefined ? d : Number(v));
      return { delay: n(o.delay, 0), endDelay: n(o.endDelay, 0), duration: o.duration === undefined || o.duration === "auto" ? 0 : Number(o.duration),
        iterations: n(o.iterations, 1), fill: o.fill || "auto", easing: o.easing || "linear", direction: o.direction || "normal", iterationStart: n(o.iterationStart, 0) };
    };
    // An effect's and an animation's state, in records of their own: Web Animations' members are
    // accessors and operations on the prototypes, and the objects have no own properties, as in
    // Gecko (B289, task c957d)
    const effectOf = e => effectStates.get(e);
    const animationOf = a => animationStates.get(a);
    class KeyframeEffect {
      constructor(target, keyframes, options) {
        brand(this, KeyframeEffect);
        effectStates.set(this, { target, keyframes, timing: timingOf(options),
          composite: (options && options.composite) || "replace", pseudoElement: (options && options.pseudoElement) || null });
      }
      get target() { return effectOf(this).target; }
      set target(t) { effectOf(this).target = t; }
      get pseudoElement() { return effectOf(this).pseudoElement; }
      set pseudoElement(p) { effectOf(this).pseudoElement = p === null ? null : String(p); }
      get composite() { return effectOf(this).composite; }
      set composite(c) { effectOf(this).composite = String(c); }
      getTiming() { return objectAssign({}, effectOf(this).timing); }
      getComputedTiming() {
        const t = effectOf(this).timing;
        const activeDuration = t.duration * t.iterations;
        return objectAssign({}, t, { activeDuration, endTime: mathMax(0, t.delay + activeDuration + t.endDelay) });
      }
      updateTiming(timing) { const s = effectOf(this); objectAssign(s.timing, timingOf(objectAssign({}, s.timing, timing))); }
      getKeyframes() { const k = effectOf(this).keyframes; return arrayIsArray(k) ? k.map(f => objectAssign({}, f)) : []; }
      setKeyframes(k) { effectOf(this).keyframes = k; }
    }
    // the end time of animation state `s`'s effect
    const endOf = s => (s.effect ? s.effect.getComputedTiming().endTime : 0);
    const currentTimeOf = s => {
      if (s.state === "idle") return null;
      if (s.held !== null) return s.held;
      return (clock.taskAt - s.start) * s.playbackRate;
    };
    const newFinished = s => {
      s.finished = new Promise((resolve, reject) => { s.resolve = resolve; s.reject = reject; });
      s.finished.catch(() => {});
    };
    const schedule = (a, s) => {
      if (s.timer !== null) timers.delete(s.timer);
      s.timer = null;
      const end = endOf(s);
      if (!isFinite(end) || s.playbackRate <= 0) return;
      const left = mathMax(0, (end - currentTimeOf(s)) / s.playbackRate);
      s.timer = addTimer(() => { s.timer = null; a.finish(); }, left, [], false);
    };
    // an AnimationEffect? argument (only the runtime's KeyframeEffect is one)
    const effectArgument = (e, label) => {
      if (e === undefined || e === null) return null;
      if (!effectStates.has(e)) throw new TypeError(`${label} does not implement interface AnimationEffect.`);
      return e;
    };
    const finiteDouble = (v, label) => {
      const n = Number(v);
      if (!isFinite(n)) throw new TypeError(`Animation.${label}: Value being assigned is not a finite floating-point value.`);
      return n;
    };
    class Animation extends EventTarget {
      constructor(effect = null) {
        super();
        brand(this, Animation);
        const s = { effect: effectArgument(effect, "Animation constructor: Argument 1"), id: "", playbackRate: 1, replaceState: "active", state: "idle", start: null, held: null, timer: null,
          finished: null, resolve: null, reject: null, ready: null };
        animationStates.set(this, s);
        newFinished(s);
        s.ready = promiseResolve(this);
      }
      get id() { return animationOf(this).id; }
      set id(v) { animationOf(this).id = String(v); }
      get effect() { return animationOf(this).effect; }
      set effect(e) { animationOf(this).effect = effectArgument(e, "Animation.effect setter: Value being assigned"); }
      get playbackRate() { return animationOf(this).playbackRate; }
      set playbackRate(r) { const s = animationOf(this); s.playbackRate = finiteDouble(r, "playbackRate"); if (s.state === "running") schedule(this, s); }
      get playState() { return animationOf(this).state; }
      get replaceState() { return animationOf(this).replaceState; }
      get pending() { animationOf(this); return false; }
      get ready() { return animationOf(this).ready; }
      get finished() { return animationOf(this).finished; }
      get startTime() { const s = animationOf(this); return s.state === "running" ? s.start : null; }
      get currentTime() { return currentTimeOf(animationOf(this)); }
      set currentTime(t) {
        const s = animationOf(this);
        s.held = Number(t);
        if (s.state === "running") { s.start = clock.taskAt - s.held; s.held = null; schedule(this, s); }
      }
      play() {
        const s = animationOf(this);
        if (s.state === "finished") { s.held = 0; newFinished(s); }
        const from = s.held !== null ? s.held : 0;
        s.state = "running";
        s.held = null;
        s.start = clock.taskAt - from;
        animations.add(this);
        schedule(this, s);
      }
      pause() {
        const s = animationOf(this);
        if (s.state === "idle" || s.state === "running") {
          s.held = s.state === "idle" ? 0 : currentTimeOf(s);
          s.state = "paused";
          if (s.timer !== null) { timers.delete(s.timer); s.timer = null; }
        }
      }
      finish() {
        const s = animationOf(this);
        if (s.timer !== null) { timers.delete(s.timer); s.timer = null; }
        s.held = endOf(s);
        s.state = "finished";
        // a finished animation is no longer in effect unless it fills forwards, so getAnimations()
        // leaves it out
        const effect = s.effect !== null ? effectOf(s.effect) : undefined;
        const fill = effect !== undefined ? effect.timing.fill : "auto";
        if (fill !== "forwards" && fill !== "both") animations.delete(this);
        s.resolve(this);
        // the finish event is a task of its own (Animation::QueuePlaybackEvent), after the promise's
        // reactions
        const init = { currentTime: s.held, timelineTime: clock.taskAt };
        const event = global.AnimationPlaybackEvent ? new global.AnimationPlaybackEvent("finish", init) : setEventFields(new Event("finish"), init);
        addTimer(() => this.dispatchEvent(trustEvent(event)), 0, [], false);
      }
      cancel() {
        const s = animationOf(this);
        if (s.state === "idle") return;
        if (s.timer !== null) { timers.delete(s.timer); s.timer = null; }
        if (s.state !== "finished") {
          const message = "The operation was aborted. ";
          s.reject(new DOMException(message, "AbortError"));
        }
        s.state = "idle";
        s.held = null;
        s.start = null;
        animations.delete(this);
        newFinished(s);
        addTimer(() => this.dispatchEvent(trustEvent(new Event("cancel"))), 0, [], false);
      }
      reverse() { const s = animationOf(this); s.playbackRate = -s.playbackRate; }
      updatePlaybackRate(r) { animationOf(this).playbackRate = Number(r); }
      persist() { animationOf(this).replaceState = "persisted"; }
      commitStyles() { animationOf(this); }
    }
    defineEventHandlers(Animation.prototype, ["onfinish", "oncancel", "onremove"]);
    NativeKeyframeEffect = KeyframeEffect;
    NativeAnimation = Animation;
    define(global, "KeyframeEffect", KeyframeEffect);
    define(global, "Animation", Animation);

    // ---- CSSAnimation and CSSTransition (B81, ca52c): the style engine's animations ----
    //
    // getAnimations() makes one object per running CSS animation or transition (cssAnimationOf),
    // over its row from the style engine (`__mrtComputed` op 8): timing as of the last refresh
    // tick, its element and pseudo-element as its effect's target. cancel() cancels it in the
    // style engine; commitStyles() writes its properties' current values into the element's style
    // attribute. Playback control (pause, play, playbackRate, currentTime's setter) is not built.
    const cssRow = a => cssAnimationRows.get(a);
    const illegal = () => { throw new TypeError("Illegal constructor."); };
    const cssMembers = C => {
      for (const name of ["playState", "currentTime", "startTime"]) {
        const get = function () {
          const row = cssRow(this);
          if (!row) return objectGetOwnPropertyDescriptor(Animation.prototype, name).get.call(this);
          if (row.canceled) return name === "playState" ? "idle" : null;
          return name === "playState" ? row.row[6] : name === "currentTime" ? row.row[5] : row.row[4];
        };
        defineOwn(C.prototype, name, { get, configurable: true, enumerable: true });
      }
      define(C.prototype, "cancel", function cancel() {
        const row = cssRow(this);
        if (!row || row.canceled) return;
        const [node, pseudo, isAnimation, name] = row.row;
        for (const [doc, rows] of nativeComputed(8, null, "", "")) {
          const now = rows.find(r => r[0] === node && r[1] === pseudo && r[2] === isAnimation && r[3] === name);
          if (now) { nativeComputed(8, null, "", `${doc},${now[8]}`); break; }
        }
        row.canceled = true;
        animationOf(this).reject(new DOMException("The operation was aborted. ", "AbortError"));
      });
      define(C.prototype, "commitStyles", function commitStyles() {
        const row = cssRow(this);
        if (!row) return;
        const [node, pseudo] = row.row;
        if (pseudo) throw new DOMException("Animation.commitStyles: Target is not capable of having a style attribute", "NoModificationAllowedError");
        const style = global.getComputedStyle(node);
        for (const property of row.row[7]) node.style.setProperty(property, style.getPropertyValue(property));
      });
    };
    class CSSAnimation extends Animation {
      constructor() { illegal(); super(); }
      get animationName() { return cssRow(this).row[3]; }
    }
    class CSSTransition extends Animation {
      constructor() { illegal(); super(); }
      get transitionProperty() { return cssRow(this).row[3]; }
    }
    cssMembers(CSSAnimation);
    cssMembers(CSSTransition);
    define(global, "CSSAnimation", CSSAnimation);
    define(global, "CSSTransition", CSSTransition);
    cssAnimationClasses.CSSAnimation = CSSAnimation;
    cssAnimationClasses.CSSTransition = CSSTransition;
  });
  const animations = share("animations", () => new Set());
  // getAnimations()'s CSS animation and transition objects: their rows, and by element the object
  // of each (pseudo-element, kind, name), so a second call gives the same object
  const cssAnimationRows = share("cssAnimationRows", () => new WeakMap());
  const cssAnimationObjects = share("cssAnimationObjects", () => new WeakMap());
  const cssAnimationClasses = objectCreate(null);
  // The CSS animations and transitions running now whose element passes `keep`, as CSSAnimation
  // and CSSTransition objects in Web Animations' composite order: the transitions, then the
  // animations, each by element in node order (the style engine's order), an element's own
  // before its pseudo-elements'.
  function cssAnimations(keep) {
    const out = [];
    if (isWorker) return out;
    ensureAnimations();
    for (const [, rows] of nativeComputed(8, null, "", "")) {
      for (const row of rows) {
        const [node, pseudo, isAnimation, name] = row;
        if (!node || !keep(node)) continue;
        let objects = cssAnimationObjects.get(node);
        if (!objects) cssAnimationObjects.set(node, (objects = new Map()));
        const key = `${pseudo}|${isAnimation}|${name}`;
        let a = objects.get(key);
        if (!a || cssAnimationRows.get(a).canceled) {
          const C = cssAnimationClasses[isAnimation ? "CSSAnimation" : "CSSTransition"];
          // (an object of the class without running its constructor, which pages cannot call)
          a = reflectConstruct(NativeAnimation, [new NativeKeyframeEffect(node, [], {})], C);
          effectStates.get(a.effect).pseudoElement = pseudo || null;
          objects.set(key, a);
          cssAnimationRows.set(a, { row, canceled: false });
        }
        cssAnimationRows.get(a).row = row;
        out.push(a);
      }
    }
    return [...out.filter(a => !cssAnimationRows.get(a).row[2]), ...out.filter(a => cssAnimationRows.get(a).row[2])];
  }
  const effectStates = share("effectStates", () => new WeakMap());
  const animationStates = share("animationStates", () => new WeakMap());

  // An animation's value of a property at its current time, as Gecko's KeyframeEffect composes it
  // (dom/animation: the active phase and the fill, iterations, direction, the effect's easing, then
  // the keyframe segment and its easing), for the properties built here: colors, opacity and a
  // transform whose two ends have the same functions (rotate, translate, scale and their axes),
  // serialized as Gecko's getComputedStyle does (rgb()/rgba(), matrix() to 6 significant digits).
  // null when no animation of the element changes the property, or its values are not built here.
  // X's search needs it: its x-client-transaction-id hashes the color and transform of a paused
  // animation (task 0e92).
  const ANIMATED = new Set(["color", "background-color", "border-color", "opacity", "transform"]);
  const camelOf = name => name.replace(/-([a-z])/g, (m, c) => c.toUpperCase());
  const bezier = (x1, y1, x2, y2) => {
    // Servo's style::bezier: Newton's method on x, bisection when it does not converge
    const cx = 3 * x1, bx = 3 * (x2 - x1) - cx, ax = 1 - cx - bx;
    const cy = 3 * y1, by = 3 * (y2 - y1) - cy, ay = 1 - cy - by;
    const X = t => ((ax * t + bx) * t + cx) * t, Y = t => ((ay * t + by) * t + cy) * t;
    const dX = t => (3 * ax * t + 2 * bx) * t + cx;
    return x => {
      // (outside 0..1, where Servo extrapolates along the end tangents, the ends are kept)
      if (x <= 0 || x >= 1) return x <= 0 ? 0 : 1;
      let t = x;
      for (let i = 0; i < 8; i++) {
        const e = X(t) - x;
        if (mathAbs(e) < 1e-7) return Y(t);
        const d = dX(t);
        if (mathAbs(d) < 1e-6) break;
        t -= e / d;
      }
      let lo = 0, hi = 1;
      t = x;
      while (lo < hi) {
        const v = X(t);
        if (mathAbs(v - x) < 1e-7) break;
        if (x > v) lo = t; else hi = t;
        const mid = (hi - lo) / 2 + lo;
        if (mid === t) break;
        t = mid;
      }
      return Y(t);
    };
  };
  const EASINGS = { linear: x => x, ease: bezier(0.25, 0.1, 0.25, 1), "ease-in": bezier(0.42, 0, 1, 1),
    "ease-out": bezier(0, 0, 0.58, 1), "ease-in-out": bezier(0.42, 0, 0.58, 1) };
  const easingOf = text => {
    text = String(text || "linear").trim();
    if (EASINGS[text]) return EASINGS[text];
    let m = /^cubic-bezier\(([^)]*)\)$/.exec(text);
    if (m) { const [a, b, c, d] = m[1].split(",").map(Number); return bezier(a, b, c, d); }
    m = /^steps\(\s*(\d+)\s*(?:,\s*([a-z-]+))?\s*\)$/.exec(text);
    if (m) {
      const n = Number(m[1]), pos = m[2] || "end";
      return x => {
        let step = mathFloor(x * n);
        if (pos === "start" || pos === "jump-start" || pos === "jump-both") step++;
        const jumps = pos === "jump-both" ? n + 1 : pos === "jump-none" ? n - 1 : n;
        return mathMax(0, mathMin(1, step / jumps));
      };
    }
    return EASINGS.linear;
  };
  // the keyframes as a list of {offset, easing, values by CSS name}, offsets filled in evenly
  const keyframeList = keyframes => {
    let list = [];
    if (arrayIsArray(keyframes)) {
      list = keyframes.map(k => ({ offset: k.offset == null ? null : Number(k.offset), easing: k.easing, values: k }));
    } else if (keyframes && typeof keyframes === "object") {
      let n = 0;
      for (const [k, v] of objectEntries(keyframes)) if (k !== "offset" && k !== "easing" && k !== "composite") n = mathMax(n, arrayIsArray(v) ? v.length : 1);
      for (let i = 0; i < n; i++) list.push({ offset: null, easing: null, values: {} });
      for (const [k, v] of objectEntries(keyframes)) {
        const values = arrayIsArray(v) ? v : [v];
        values.forEach((value, i) => {
          if (k === "offset") list[i] && (list[i].offset = value == null ? null : Number(value));
          else if (k === "easing") list[i] && (list[i].easing = value);
          else if (k !== "composite" && values.length > 1) list[mathRound(i * (n - 1) / (values.length - 1))].values[k] = value;
          else if (k !== "composite") list[n - 1].values[k] = value;
        });
      }
      // a property-indexed easing given once is every keyframe's
      if (typeof keyframes.easing === "string") for (const k of list) k.easing = keyframes.easing;
    }
    if (list.length && list[0].offset == null) list[0].offset = list.length > 1 ? 0 : 1;
    if (list.length > 1 && list[list.length - 1].offset == null) list[list.length - 1].offset = 1;
    for (let i = 1; i < list.length - 1; i++) {
      if (list[i].offset != null) continue;
      let j = i;
      while (list[j].offset == null) j++;
      const from = list[i - 1].offset, to = list[j].offset, span = j - i + 1;
      for (let k = i; k < j; k++) list[k].offset = from + (to - from) * (k - i + 1) / span;
    }
    return list;
  };
  // the iteration progress after the effect's easing (Gecko's GetComputedTimingAt), or null outside
  // the effect's active interval without a fill
  const progressOf = (effect, localTime) => {
    const t = effectStates.get(effect).timing;
    const duration = mathMax(0, t.duration), iterations = mathMax(0, t.iterations);
    const active = duration * iterations;
    const end = mathMax(0, t.delay + active + t.endDelay);
    const beforeEnd = mathMax(mathMin(t.delay, end), 0), activeEnd = mathMax(mathMin(t.delay + active, end), 0);
    const phase = localTime < beforeEnd ? "before" : localTime >= activeEnd ? "after" : "active";
    let activeTime;
    if (phase === "before") {
      if (t.fill !== "backwards" && t.fill !== "both") return null;
      activeTime = mathMax(localTime - t.delay, 0);
    } else if (phase === "after") {
      if (t.fill !== "forwards" && t.fill !== "both") return null;
      activeTime = mathMax(mathMin(localTime - t.delay, active), 0);
    } else activeTime = localTime - t.delay;
    const overall = (duration === 0 ? (phase === "before" ? 0 : iterations) : activeTime / duration) + t.iterationStart;
    let simple = isFinite(overall) ? overall % 1 : t.iterationStart % 1;
    if (simple === 0 && phase !== "before" && activeTime === active && iterations !== 0) simple = 1;
    const current = simple === 1 ? mathFloor(overall) - 1 : mathFloor(overall);
    const odd = mathAbs(current % 2) === 1;
    const forwards = t.direction === "normal" || (t.direction === "alternate" && !odd) || (t.direction === "alternate-reverse" && odd);
    return easingOf(t.easing)(forwards ? simple : 1 - simple);
  };
  // colors: #hex, rgb()/rgba() and a few names, as [r, g, b, a] in 0..1
  const NAMED = { black: "#000", white: "#fff", red: "#f00", green: "#008000", blue: "#00f", transparent: "#0000" };
  const parseColor = text => {
    text = NAMED[String(text).trim().toLowerCase()] || String(text).trim().toLowerCase();
    let m = /^#([0-9a-f]{3,8})$/.exec(text);
    if (m && [3, 4, 6, 8].includes(m[1].length)) {
      const h = m[1].length < 5 ? m[1].replace(/./g, c => c + c) : m[1];
      return [0, 2, 4, 6].map(i => (i < h.length ? parseInt(h.slice(i, i + 2), 16) / 255 : 1));
    }
    m = /^rgba?\(([^)]*)\)$/.exec(text);
    if (m) {
      const parts = m[1].split(/\s*[,/]\s*|\s+/).filter(Boolean);
      if (parts.length < 3) return null;
      const c = parts.slice(0, 3).map(v => (v.endsWith("%") ? parseFloat(v) / 100 : parseFloat(v) / 255));
      const a = parts[3] === undefined ? 1 : parts[3].endsWith("%") ? parseFloat(parts[3]) / 100 : parseFloat(parts[3]);
      return [...c, a].some(isNaN) ? null : [...c, a];
    }
    return null;
  };
  const clamp01 = x => mathMax(0, mathMin(1, x));
  const showNumber = x => { const v = Number(x.toPrecision(6)); return objectIs(v, -0) ? "0" : String(v); };
  const showColor = ([r, g, b, a]) => {
    const [R, G, B] = [r, g, b].map(c => mathRound(clamp01(c) * 255));
    a = clamp01(a);
    return a === 1 ? `rgb(${R}, ${G}, ${B})` : `rgba(${R}, ${G}, ${B}, ${showNumber(mathRound(a * 1000) / 1000)})`;
  };
  // premultiplied, as CSS Color 4 interpolates
  const mixColor = (a, b, p) => {
    const alpha = a[3] + (b[3] - a[3]) * p;
    if (alpha <= 0) return [0, 0, 0, 0];
    return [0, 1, 2].map(i => (a[i] * a[3] + (b[i] * b[3] - a[i] * a[3]) * p) / alpha).concat(alpha);
  };
  // transform functions: [name, numbers in px, deg or plain]
  const parseTransform = text => {
    text = String(text).trim();
    if (text === "none") return [];
    const out = [];
    const re = /([a-zA-Z0-9]+)\(([^)]*)\)\s*/y;
    let m, at = 0;
    while ((m = re.exec(text))) {
      at = re.lastIndex;
      const name = m[1].toLowerCase();
      const args = m[2].split(/\s*,\s*|\s+/).filter(Boolean).map(v => {
        const n = parseFloat(v);
        if (/deg$/.test(v)) return n;
        if (/grad$/.test(v)) return n * 0.9;
        if (/rad$/.test(v)) return n * 180 / Math.PI;
        if (/turn$/.test(v)) return n * 360;
        return n;
      });
      if (!["rotate", "rotatez", "translate", "translatex", "translatey", "scale", "scalex", "scaley"].includes(name) || args.some(isNaN)) return null;
      out.push([name, args]);
    }
    return at === text.length ? out : null;
  };
  const matrixOf = list => {
    let [a, b, c, d, e, f] = [1, 0, 0, 1, 0, 0];
    for (const [name, args] of list) {
      let m;
      if (name === "rotate" || name === "rotatez") {
        // Gecko: the angle a float in degrees, its radians a double, the sine and cosine floats
        // (StyleAngle, Matrix4x4::RotateZ)
        const r = mathFround(args[0]) * Math.PI / 180, cos = mathFround(mathCos(r)), sin = mathFround(mathSin(r));
        m = [cos, sin, -sin, cos, 0, 0];
      } else if (name === "translate") m = [1, 0, 0, 1, args[0], args[1] || 0];
      else if (name === "translatex") m = [1, 0, 0, 1, args[0], 0];
      else if (name === "translatey") m = [1, 0, 0, 1, 0, args[0]];
      else if (name === "scale") m = [args[0], 0, 0, args.length > 1 ? args[1] : args[0], 0, 0];
      else if (name === "scalex") m = [args[0], 0, 0, 1, 0, 0];
      else m = [1, 0, 0, args[0], 0, 0];
      [a, b, c, d, e, f] = [a * m[0] + c * m[1], b * m[0] + d * m[1], a * m[2] + c * m[3], b * m[2] + d * m[3],
        a * m[4] + c * m[5] + e, b * m[4] + d * m[5] + f];
    }
    return `matrix(${[a, b, c, d, e, f].map(showNumber).join(", ")})`;
  };
  const interpolate = (prop, from, to, p) => {
    if (prop === "opacity") {
      const a = parseFloat(from), b = parseFloat(to);
      return isNaN(a) || isNaN(b) ? null : showNumber(clamp01(a + (b - a) * p));
    }
    if (prop === "transform") {
      const a = parseTransform(from), b = parseTransform(to);
      if (!a || !b) return null;
      if (!a.length && !b.length) return "none";
      // none against a list: the list's identity functions
      const ends = [a.length ? a : b.map(([n, args]) => [n, args.map(() => (n.startsWith("scale") ? 1 : 0))]),
        b.length ? b : a.map(([n, args]) => [n, args.map(() => (n.startsWith("scale") ? 1 : 0))])];
      if (ends[0].length !== ends[1].length || ends[0].some(([n], i) => n !== ends[1][i][0])) return null;
      return matrixOf(ends[0].map(([n, args], i) => [n, args.map((v, j) => v + ((ends[1][i][1][j] ?? v) - v) * p)]));
    }
    const a = parseColor(from), b = parseColor(to);
    return a && b ? showColor(mixColor(a, b, p)) : null;
  };
  function animatedStyle(elt, pseudo, name) {
    if (!ANIMATED.has(name) || !animations.size) return null;
    let value = null;
    // the last animation of the element that changes it wins (composite: replace)
    for (const animation of animations) {
      const effect = animationStates.get(animation).effect;
      if (!effect || effect.target !== elt || (effect.pseudoElement || "") !== pseudo || animation.playState === "idle") continue;
      const time = animation.currentTime;
      if (time === null) continue;
      const progress = progressOf(effect, time);
      if (progress === null) continue;
      const frames = keyframeList(effectStates.get(effect).keyframes).filter(k => k.values[name] !== undefined || k.values[camelOf(name)] !== undefined);
      if (frames.length < 2) continue;
      const valueOf = k => String(k.values[name] !== undefined ? k.values[name] : k.values[camelOf(name)]);
      // the segment the progress falls in (before the first or after the last: the end one)
      let i = 0;
      while (i < frames.length - 2 && progress >= frames[i + 1].offset) i++;
      const from = frames[i], to = frames[i + 1];
      const span = to.offset - from.offset;
      const local = span === 0 ? 0 : (progress - from.offset) / span;
      const v = interpolate(name, valueOf(from), valueOf(to), easingOf(from.easing)(local));
      if (v !== null) value = v;
    }
    return value;
  }
  if (!isWorker) define(Element.prototype, "animate", function (keyframes, options) {
    ensureAnimations();
    const animation = new NativeAnimation(new NativeKeyframeEffect(this, keyframes, options));
    if (options && typeof options === "object" && options.id !== undefined) animation.id = String(options.id);
    animation.play();
    return animation;
  });
  // CSS transitions and animations come before script animations (Web Animations' composite
  // order, as Gecko's getAnimations sorts them)
  if (!isWorker) define(Element.prototype, "getAnimations", function (options) {
    const subtree = options !== null && typeof options === "object" && !!options.subtree;
    const keep = node => node === this || (subtree && this.contains(node));
    return [...cssAnimations(keep), ...[...animations].filter(a => a.effect && keep(a.effect.target))];
  });
  if (!isWorker) define(Document.prototype, "getAnimations", function () {
    return [...cssAnimations(node => node.isConnected && node.ownerDocument === this), ...animations];
  });

  // getElementsByTagName's descendants of `root` with the qualified name `name`: never throws (GAPS B233).
  //
  // DOM's "list of elements with qualified name" (Gecko's NS_GetContentList, nsContentList::Match):
  // '*' is every element; otherwise, when `html` (root's node document was an HTML document as the
  // list was made, nsContentList's mIsHTMLDocument), an HTML element matches the
  // ASCII-lowercased name and any other element the name as given, both against the element's
  // qualified name: the HTML parser never gives a prefix, so its <yt:player> has the localName
  // 'yt:player'; createElementNS(ns, 'yt:player') has the prefix 'yt' and the localName 'player'.
  // A plain identifier goes through the selector engine's type selector, which compares local names
  // the same way, less the elements that have a prefix; any other name ('yt:player', which is not a
  // valid selector, YouTube's iframe API scans for it) filters every element by name. A static list here; bridge.js makes the
  // page's live (B11).
  //
  // These lists and getElementsByClassName's call no method the page can replace (GAPS B259): the
  // names are read character by character, the elements by index, and querySelectorAll is the one
  // the prototype had at load (`qsa`).
  const HTML_NS = "http://www.w3.org/1999/xhtml";
  const ASCII_LOWER = { __proto__: null };
  for (let i = 0; i < 26; i++) ASCII_LOWER[stringFromCharCode(65 + i)] = stringFromCharCode(97 + i);
  const isAsciiLetter = c => (c >= "A" && c <= "Z") || (c >= "a" && c <= "z");
  // /^[A-Za-z_][A-Za-z0-9_-]*$/
  const isPlainTagName = (name) => {
    if (name.length === 0 || !(isAsciiLetter(name[0]) || name[0] === "_")) return false;
    for (let i = 1; i < name.length; i++) {
      const c = name[i];
      if (!(isAsciiLetter(c) || (c >= "0" && c <= "9") || c === "_" || c === "-")) return false;
    }
    return true;
  };
  const elementGetter = name => isWorker ? null : reflectGetOwnPropertyDescriptor(Element.prototype, name).get;
  const prefixOf = elementGetter("prefix"), localNameOf = elementGetter("localName"), namespaceOf = elementGetter("namespaceURI");
  const ownerDocumentOf = isWorker ? null : reflectGetOwnPropertyDescriptor(Node.prototype, "ownerDocument").get;
  // whether `node`'s node document is an HTML document (DOM #html-document: not DOC_XML)
  const inHTMLDocument = node => (__mrtNodeFlags(reflectApply(ownerDocumentOf, node, []) || node) & 1) === 0;
  // byTagName with Element's querySelectorAll, for __mrt
  let elementsByTagName = null;
  function byTagName(root, qsa, name, html = inHTMLDocument(root)) {
    name = `${name}`;
    if (name === "*") return reflectApply(qsa, root, [name]);
    // the type selector compares as root's document now has it
    if (isPlainTagName(name) && html === inHTMLDocument(root)) {
      const all = reflectApply(qsa, root, [name]), out = [];
      for (let i = 0; i < all.length; i++) {
        if (reflectApply(prefixOf, all[i], []) === null) out[out.length] = all[i];
      }
      return out;
    }
    let lower = "";
    for (let i = 0; i < name.length; i++) lower += ASCII_LOWER[name[i]] || name[i];
    const all = reflectApply(qsa, root, ["*"]), out = [];
    for (let i = 0; i < all.length; i++) {
      const el = all[i], prefix = reflectApply(prefixOf, el, []), local = reflectApply(localNameOf, el, []);
      const qualified = prefix === null ? local : `${prefix}:${local}`;
      if (qualified === (html && reflectApply(namespaceOf, el, []) === HTML_NS ? lower : name)) out[out.length] = el;
    }
    return out;
  }
  // CSSOM #serialize-an-identifier (CSS.escape): a class token as a class selector's identifier,
  // so "b,a" is the one class it names and not a selector list
  const cssIdent = (token) => {
    let out = "";
    for (let i = 0; i < token.length; i++) {
      const c = token.charCodeAt(i);
      if (c === 0) out += "\uFFFD";
      else if ((c >= 1 && c <= 0x1f) || c === 0x7f || (c >= 0x30 && c <= 0x39 && (i === 0 || (i === 1 && token[0] === "-"))))
        out += "\\" + c.toString(16) + " ";
      else if (i === 0 && token.length === 1 && c === 0x2d) out += "\\-";
      else if (c >= 0x80 || c === 0x2d || c === 0x5f || (c >= 0x30 && c <= 0x39) || (c >= 0x41 && c <= 0x5a) || (c >= 0x61 && c <= 0x7a)) out += token[i];
      else out += "\\" + token[i];
    }
    return out;
  };
  // A class name with a lone surrogate in the arena's private form (GAPS B280, mrt_js.cpp
  // ArgDOMString): ESC (U+10FFFF) and U+10F000 plus the surrogate's offset, a real U+10FFFF twice
  // where an escape could follow it.
  // The selector then matches the class the arena stores, as Gecko's UTF-16 class atoms match; a
  // selector the page writes is converted with U+FFFD as in Gecko.
  const privateForm = (token) => {
    let out = "";
    for (let i = 0; i < token.length; i++) {
      const c = token.charCodeAt(i), n = i + 1 < token.length ? token.charCodeAt(i + 1) : 0;
      if (c === 0xDBFF && n === 0xDFFF) {
        i++;
        const a = i + 1 < token.length ? token.charCodeAt(i + 1) : 0, b = i + 2 < token.length ? token.charCodeAt(i + 2) : 0;
        const next = a >= 0xD800 && a <= 0xDBFF && b >= 0xDC00 && b <= 0xDFFF ? 0x10000 + ((a - 0xD800) << 10) + (b - 0xDC00) : -1;
        out += (a >= 0xD800 && a <= 0xDFFF && next < 0) || next === 0x10FFFF || (next >= 0x10F000 && next < 0x10F800) ? "\u{10FFFF}\u{10FFFF}" : "\u{10FFFF}";
      }
      else if (c >= 0xD800 && c <= 0xDBFF && n >= 0xDC00 && n <= 0xDFFF) out += token[i] + token[++i];
      else if (c >= 0xD800 && c <= 0xDFFF) out += "\u{10FFFF}" + stringFromCharCode(0xDBC0 + ((c - 0xD800 + 0xF000) >> 10), 0xDC00 + ((c - 0xD800) & 0x3FF));
      else out += token[i];
    }
    return out;
  };
  // the class selector for getElementsByClassName's names, split on ASCII whitespace ("" for none)
  const classSelector = (names) => {
    let selector = "";
    for (const token of names.split(/[ \t\n\f\r]+/)) if (token !== "") selector += "." + cssIdent(privateForm(token));
    return selector;
  };
  if (!isWorker) for (const proto of [Element.prototype, Document.prototype, DocumentFragment.prototype]) {
    const qsa = proto.querySelectorAll;
    // (append and prepend are bridge.js's, with the rest of ParentNode)
    define(proto, "getElementsByTagName", function getElementsByTagName(qualifiedName) { return byTagName(this, qsa, qualifiedName); });
    // (bridge.js's live lists: the document's HTML-ness taken when the list is made)
    // (the root may be any of the three: each prototype's querySelectorAll checks its own interface)
    if (proto === Element.prototype) {
      const qsaDocument = Document.prototype.querySelectorAll, qsaFragment = DocumentFragment.prototype.querySelectorAll;
      const nodeTypeOf = reflectGetOwnPropertyDescriptor(Node.prototype, "nodeType").get;
      elementsByTagName = (root, name, html) => {
        const type = reflectApply(nodeTypeOf, root, []);
        return byTagName(root, type === 9 ? qsaDocument : type === 11 ? qsaFragment : qsa, name, html);
      };
    }
    define(proto, "getElementsByClassName", function (names) {
      const selector = classSelector(`${names}`);
      return selector === "" ? [] : reflectApply(qsa, this, [selector]);
    });
  }
  if (!isWorker) for (const proto of [Element.prototype, CharacterData.prototype, DocumentType.prototype]) {
    define(proto, "remove", function () { if (this.parentNode) this.parentNode.removeChild(this); });
  }
  // CharacterData's editing methods (CharacterData.webidl; Gecko: CharacterData::SubstringData and
  // SetTextInternal). Offsets and counts are UTF-16 units, as JS strings are; an offset past the
  // length throws IndexSizeError and a count past the end is clamped.
  //
  // Each edit sets the data once (__mrtSetDataRanged, as the native `data` setter sets it), so it
  // makes one characterData mutation record with the whole old value, as SetTextInternal does, and
  // moves the live ranges by its offset and count (DOM #concept-cd-replace). Not done: a surrogate
  // pair split by an edit becomes U+FFFD because the arena holds UTF-8 (GAPS B280).
  if (!isWorker) {
    const dataDesc = objectGetOwnPropertyDescriptor(CharacterData.prototype, "data");
    const getData = dataDesc.get;
    const checkThis = (self, what) => {
      if (!(self instanceof CharacterData)) throw new TypeError(`'${what}' called on an object that does not implement interface CharacterData.`);
    };
    const requireArgs = (n, have, what) => {
      if (have < n) throw new TypeError(`${what}: At least ${n} argument${n > 1 ? "s" : ""} required, but only ${have} passed`);
    };
    const indexSizeError = () => new DOMException("Index or size is negative or greater than the allowed amount", "IndexSizeError");
    // DOM "replace data": the checked, clamped replacement of count units at offset
    const setDataRanged = __mrtSetDataRanged;
    const replaceData = (node, offset, count, data) => {
      const old = getData.call(node);
      if (offset > old.length) throw indexSizeError();
      if (count > old.length - offset) count = old.length - offset;
      setDataRanged(node, old.slice(0, offset) + data + old.slice(offset + count), offset, count, data.length);
    };
    const ops = {
      substringData(offset, count) {
        checkThis(this, "substringData");
        requireArgs(2, arguments.length, "CharacterData.substringData");
        offset >>>= 0; count >>>= 0;
        const data = getData.call(this);
        if (offset > data.length) throw indexSizeError();
        return data.slice(offset, count < data.length - offset ? offset + count : data.length);
      },
      appendData(data) {
        checkThis(this, "appendData");
        requireArgs(1, arguments.length, "CharacterData.appendData");
        data = `${data}`;
        replaceData(this, getData.call(this).length, 0, data);
      },
      insertData(offset, data) {
        checkThis(this, "insertData");
        requireArgs(2, arguments.length, "CharacterData.insertData");
        offset >>>= 0; data = `${data}`;
        replaceData(this, offset, 0, data);
      },
      deleteData(offset, count) {
        checkThis(this, "deleteData");
        requireArgs(2, arguments.length, "CharacterData.deleteData");
        offset >>>= 0; count >>>= 0;
        replaceData(this, offset, count, "");
      },
      replaceData(offset, count, data) {
        checkThis(this, "replaceData");
        requireArgs(3, arguments.length, "CharacterData.replaceData");
        offset >>>= 0; count >>>= 0; data = `${data}`;
        replaceData(this, offset, count, data);
      },
    };
    for (const name of reflectOwnKeys(ops)) {
      defineOwn(CharacterData.prototype, name, { __proto__: null, value: ops[name], writable: true, configurable: true, enumerable: true });
    }

    // Text.splitText and wholeText, Node.normalize (DOM #interface-text, #dom-node-normalize), over
    // the native tree accessors taken here, with their live range steps (__mrtRangesSplitText,
    // __mrtRangesMergeText) where the DOM puts them.
    const rangesSplitText = __mrtRangesSplitText, rangesMergeText = __mrtRangesMergeText;
    const nodeGetter = name => objectGetOwnPropertyDescriptor(Node.prototype, name).get;
    const parentOf = nodeGetter("parentNode"), nextOf = nodeGetter("nextSibling"), prevOf = nodeGetter("previousSibling");
    const firstOf = nodeGetter("firstChild"), typeOf = nodeGetter("nodeType"), docOf = nodeGetter("ownerDocument");
    const { insertBefore, removeChild } = Node.prototype;
    const { createTextNode } = Document.prototype;
    const isText = n => n !== null && (typeOf.call(n) === 3 || typeOf.call(n) === 4);
    // a node's type, or 0 for a value that is not a node (a node of any window: no instanceof)
    const typeOrZero = n => { try { return typeOf.call(n); } catch (e) { return 0; } };
    const textOps = {
      splitText(offset) {
        const type = typeOrZero(this);
        if (type !== 3 && type !== 4) throw new TypeError("'splitText' called on an object that does not implement interface Text.");
        requireArgs(1, arguments.length, "Text.splitText");
        offset >>>= 0;
        const data = getData.call(this);
        if (offset > data.length) throw indexSizeError();
        // a new Text node (a CDATASection's too), inserted after this one before the data changes
        const newNode = createTextNode.call(docOf.call(this), data.slice(offset));
        const parent = parentOf.call(this);
        if (parent !== null) {
          insertBefore.call(parent, newNode, nextOf.call(this));
          rangesSplitText(this, newNode, offset);
        }
        replaceData(this, offset, data.length - offset, "");
        return newNode;
      },
    };
    defineOwn(Text.prototype, "splitText", { __proto__: null, value: textOps.splitText, writable: true, configurable: true, enumerable: true });
    defineOwn(Text.prototype, "wholeText", {
      __proto__: null, configurable: true, enumerable: true,
      get: { wholeText() {
        const type = typeOrZero(this);
        if (type !== 3 && type !== 4) throw new TypeError("'get wholeText' called on an object that does not implement interface Text.");
        // the contiguous Text nodes (CDATASections included), in tree order
        let first = this;
        for (let p = prevOf.call(first); isText(p); p = prevOf.call(p)) first = p;
        let out = "";
        for (let n = first; isText(n); n = nextOf.call(n)) out += getData.call(n);
        return out;
      } }.wholeText,
    });
    const normalize = { normalize() {
      if (typeOrZero(this) === 0) throw new TypeError("'normalize' called on an object that does not implement interface Node.");
      // each descendant exclusive Text node in tree order: an empty one removed, the next ones merged in
      const visit = parent => {
        for (let node = firstOf.call(parent); node !== null;) {
          if (typeOf.call(node) !== 3) {
            visit(node);
            node = nextOf.call(node);
            continue;
          }
          const length = getData.call(node).length;
          if (length === 0) {
            const next = nextOf.call(node);
            removeChild.call(parent, node);
            node = next;
            continue;
          }
          let data = "";
          for (let c = nextOf.call(node); c !== null && typeOf.call(c) === 3; c = nextOf.call(c)) data += getData.call(c);
          if (data !== "") replaceData(node, length, 0, data);
          // the live ranges in or around the merged nodes move into node
          let merged = length;
          for (let c = nextOf.call(node); c !== null && typeOf.call(c) === 3; c = nextOf.call(c)) {
            rangesMergeText(node, c, merged);
            merged += getData.call(c).length;
          }
          for (let c = nextOf.call(node); c !== null && typeOf.call(c) === 3;) {
            const next = nextOf.call(c);
            removeChild.call(parent, c);
            c = next;
          }
          node = nextOf.call(node);
        }
      };
      visit(this);
    } }.normalize;
    defineOwn(Node.prototype, "normalize", { __proto__: null, value: normalize, writable: true, configurable: true, enumerable: true });
    // NonElementParentNode's getElementById on DocumentFragment (Document's is native): the first
    // element in tree order whose id is elementId
    defineOwn(DocumentFragment.prototype, "getElementById", {
      __proto__: null, writable: true, configurable: true, enumerable: true,
      value: { getElementById(elementId) {
        if (typeOrZero(this) !== 11) throw new TypeError("'getElementById' called on an object that does not implement interface DocumentFragment.");
        requireArgs(1, arguments.length, "DocumentFragment.getElementById");
        elementId = `${elementId}`;
        const find = parent => {
          for (let n = firstOf.call(parent); n !== null; n = nextOf.call(n)) {
            if (typeOf.call(n) !== 1) continue;
            if (elementId !== "" && n.getAttribute("id") === elementId) return n;
            const found = find(n);
            if (found !== null) return found;
          }
          return null;
        };
        return find(this);
      } }.getElementById,
    });
  }
  define(global, "CSS", { escape: s => String(s).replace(/[^a-zA-Z0-9_ -￿-]/g, c => "\\" + c) });

  // ---- URLs: one resolved against a base (bridge.js's URL class is built on these) ----

  const URL_RE = /^([a-zA-Z][a-zA-Z0-9+.-]*:)(?:\/\/(?:([^@/?#]*)@)?([^/?#:]*|\[[^\]]*\])(?::(\d*))?)?([^?#]*)(\?[^#]*)?(#.*)?$/;
  function removeDots(path) {
    const out = [];
    for (const seg of path.split("/")) {
      if (seg === "..") { if (out.length > 1) out.pop(); }
      else if (seg !== ".") out.push(seg);
    }
    const last = path.split("/").pop();
    if (last === "." || last === "..") out.push("");
    return out.join("/") || "/";
  }
  function resolve(input, base) {
    input = String(input).trim();
    if (/^[a-zA-Z][a-zA-Z0-9+.-]*:/.test(input)) return input;
    const b = URL_RE.exec(base);
    if (!b) throw new TypeError("Invalid URL: " + input);
    const [, proto, , host, port] = b;
    const origin = proto + "//" + host + (port ? ":" + port : "");
    if (input.startsWith("//")) return proto + input;
    if (input.startsWith("/")) return origin + removeDots(input.replace(/[?#].*/, "")) + (input.match(/[?#].*/) || [""])[0];
    if (input.startsWith("?")) return origin + b[5] + input;
    if (input.startsWith("#")) return origin + b[5] + (b[6] || "") + input;
    if (input === "") return base.replace(/#.*/, "");
    const dir = b[5].replace(/[^/]*$/, "");
    const m = input.match(/^([^?#]*)(.*)$/);
    return origin + removeDots(dir + m[1]) + m[2];
  }

  // ---- module scripts: the script element's side (Gecko's ScriptLoader for type=module) ----
  //
  // The C++ layer fetches, links and evaluates a module graph (__mrtModuleScript, Gecko's
  // ModuleLoaderBase). It asks __mrt.fetchModule for each module's source and __mrt.resolveURL for
  // each specifier; here a fetch answers data: URLs only, bridge.js forwards the others to Firefox.

  // nsContentUtils::IsJavascriptMIMEType and IsJsonMimeType, on the type's essence
  const JS_MIME_TYPES = new Set(["text/javascript", "text/ecmascript", "application/javascript", "application/ecmascript",
    "application/x-javascript", "application/x-ecmascript", "text/javascript1.0", "text/javascript1.1",
    "text/javascript1.2", "text/javascript1.3", "text/javascript1.4", "text/javascript1.5", "text/jscript",
    "text/livescript", "text/x-ecmascript", "text/x-javascript"]);
  // MimeTypeMatchesExpectedModuleType: the response's type against the import's (javascript, json)
  function mimeTypeMatches(contentType, moduleType) {
    const essence = String(contentType || "").split(";")[0].trim().toLowerCase();
    if (moduleType === "json") return essence === "application/json" || essence === "text/json" || /\/[^/]*\+json$/.test(essence);
    return JS_MIME_TYPES.has(essence);
  }
  // A data: URL's MIME type and text (fetch's data: URL processor; the bytes read as UTF-8), or
  // null when it is not one. Base64 needs atob (bridge.js).
  function readDataURL(url) {
    const m = /^data:([^,]*),([\s\S]*)$/i.exec(url);
    if (!m) return null;
    let type = m[1].trim(), bytes = m[2].replace(/%([0-9a-fA-F]{2})/g, (_, h) => stringFromCharCode(parseInt(h, 16)));
    if (/;\s*base64$/i.test(type)) {
      if (!global.atob) return null;
      type = type.replace(/;\s*base64$/i, "");
      try { bytes = global.atob(bytes); } catch (e) { return null; }
    }
    let text = bytes;
    try { text = decodeURIComponent(escape(bytes)); } catch (e) {}
    return { type: type || "text/plain;charset=US-ASCII", text };
  }
  // The document's base URL for module scripts (bridge.js: the page's URL)
  let documentBaseURL = "http://localhost/";
  // A <script type=module>: its graph fetched, linked and evaluated, then load at an external one, or
  // error when its graph could not be fetched (ScriptLoader::ProcessRequest and FireScriptAvailable).
  // Returns __mrtModuleScript's result: 0 evaluated, 1 not fetched, 2 threw; -1 when the element
  // had already started (ScriptElement's mAlreadyStarted).
  const alreadyStarted = share("alreadyStarted", () => new WeakSet());
  // The scripts the fragment parser (innerHTML, outerHTML, insertAdjacentHTML) or DOMParser made
  // never run, wherever they are inserted later: they are marked already started
  // (nsHtml5TreeOperation's PreventExecution). bridge.js's classic scripts keep their own mark ("ran").
  // A classic or module script's "already started" (`ran`, bridge.js) is the element's flag in the
  // arena (EL_SCRIPT_STARTED, __mrtScriptStarted), not a set of reflectors: the arena's clones copy
  // it whatever clones them (cloneNode, importNode, a range's contents, a document's copy), as HTML's
  // script cloning steps say, and it is saved with the node (task 3ac91). A worker has no nodes.
  const ranScripts = share("ran", () => isWorker ? new WeakSet() : objectAssign(objectCreate(null), {
    has: el => __mrtScriptStarted(el, false),
    add(el) { __mrtScriptStarted(el, true); return this; },
  }));
  function preventExecution(root) {
    for (const el of root.querySelectorAll("script")) {
      alreadyStarted.add(el);
      ranScripts.add(el);
    }
  }
  function runModuleScript(el) {
    if (alreadyStarted.has(el)) return -1;
    alreadyStarted.add(el);
    const src = el.getAttribute("src");
    let result;
    // the module's evaluation is page code (ScriptLoader::EvaluateScript's nsAutoMicroTask)
    if (src === null) {
      result = callPage(__mrtModuleScript, undefined, [global.__mrt.baseURL(), global.__mrt.scriptText ? global.__mrt.scriptText(el) : el.textContent]);
    } else {
      // an empty or unparsable src: the error event, nothing fetched
      const url = src.trim() === "" ? null : global.__mrt.resolveURL(src, global.__mrt.baseURL());
      result = url === null ? 1 : callPage(__mrtModuleScript, undefined, [url, null]);
    }
    if (result === 1) el.dispatchEvent(trustEvent(new Event("error")));
    else if (src !== null) el.dispatchEvent(trustEvent(new Event("load")));
    return result;
  }
  // HTML's insertion steps after a script's insertion, as DOM's insert orders them
  // (#concept-node-insert, steps 7 to 11), for appendChild, insertBefore, replaceChild and
  // replaceChildren (and so for ParentNode's and ChildNode's methods, which insert one node):
  // 1. A <link> or <?xml-stylesheet?> PI inserted by script starts its sheet's load
  //    (LinkStyle::BindToTree): __mrt.insertedLink does nothing here, bridge.js fetches the sheet,
  //    which is complete at once.
  //    These are the links' insertion steps, so every inserted link has its sheet before any
  //    inserted script runs. The links inside a subtree that was already in the document (a move)
  //    are left alone.
  // 2. The parent's children changed steps: a connected script element that has not started
  //    (an empty one inserted before) is prepared when it gets children (HTML
  //    #script-processing-model).
  // 3. The post-connection steps of each inserted node and its descendants, in tree order, each
  //    only while it is still connected: a script is prepared (__mrt.insertedScript decides how
  //    it runs; one already started does not run again), and a frame gets its window
  //    (__mrtFrameInserted; the C++ layer defers them for the insertion, and __mrtFlushFrames makes
  //    the rest). So a script sees the nodes inserted with it, but not the windows of the frames
  //    after it, and a script removed by an earlier one does not run.
  // A script runs only in this window's document: one without a browsing context
  // (createHTMLDocument's, new Document()'s) has its script loader disabled, as in Gecko.
  const isModuleScript = el => (el.getAttribute("type") || "").trim().toLowerCase() === "module";
  const isHTMLNamed = (el, name) => el.localName === name && el.namespaceURI === "http://www.w3.org/1999/xhtml";
  const deferFrames = !isWorker ? __mrtDeferFrames : null, frameWindowMade = !isWorker ? __mrtFrameInserted : null;
  const flushFrames = !isWorker ? __mrtFlushFrames : null;
  const scriptChildrenChanged = el => {
    if (el && el.nodeType === 1 && isHTMLNamed(el, "script") && el.isConnected && el.ownerDocument === global.document) global.__mrt.insertedScript(el);
  };
  const insertionSteps = (parent, node, insert) => {
    const inserted = node && node.nodeType === 11 ? arrayFrom(node.childNodes) : [node];
    const moved = inserted.map(n => !!n && n.isConnected);
    deferFrames(true);
    let r;
    try {
      r = insert();
    } finally {
      deferFrames(false);
    }
    try {
      const elements = inserted.filter(n => n && n.nodeType === 1 && n.isConnected);
      // (an <?xml-stylesheet?> PI as a link: XMLStylesheetProcessingInstruction::BindToTree)
      for (const n of inserted) if (n && n.nodeType === 7 && n.isConnected && !moved[inserted.indexOf(n)]) global.__mrt.insertedLink(n);
      for (const n of elements) {
        if (isHTMLNamed(n, "link")) global.__mrt.insertedLink(n);
        else if (!moved[inserted.indexOf(n)] && n.firstElementChild) {
          for (const el of n.querySelectorAll("link")) if (isHTMLNamed(el, "link")) global.__mrt.insertedLink(el);
        }
      }
      scriptChildrenChanged(parent);
      for (const n of elements) {
        const scripting = n.ownerDocument === global.document;
        for (const el of n.firstElementChild ? [n, ...n.querySelectorAll("script, iframe")] : [n]) {
          if (!el.isConnected || el.namespaceURI !== "http://www.w3.org/1999/xhtml") continue;
          if (el.localName === "script") { if (scripting) global.__mrt.insertedScript(el); }
          else if (el.localName === "iframe") frameWindowMade(el);
        }
      }
    } finally {
      flushFrames();
    }
    return r;
  };
  // textContent (and so a script's text) replaces the children: the script's children changed
  // steps follow
  if (!isWorker) {
    const desc = objectGetOwnPropertyDescriptor(Node.prototype, "textContent");
    const set = desc.set;
    // (a setter named "set textContent" with length 1, as the native one)
    const wrapped = objectGetOwnPropertyDescriptor({ set textContent(v) {
      reflectApply(set, this, [v]);
      if (this.localName === "script") scriptChildrenChanged(this);
    } }, "textContent").set;
    objectDefineProperty(Node.prototype, "textContent", { ...desc, set: wrapped });
  }
  if (!isWorker) for (const m of ["appendChild", "insertBefore"]) {
    const orig = Node.prototype[m];
    define(Node.prototype, m, function (node, ...rest) {
      const type = node && node.nodeType;
      // an Attr (as the node, or as insertBefore's child) is not a node of the arena: bridge.js
      // throws DOM's error for it
      if ((type === 2 || (m === "insertBefore" && rest[0] && rest[0].nodeType === 2)) && (m === "appendChild" || rest.length) && global.__mrt.insertingAttr) {
        global.__mrt.insertingAttr(this, node, rest[0]);
      }
      return insertionSteps(this, node, () => orig.call(this, node, ...rest));
    });
  }

  // ---- windows and frames (DESIGN, "Same-origin frames: the build plan") ----
  //
  // The relations between the runtime's windows come from the C++ layer (__mrtWindows), which keeps
  // each frame element's window (Gecko: the BrowsingContext tree, WindowProxy's indexed getter is
  // the C++ resolve hook's). A frame's window is its WindowProxy (the C++ layer's FrameWindowProxy,
  // GAPS B260): contentWindow, frames and this window's own window/self/globalThis are that one
  // object; the page's own window is its global.
  const WINDOWS = { contentWindow: 0, contentDocument: 1, parent: 2, frameElement: 3, frames: 4, closed: 5, navigate: 6, top: 7 };
  const winGetter = (name, get) => defineOwn(global, name, { get, set(v) { define(global, name, v); }, configurable: true, enumerable: true });
  winGetter("parent", () => __mrtWindows(WINDOWS.parent));
  winGetter("top", () => __mrtWindows(WINDOWS.top));
  winGetter("frameElement", () => __mrtWindows(WINDOWS.frameElement));
  winGetter("frames", () => global);
  winGetter("length", () => __mrtWindows(WINDOWS.frames).length);
  winGetter("closed", () => __mrtWindows(WINDOWS.closed, global));
  define(global, "opener", null);
  onHTMLInterface("HTMLIFrameElement", ({ prototype: frameProto }) => {
    defineOwn(frameProto, "contentWindow", { get() { return __mrtWindows(WINDOWS.contentWindow, this); }, configurable: true, enumerable: true });
    defineOwn(frameProto, "contentDocument", { get() { return __mrtWindows(WINDOWS.contentDocument, this); }, configurable: true, enumerable: true });
  });

  // document.open, write and close (HTML #dynamic-markup-insertion; Gecko's Document::Open,
  // WriteCommon and Close). A document's active parser is the C++ layer's (__mrtWriteParser): the
  // page's load parser until the page is parsed, or the script-created parser document.open made,
  // until document.close's end of input is parsed. The insertion point is defined in a
  // script-created parser, and in the load's parser while it runs a parser-blocking script (its
  // script nesting level, which bridge.js's parserScript counts). There a write inserts its text and
  // parses it at once, up to the end of that text, as nsHtml5Parser::Parse does: the nodes are in
  // the document when write returns, and each script in it runs where it is, through the
  // document's window's bridge.js (no script runs in a document without a window). Elsewhere a
  // write is ignored while an external or module script runs (Gecko's ignore-destructive-writes
  // counter, which bridge.js's runScriptElement counts), else it stops that parser and opens the
  // document. An external script in the written text runs at once (the bridge fetches it at once),
  // where Gecko waits for the script that wrote it to finish (GAPS B54).
  const PARSER = { has: 0, begin: 1, insert: 2, resume: 3, end: 4, stop: 5 };
  // (Gecko's NS_MAX_DOCUMENT_WRITE_DEPTH)
  const MAX_WRITE_DEPTH = 20;
  const writeStates = new WeakMap();
  const writeState = doc => {
    let st = writeStates.get(doc);
    if (!st) writeStates.set(doc, (st = { nesting: 0, ignore: 0, level: 0 }));
    return st;
  };
  // Parse document `doc`'s input down to `limit` pieces (what __mrtWriteParser's insert returned, or
  // 0 for all of it), running each script the parser pops before going on.
  function parseWritten(doc, limit) {
    const st = writeState(doc);
    if (st.level > MAX_WRITE_DEPTH) throw new Error("document.write: too much recursion");
    st.level++;
    try {
      for (;;) {
        const script = __mrtWriteParser(PARSER.resume, doc, limit);
        if (!script) return;
        const win = doc.defaultView;
        const mrt = win && win.__mrt;
        if (mrt && mrt.parserScript) mrt.parserScript(script);
      }
    } finally {
      st.level--;
    }
  }
  // open, write and close throw on an XML document (Document::Open, WriteCommon, Close)
  const checkHTML = doc => {
    if (!inHTMLDocument(doc)) throw new DOMException("The operation is not supported on an XML document", "InvalidStateError");
  };
  if (!isWorker) define(Document.prototype, "open", function () {
    checkHTML(this);
    const kind = __mrtWriteParser(PARSER.has, this);
    // an active parser running a script: no-op (Document::Open step 5)
    if (kind && writeState(this).nesting > 0) return this;
    if (kind) __mrtWriteParser(PARSER.stop, this);
    while (this.firstChild) this.removeChild(this.firstChild);
    __mrtWriteParser(PARSER.begin, this);
    return this;
  });
  function documentWrite(doc, text) {
    checkHTML(doc);
    const st = writeState(doc);
    let kind = __mrtWriteParser(PARSER.has, doc);
    if (kind === 1 && st.nesting === 0) {
      // the insertion point is undefined
      if (st.ignore) return;
      __mrtWriteParser(PARSER.stop, doc);
      kind = 0;
    }
    if (!kind) {
      if (st.ignore) return;
      doc.open();
      if (__mrtWriteParser(PARSER.has, doc) !== 2) return;
    }
    const limit = __mrtWriteParser(PARSER.insert, doc, text);
    if (limit >= 0) parseWritten(doc, limit);
  }
  if (!isWorker) define(Document.prototype, "write", function (...text) { documentWrite(this, text.map(String).join("")); });
  if (!isWorker) define(Document.prototype, "writeln", function (...text) { documentWrite(this, text.map(String).join("") + "\n"); });
  // Then, once the document is parsed, its deferred scripts and its load events, in a task.
  if (!isWorker) define(Document.prototype, "close", function () {
    checkHTML(this);
    if (__mrtWriteParser(PARSER.has, this) !== 2) return;
    __mrtWriteParser(PARSER.end, this);
    parseWritten(this, 0);
    if (__mrtWriteParser(PARSER.has, this)) return;
    const win = this.defaultView;
    const mrt = win && win.__mrt;
    if (mrt && mrt.writtenParsingDone) mrt.writtenParsingDone(this);
    const doc = this;
    global.__mrt.queueTask(() => {
      if (doc !== global.document) return;
      global.__mrt.setReadyState("complete");
      fireWindowLoad();
      const frame = global.frameElement;
      if (frame) frame.dispatchEvent(trustEvent(new Event("load")));
    });
  });

  // A src that leaves a frame at its initial about:blank: about:blank (with a query or fragment) and
  // a javascript: URL, whose script runFrameJavascriptURL runs
  const isInitialBlank = src => /^\s*(about:blank([?#].*)?|javascript:.*)\s*$/is.test(src);
  const isJavascriptURL = src => /^\s*javascript:/i.test(src);
  // A frame's javascript: src (DESIGN "javascript: URLs", B296): checked in this window (Trusted
  // Types), then run in a task in the frame's window; a string result is loaded as the frame's new
  // document at its document's URL, which fires the frame's load. Otherwise the document stays and,
  // at the frame's insertion (`initial`), its about:blank's load fires, once, now. The parent's load
  // waits for it.
  function runFrameJavascriptURL(el, src, initial) {
    let href;
    try { href = global.__mrt.javascriptURLChecked(new URL(src.trim()).href); } catch (e) { href = null; }
    const unblock = global.__mrt.blockOnload("frame " + src);
    global.__mrt.queueTask(() => {
      const win = el.contentWindow;
      const doc = el.contentDocument;
      const html = href !== null && win && doc && win.__mrt ? win.__mrt.evaluateJavascriptURL(href) : null;
      if (html !== null && el.contentDocument === doc) {
        global.__mrt.loadFrame(el, html, doc.URL, unblock, "", win.origin === global.origin);
        return;
      }
      if (initial) el.dispatchEvent(trustEvent(new Event("load")));
      unblock();
    });
  }

  // A frame element inserted into a document with a window got its window (the C++ layer's
  // FramesInserted): its initial about:blank's load event at once, as Gecko fires it; a srcdoc or a
  // src other than about:blank is loaded in a task (bridge.js fetches a src).
  // A frame that loads blocks its parent document's load event from now until its own load (the
  // frame's docshell blocks it when its load starts, nsDocShell); loadFrame is handed the unblocking.
  function frameInserted(el) {
    const srcdoc = el.getAttribute("srcdoc");
    const src = el.getAttribute("src");
    if (srcdoc !== null) {
      const unblock = global.__mrt.blockOnload("frame " + (srcdoc !== null ? "srcdoc" : src));
      global.__mrt.queueTask(() => global.__mrt.loadFrame(el, srcdoc, "about:srcdoc", unblock));
    } else if (src !== null && src.trim() !== "" && !isInitialBlank(src)) {
      const unblock = global.__mrt.blockOnload("frame " + (srcdoc !== null ? "srcdoc" : src));
      global.__mrt.queueTask(() => global.__mrt.loadFrame(el, null, src, unblock));
    } else if (src !== null && isJavascriptURL(src)) {
      runFrameJavascriptURL(el, src, true);
    } else {
      el.dispatchEvent(trustEvent(new Event("load")));
    }
  }
  // A frame in the document whose src or srcdoc changed navigates, in a task (LoadSrc from
  // AfterSetAttr): srcdoc first, else its src. An about:blank src loads a new, empty about:blank
  // document of this window's origin and fires load, whatever the frame had (a cross-origin document
  // in another runtime, which ends, a same-origin one, or about:blank itself; GAPS B258), as Firefox
  // navigates to it. Nothing for an about:blank that only changes the
  // fragment of the frame's about:blank (a fragment navigation; GAPS B52). A javascript: URL runs
  // its script (runFrameJavascriptURL).
  function frameSrcChanged(el) {
    const srcdoc = el.getAttribute("srcdoc");
    const src = el.getAttribute("src");
    if (srcdoc !== null) {
      const unblock = global.__mrt.blockOnload("frame " + (srcdoc !== null ? "srcdoc" : src));
      global.__mrt.queueTask(() => global.__mrt.loadFrame(el, srcdoc, "about:srcdoc", unblock));
    } else if (src !== null && src.trim() !== "" && !isInitialBlank(src)) {
      const unblock = global.__mrt.blockOnload("frame " + (srcdoc !== null ? "srcdoc" : src));
      global.__mrt.queueTask(() => global.__mrt.loadFrame(el, null, src, unblock));
    } else if (src !== null && isJavascriptURL(src)) {
      runFrameJavascriptURL(el, src, false);
    } else if (src !== null && /^\s*about:blank([?#].*)?\s*$/is.test(src) && !blankFragmentOnly(el, src.trim())) {
      const unblock = global.__mrt.blockOnload("frame " + src);
      global.__mrt.queueTask(() => global.__mrt.loadFrame(el, "", src.trim(), unblock));
    }
  }
  // whether an about:blank URL with a fragment differs from the frame's about:blank document's URL
  // only in its fragment (a frame in another runtime has no document here)
  function blankFragmentOnly(el, url) {
    const hash = url.indexOf("#");
    if (hash < 0) return false;
    const doc = el.contentDocument;
    if (!doc) return false;
    const current = doc.URL, at = current.indexOf("#");
    return (at < 0 ? current : current.slice(0, at)) === url.slice(0, hash);
  }
  // A frame's document from its HTML (srcdoc) or its URL (bridge.js fetches it): the frame's window
  // takes the new document, sets its URL and runs its scripts; once the frame's window has its load
  // event, the frame element gets its own, and the parent document's load is unblocked.
  // `html`: srcdoc's or about:blank's text, or a fetched response's bytes (a Uint8Array), which the
  // runtime decodes and makes into the document its type makes (B282).
  // `type`: the response's Content-Type (an XML MIME type makes an XML document); none for srcdoc.
  // `sameOrigin`: the response is same-origin with the frame's parent document.
  function loadFrame(el, html, url, unblock = () => {}, type = "", sameOrigin = false) {
    if (html === null) { unblock(); return; }
    const doc = __mrtWindows(WINDOWS.navigate, el, html, type, url, sameOrigin);
    const win = el.contentWindow;
    if (!doc || !win) { unblock(); return; }
    win.__mrt.frameNavigated(url);
    win.__mrt.runDocument(() => {
      imageDocumentSized(doc);
      el.dispatchEvent(trustEvent(new Event("load")));
      unblock();
    });
  }
  // An image document's title once its image has a size (ImageDocument::UpdateTitleAndCharset with
  // the image's width and height): "t.png (PNG Image, 1 × 1 pixels)"; at the image's load when it
  // has none yet (ImageDocument listens for its image's load)
  function imageDocumentSized(doc) {
    const type = doc.contentType;
    if (!type.startsWith("image/") || type === "image/svg+xml") return;
    const img = doc.body && doc.body.firstElementChild;
    const title = doc.head && doc.head.querySelector("title");
    if (!img || img.localName !== "img" || !title) return;
    const sized = () => {
      if (!(img.naturalWidth > 0 && img.naturalHeight > 0)) return false;
      title.textContent = title.textContent.replace(/ Image\)$/, ` Image, ${img.naturalWidth}\u00a0\u00d7\u00a0${img.naturalHeight} pixels)`);
      return true;
    };
    if (!sized()) img.addEventListener("load", sized, { once: true });
  }

  // ---- Trusted Types (Gecko's dom/security/trusted-types) ----
  //
  // The three types, policies and the factory, in windows and workers ([Exposed=(Window,Worker)]).
  // Each Trusted object's type and string are in `trustedData` (Gecko's mData), so the sinks and the
  // eval hooks can read them before the interfaces are made, in any window of the runtime. The document's CSP (bridge.js gives it,
  // as Firefox parsed it: `setPolicies`) decides which policy names may be made (`trusted-types`) and
  // whether the sinks take strings (`require-trusted-types-for 'script'`); bridge.js wraps the sinks
  // in a window that requires Trusted objects. Not built (GAPS B91): a worker's CSP, the violation
  // reports sent to a report-uri.
  // (shared by the runtime's windows: a frame's sink takes the parent's Trusted objects, as Gecko
  // unwraps them across realms)
  const trustedData = share("trustedData", () => new WeakMap());
  const TRUSTED_TYPE_NAMES = ["TrustedHTML", "TrustedScript", "TrustedScriptURL"];
  // the document's policies with a Trusted Types directive: [{ reportOnly, require, names }] (`names`:
  // the `trusted-types` values, null without that directive)
  let ttPolicies = [];
  let ttFactory = null;
  const ttCreatedNames = [];
  // a script the runtime runs itself (a page's <script>, a string timer): the next eval is not checked
  let ttEvalExempt = false;
  const ttRequireState = () => {
    let state = 0; // 0 none, 1 report only, 2 enforce (RequireTrustedTypesForDirectiveState)
    for (const p of ttPolicies) if (p.require) state = mathMax(state, p.reportOnly ? 1 : 2);
    return state;
  };
  // the securitypolicyviolation event at the document, in a task (Gecko's CSP queues it)
  const ttViolation = (policy, directive, blockedURI, sample) => {
    if (isWorker || !global.document) return;
    const doc = global.document;
    const init = { bubbles: true, composed: true, cancelable: false };
    const fields = { documentURI: doc.URL, referrer: "", blockedURI, effectiveDirective: directive, violatedDirective: directive,
      originalPolicy: policy.text || "", sourceFile: "", sample, disposition: policy.reportOnly ? "report" : "enforce",
      statusCode: 200, lineNumber: 0, columnNumber: 0 };
    addTimer(() => {
      const C = global.SecurityPolicyViolationEvent;
      const e = C ? new C("securitypolicyviolation", { ...init, ...fields }) : setEventFields(new Event("securitypolicyviolation", init), fields);
      trustEvent(e);
      doc.dispatchEvent(e);
    }, 0, [], false);
    report("console", "error", [`Content-Security-Policy: The page's settings blocked the ${directive === "trusted-types" ? "creation of a Trusted Types policy" : "use of a string at a Trusted Types sink"} (${sample}).`]);
  };
  // CSPViolationData::MaybeTruncateSample: 40 UTF-16 units, without splitting a surrogate pair
  const ttTruncateSample = text => {
    if (text.length <= 40) return text;
    const code = text.charCodeAt(39);
    return text.slice(0, code >= 0xd800 && code <= 0xdbff ? 41 : 40);
  };
  // ReportSinkTypeMismatchViolations' sample: the sink, "|", and the input (a Function's without the
  // source text's prefix), truncated
  const FUNCTION_PREFIXES = ["function anonymous", "async function anonymous", "function* anonymous", "async function* anonymous"];
  const ttSinkSample = (sink, input) => {
    const prefix = sink === "Function" ? FUNCTION_PREFIXES.find(p => input.startsWith(p)) : undefined;
    return sink + "|" + ttTruncateSample(prefix ? input.slice(prefix.length) : input);
  };
  // nsCSPPolicy::ShouldCreateViolationForNewTrustedTypesPolicy
  const ttPolicyNameViolates = (names, name) => {
    if (names.includes("'none'")) return true;
    if (ttCreatedNames.includes(name) && !names.includes("'allow-duplicates'")) return true;
    return !(names.includes("*") || names.includes(name));
  };
  // TrustedTypePolicy::DetermineTrustedPolicyValue: the callback's string, or null (void)
  const ttDetermineValue = (callback, input, args, throwIfMissing, context) => {
    if (typeof callback !== "function") {
      if (throwIfMissing) throw new TypeError(`${context}: Function missing.`);
      return null;
    }
    const r = callback.call(undefined, input, ...args);
    return r === null || r === undefined ? null : String(r);
  };
  const ttMake = (type, data) => {
    const o = objectCreate(global[type].prototype);
    trustedData.set(o, [type, data]);
    return o;
  };
  const ttPolicyOptions = new WeakMap();
  // TrustedTypeUtils::GetTrustedTypesCompliantString: the string sink `sink` of `type` gets for
  // `input`: a Trusted object's of that type; any other value as a string, through the default
  // policy when the document requires Trusted objects, and refused (a violation, and a TypeError
  // unless report only) when the default policy gives none
  function trustedTypesCompliantString(input, type, sink, context) {
    const d = input !== null && typeof input === "object" ? trustedData.get(input) : undefined;
    if (d && d[0] === type) return d[1];
    const string = String(input);
    const state = ttRequireState();
    if (state === 0) return string;
    const def = ttFactory && ttFactory.defaultPolicy;
    if (def) {
      const options = ttPolicyOptions.get(def);
      const value = ttDetermineValue(options["create" + type.slice("Trusted".length)], string, [type, sink], false);
      if (value !== null) return value;
    }
    for (const p of ttPolicies) if (p.require) ttViolation(p, "require-trusted-types-for", "trusted-types-sink", ttSinkSample(sink, string));
    if (state === 1) return string;
    throw new TypeError(`${context}: Sink type mismatch violation blocked by CSP`);
  }

  const ensureTrustedTypes = lazyGlobals([...TRUSTED_TYPE_NAMES, "TrustedTypePolicy", "TrustedTypePolicyFactory"], () => {
    const brand = (o, name, member) => {
      const d = o !== null && typeof o === "object" ? trustedData.get(o) : undefined;
      if (!d || d[0] !== name) throw new TypeError(`'${member}' called on an object that does not implement interface ${name}.`);
      return d[1];
    };
    for (const name of TRUSTED_TYPE_NAMES) {
      const C = { [name]: function () { throw new TypeError("Illegal constructor."); } }[name];
      const methods = {
        toString() { return brand(this, name, "toString"); },
        toJSON() { return brand(this, name, "toJSON"); },
      };
      for (const m of ["toString", "toJSON"]) defineOwn(C.prototype, m, { value: methods[m], writable: true, enumerable: true, configurable: true });
      defineOwn(C.prototype, Symbol.toStringTag, { value: name, configurable: true });
      define(global, name, C);
    }

    const policyNames = new WeakMap();
    const TrustedTypePolicy = { TrustedTypePolicy: function () { throw new TypeError("Illegal constructor."); } }.TrustedTypePolicy;
    const policyOf = (o, member) => {
      if (o === null || typeof o !== "object" || !policyNames.has(o)) throw new TypeError(`'${member}' called on an object that does not implement interface TrustedTypePolicy.`);
      return o;
    };
    defineOwn(TrustedTypePolicy.prototype, "name", {
      get: objectGetOwnPropertyDescriptor({ get name() { return policyNames.get(policyOf(this, "get name")); } }, "name").get,
      enumerable: true, configurable: true,
    });
    for (const type of TRUSTED_TYPE_NAMES) {
      const member = "create" + type.slice("Trusted".length);
      const f = { [member](input, ...args) {
        policyOf(this, member);
        if (arguments.length < 1) throw new TypeError(`TrustedTypePolicy.${member}: At least 1 argument required, but only 0 passed`);
        // TrustedTypePolicy::CreateTrustedType: void is the empty string
        const value = ttDetermineValue(ttPolicyOptions.get(this)[member], String(input), args, true, `TrustedTypePolicy.${member}`);
        return ttMake(type, value === null ? "" : value);
      } }[member];
      defineOwn(TrustedTypePolicy.prototype, member, { value: f, writable: true, enumerable: true, configurable: true });
    }
    defineOwn(TrustedTypePolicy.prototype, Symbol.toStringTag, { value: "TrustedTypePolicy", configurable: true });
    define(global, "TrustedTypePolicy", TrustedTypePolicy);

    // TrustedTypePolicyFactory, one per global (nsGlobalWindowInner::TrustedTypes)
    const TrustedTypePolicyFactory = { TrustedTypePolicyFactory: function () { throw new TypeError("Illegal constructor."); } }.TrustedTypePolicyFactory;
    const P = TrustedTypePolicyFactory.prototype;
    let defaultPolicy = null, emptyHTML = null, emptyScript = null;
    const factoryOf = (o, member) => {
      if (o !== ttFactory) throw new TypeError(`'${member}' called on an object that does not implement interface TrustedTypePolicyFactory.`);
    };
    const methods = {
      createPolicy(policyName, policyOptions) {
        factoryOf(this, "createPolicy");
        if (arguments.length < 1) throw new TypeError("TrustedTypePolicyFactory.createPolicy: At least 1 argument required, but only 0 passed");
        const name = String(policyName);
        // the TrustedTypePolicyOptions dictionary: each member a callback or undefined
        if (policyOptions !== undefined && policyOptions !== null && typeof policyOptions !== "object" && typeof policyOptions !== "function") {
          throw new TypeError("TrustedTypePolicyFactory.createPolicy: Argument 2 can't be converted to a dictionary.");
        }
        const options = {};
        for (const m of ["createHTML", "createScript", "createScriptURL"]) {
          const v = policyOptions == null ? undefined : policyOptions[m];
          if (v === undefined) continue;
          if (typeof v !== "function") throw new TypeError(`TrustedTypePolicyFactory.createPolicy: '${m}' member of TrustedTypePolicyOptions is not ${v !== null && typeof v === "object" ? "callable" : "an object"}.`);
          options[m] = v;
        }
        // ShouldTrustedTypePolicyCreationBeBlockedByCSP: a violation for each policy whose
        // trusted-types directive does not allow the name; blocked if one of them is enforced
        let blocked = false;
        for (const p of ttPolicies) {
          if (!p.names || !ttPolicyNameViolates(p.names, name)) continue;
          ttViolation(p, "trusted-types", "trusted-types-policy", ttTruncateSample(name));
          if (!p.reportOnly) blocked = true;
        }
        if (blocked) throw new TypeError(`TrustedTypePolicyFactory.createPolicy: Content-Security-Policy blocked creating policy named '${name}'`);
        if (name === "default" && defaultPolicy) throw new TypeError("TrustedTypePolicyFactory.createPolicy: Tried to create a second default policy");
        const policy = objectCreate(TrustedTypePolicy.prototype);
        policyNames.set(policy, name);
        ttPolicyOptions.set(policy, options);
        if (name === "default") defaultPolicy = policy;
        ttCreatedNames.push(name);
        return policy;
      },
      isHTML(value) { factoryOf(this, "isHTML"); return !!(value && typeof value === "object" && trustedData.get(value)?.[0] === "TrustedHTML"); },
      isScript(value) { factoryOf(this, "isScript"); return !!(value && typeof value === "object" && trustedData.get(value)?.[0] === "TrustedScript"); },
      isScriptURL(value) { factoryOf(this, "isScriptURL"); return !!(value && typeof value === "object" && trustedData.get(value)?.[0] === "TrustedScriptURL"); },
      // TrustedTypePolicyFactory::GetAttributeType and GetTrustedTypeDataForAttribute
      getAttributeType(tagName, attribute, elementNs = "", attrNs = "") {
        factoryOf(this, "getAttributeType");
        const attrNsId = attrNs == null || attrNs === "" ? "none" : String(attrNs) === "http://www.w3.org/1999/xlink" ? "xlink" : null;
        if (!attrNsId) return null;
        const ns = elementNs == null || elementNs === "" || String(elementNs) === "http://www.w3.org/1999/xhtml" ? "html"
          : String(elementNs) === "http://www.w3.org/2000/svg" ? "svg" : String(elementNs) === "http://www.w3.org/1998/Math/MathML" ? "mathml" : null;
        if (!ns) return null;
        const data = trustedTypeDataForAttribute(String(tagName).toLowerCase(), ns, String(attribute).toLowerCase(), attrNsId);
        return data ? data[0] : null;
      },
      // TrustedTypePolicyFactory::GetPropertyType
      getPropertyType(tagName, property, elementNs = "") {
        factoryOf(this, "getPropertyType");
        const tag = String(tagName).toLowerCase(), prop = String(property);
        if (elementNs == null || elementNs === "" || String(elementNs) === "http://www.w3.org/1999/xhtml") {
          if (tag === "iframe" && prop === "srcdoc") return "TrustedHTML";
          if (tag === "script" && (prop === "innerText" || prop === "text" || prop === "textContent")) return "TrustedScript";
          if (tag === "script" && prop === "src") return "TrustedScriptURL";
        }
        return prop === "innerHTML" || prop === "outerHTML" ? "TrustedHTML" : null;
      },
    };
    for (const [m, f] of objectEntries(methods)) defineOwn(P, m, { value: f, writable: true, enumerable: true, configurable: true });
    const accessor = (name, get) => defineOwn(P, name, {
      get: objectGetOwnPropertyDescriptor({ get [name]() { factoryOf(this, "get " + name); return get(); } }, name).get,
      enumerable: true, configurable: true,
    });
    // [StoreInSlot]: the same object at each read
    accessor("emptyHTML", () => (emptyHTML ??= ttMake("TrustedHTML", "")));
    accessor("emptyScript", () => (emptyScript ??= ttMake("TrustedScript", "")));
    accessor("defaultPolicy", () => defaultPolicy);
    defineOwn(P, Symbol.toStringTag, { value: "TrustedTypePolicyFactory", configurable: true });
    define(global, "TrustedTypePolicyFactory", TrustedTypePolicyFactory);
    ttFactory = objectCreate(P);
  });
  // window.trustedTypes and self.trustedTypes (WindowOrWorkerGlobalScope): made on first read
  defineOwn(global, "trustedTypes", {
    get: objectGetOwnPropertyDescriptor({ get trustedTypes() { ensureTrustedTypes(); return ttFactory; } }, "trustedTypes").get,
    enumerable: true, configurable: true,
  });
  // the event handler content attribute names (Gecko's EventNameList.inc without the XUL-only ones,
  // nsContentUtils::IsEventAttributeName): tools/gen_event_attribute_names.py
  // @EVENT_ATTRIBUTE_NAMES@
  // TrustedTypeUtils::GetTrustedTypeDataForAttribute: [type, sink] or null; ns "html", "svg", "mathml";
  // attrNs "none" or "xlink"
  function trustedTypeDataForAttribute(localName, ns, name, attrNs) {
    if (attrNs === "none" && name.startsWith("on") && EVENT_ATTRIBUTE_NAMES.has(name.slice(2))) return ["TrustedScript", "Element " + name];
    if (ns === "html" && localName === "iframe" && attrNs === "none" && name === "srcdoc") return ["TrustedHTML", "HTMLIFrameElement srcdoc"];
    if (ns === "html" && localName === "script" && attrNs === "none" && name === "src") return ["TrustedScriptURL", "HTMLScriptElement src"];
    if (ns === "svg" && localName === "script" && name === "href") return ["TrustedScriptURL", "SVGScriptElement href"];
    return null;
  }
  const trustedTypes = {
    compliant: trustedTypesCompliantString,
    dataForAttribute: trustedTypeDataForAttribute,
    requireState: ttRequireState,
    // the document's CSP as Firefox parsed it (Document.cspJSON's policies)
    setPolicies(policies) { ttPolicies = policies; },
    get policies() { return ttPolicies; },
    // the C++ layer's eval hooks (JSSecurityCallbacks): a TrustedScript's string, for eval
    // (TrustedTypeUtils::HostGetCodeForEval), or undefined
    scriptData(o) { const d = trustedData.get(o); return d && d[0] === "TrustedScript" ? d[1] : undefined; },
    // a Trusted object's string when it is of `type`, else undefined
    dataOf(o, type) { const d = o !== null && typeof o === "object" ? trustedData.get(o) : undefined; return d && d[0] === type ? d[1] : undefined; },
    // AreArgumentsTrustedForEnsureCSPDoesNotBlockStringCompilation: whether eval or Function may
    // compile `code` (`isFunction`: the Function constructor, its body and parameters with the
    // arguments they came from)
    evalAllowed(code, isFunction, bodyString, bodyArg, parameterStrings, parameterArgs) {
      if (ttEvalExempt) { ttEvalExempt = false; return true; }
      if (ttRequireState() === 0) return true;
      const trusted = (arg, string) => arg !== null && typeof arg === "object" && trustedData.get(arg)?.[0] === "TrustedScript" && trustedData.get(arg)[1] === string;
      let isTrusted;
      if (!isFunction) isTrusted = bodyArg !== null && typeof bodyArg === "object";
      else {
        isTrusted = bodyString === null || trusted(bodyArg, bodyString);
        for (let i = 0; isTrusted && i < parameterArgs.length; i++) isTrusted = trusted(parameterArgs[i], parameterStrings[i]);
      }
      if (isTrusted) return true;
      try {
        return trustedTypesCompliantString(code, "TrustedScript", isFunction ? "Function" : "eval", "eval") === code;
      } catch (e) {
        return false;
      }
    },
    exemptNextEval() { ttEvalExempt = true; },
  };

  // ---- what the driver calls ----

  define(global, "__mrt", {
    // a document's parser's script nesting level, and its ignore-destructive-writes counter, as
    // bridge.js runs scripts (document.write above)
    scriptNesting(doc, delta) { writeState(doc).nesting += delta; },
    ignoreWrites(doc, delta) { writeState(doc).ignore += delta; },
    elementsByTagName: (root, name, html) => elementsByTagName(root, name, html),
    // the receiver checks (bridge.js registers its objects and guards its interfaces), and the
    // interfaces made on first use (bridge.js's pieces, task 4c904)
    brands: { brand, implementsInterface, guardInterface, nameMembers, nameGlobal, forwardToReceiverRealm, realmMember, supersedeInterface,
              lazyGlobals, onHTMLInterface },
    // the C++ layer's call once it has made an HTML element interface, and bridge.js's finish for one
    // made after it has loaded
    htmlInterfaceMade,
    setHTMLFinish(f) { htmlFinish = f; },
    makeDeclaration,
    // Web IDL's buffer source conversion checks ([AllowResizable], [AllowShared])
    bufferChecks,
    setAnimationEventPrototype(name, proto) {
      let protos = animationEventPrototypes.get(global);
      if (!protos) animationEventPrototypes.set(global, (protos = objectCreate(null)));
      protos[name] = proto;
    },
    // an event's record and the helpers over it (bridge.js's event interfaces)
    events: { state: eventState, recordOf: e => eventStates.get(e), initDict: eventInitDict, notEnoughArguments, defineAttributes: defineEventAttributes, setFields: setEventFields,
      trust: trustEvent, trustedDispatch: e => eventStates.get(e)?._trustedDispatch === true,
      // whether `target` has a listener (or handler) of `type` that is not passive: the WebDriver
      // executor's cancelability of a trusted wheel or touch event (bridge.js, task df66f)
      hasActiveListener(target, type) {
        const list = listenersOf(target, false);
        if (!list) return false;
        for (let i = 0; i < list.length; i += STRIDE) if (list[i] === type && !(list[i + 2] & (PASSIVE | REMOVED))) return true;
        return false;
      } },
    // slotchange at a slot of the signal slot list (the C++ layer's FireSlotChangeEvents)
    slotChange(slot) { return slot.dispatchEvent(trustEvent(new Event("slotchange", { bubbles: true }))); },
    // Before hibernation drops the style data: a flush, so the transitions and animations the
    // page's last changes start exist and are kept with the sheets through it (Host::hibernate);
    // their events wait for the first tick after the wake.
    prepareTransitions() {
      if ((animationEvents.enabled || animationsRunning()) && !visibility.background) nativeComputed(5, null, "", "");
    },
    url: { URL_RE, removeDots, resolve },
    trustedTypes,
    // an approximated API was used (bridge.js counts them in its report)
    stub() {},
    // a paint wanted at the next refresh tick (webgl.js: its queue flushed)
    requestPaint(paint) { refresh.paints.add(paint); },
    // a scroll event posted for the next refresh tick's scroll steps (bridge.js's root scroll)
    requestScroll(scroll) { refresh.scrolls.push(scroll); },
    // whether a value is a ReadableStream; replaced when the streams are made (until then none exists)
    isReadableStream: () => false,
    // for the C++ layer's module loader: a specifier parsed against a base (base null: as an
    // absolute URL only), or null when it does not parse; a URL's base needs a host
    resolveURL(spec, base) {
      spec = String(spec).trim();
      // a hierarchical URL serialized as the URL parser does: scheme and host lower case, the dot
      // segments of the path removed, "/" for an empty path
      const normalize = url => {
        const m = URL_RE.exec(url);
        if (!m || m[3] === undefined) return url;
        return m[1].toLowerCase() + "//" + (m[2] !== undefined ? m[2] + "@" : "") + m[3].toLowerCase() +
          (m[4] ? ":" + m[4] : "") + removeDots(m[5] || "/") + (m[6] || "") + (m[7] || "");
      };
      if (base === null) return /^[a-zA-Z][a-zA-Z0-9+.-]*:/.test(spec) ? normalize(spec) : null;
      const b = URL_RE.exec(base);
      if (!b || b[3] === undefined) return null;
      try { return normalize(resolve(spec, base)); } catch (e) { return null; }
    },
    baseURL: () => documentBaseURL,
    // a module's source: {url, text} or null (a data: URL only; bridge.js fetches the others)
    fetchModule(url, moduleType) {
      const d = url.startsWith("data:") ? readDataURL(url) : null;
      return d && mimeTypeMatches(d.type, moduleType) ? { url, text: d.text } : null;
    },
    readDataURL,
    mimeTypeMatches,
    runModuleScript,
    isModuleScript,
    // page code the runtime calls (bridge.js): a callback with its microtask checkpoint
    enterCallback,
    leaveCallback,
    callPage,
    insertedScript(el) {
      if (isModuleScript(el) && !alreadyStarted.has(el)) addTimer(() => runModuleScript(el), 0, [], false);
    },
    insertedLink(el) {},
    // (the insertion steps above, for bridge.js's replaceChild, replaceChildren and the script
    // text setters)
    insertionSteps,
    scriptChildrenChanged,
    runTimers,
    // for the driver's loops (and one that merges runtimes' event loops, DESIGN "Cross-origin frames
    // in runtimes of their own"): the time of the next task, -1 when none is left; the clock set to
    // `ms` from now on (a frame runtime starts at its parent's time, a worker at its parent's when it
    // was made), never back; a task queued at a time on the clock
    nextTimerTime() { const next = nextDueTimer(); return next ? next[2] : -1; },
    setClock(ms) {
      const to = Number(ms) || 0;
      if (to > clockNow()) { clock.realFrom -= to - clock.now; clock.now = to; }
    },
    // the bridge request just answered kept the global waiting `ms` (bridge.js bridge): not the page's time
    bridgeTime(ms) { clock.blocked += mathMax(0, ms); },
    bridgeWaitMs() { return clock.blocked; },
    queueAt(fn, at) { addTimer(fn, mathMax(0, (Number(at) || 0) - clock.now), [], false); },
    // the same, a task of the runtime's own (runtimeTask)
    queueRuntimeAt(fn, at) { runtimeTask(addTimer(fn, mathMax(0, (Number(at) || 0) - clock.now), [], false)); },
    runNextTimer,
    // once profileTimers was called, what the timer runNextTimer ran last was, for the interactive
    // loop's profile (realsite's MRT_TIMER_PROFILE, GAPS A22): its kind, delay and the start of its
    // callback's source
    profileTimers() { clock.profile = true; },
    // how late on the clock the timer runNextTimer ran last started (realsite's MRT_LOOP_TRACE)
    lastTimerLate() { return clock.lastLate || 0; },
    lastTimerKey() {
      const t = clock.lastRun;
      if (!t) return "";
      const kind = t.frame ? "frame" : t.every ? "interval" : t.timeout ? "timeout" : t.page ? "page" : "runtime";
      const f = t.callback;
      const src = typeof f === "function" ? (f.name || "") + " " + Function.prototype.toString.call(f).replace(/\s+/g, " ").slice(0, 100) : "";
      return `${kind} ${t.delay} ${src}`;
    },
    // a task of the C++ layer's (the rejection events) as a 0 ms timer, behind those already due;
    // the prelude's own queue, so a page that replaces setTimeout does not see it
    queueTask(fn, arg) { addTimer(fn, 0, [arg], false); },
    // A task of the owner's input (bridge.js inputEvents), ahead of every task queued before the
    // input came (`ahead`: taskOrder() then), as Gecko's InputTaskManager runs input events before
    // the normal-priority tasks waiting (TaskController, EventQueuePriority::InputHigh), not before
    // the refresh driver's animation frames and tick (EventQueuePriority::Vsync). The other
    // tasks keep their order, so one queued since (a 0 ms timer set by the input's previous task)
    // runs before it only when no older task is due (task 0f15b: during YouTube's playback each of
    // a click's or key's tasks waited behind seconds of overdue frames and media tasks).
    queueInputTask(fn, ahead) { const id = addTimer(fn, 0, [], false); timers.get(id).ahead = ahead; },
    // the queue order the next task gets (queueInputTask's `ahead`)
    taskOrder() { return clock.next; },
    // the scheduler's (bridge.js): a task at a priority (PRIORITY_NORMAL's scale), after `ms`; the
    // count of queued user-visible and user-blocking tasks the timeouts wait for
    queuePriorityTask(fn, priority, ms = 0) { addTimer(fn, ms, [], false, false, priority); },
    // a timeout of the browser's own (Timeout::Reason::eAbortSignalTimeout): in the window's
    // timeouts, so it waits for the scheduler's tasks as they do, but at nesting level 0, unclamped
    queueTimeout(fn, ms) { addTimer(fn, ms, [], false, true, PRIORITY_NORMAL, false); },
    webTasks,
    // a worker's global: how its uncaught exceptions are reported (bridge.js's worker section)
    setWorkerErrorReport(fn) { workerErrorReport = fn; },
    // the runtime's own console report (reportException above): bridge.js's
    report,
    // an exception the C++ layer wrote to the console itself (a MutationObserver or custom element
    // callback's, a module script's): the report observer is told
    reported(what, e) { notifyReport("uncaught", "error", [what, e, e && e.stack]); },
    // The runtime's report observer, and its window observer, which is given each window the
    // runtime makes from now on (a same-origin frame's) before the window's scripts run: the
    // driver's helper (bench/runtime_control.js), for page.diagnostics. One of each per runtime.
    observeReports(onReport, onWindow) { shared.reportObserver = onReport; shared.windowObserver = onWindow; },
    // unhandledrejection (cancelable) and rejectionhandled at the window, from the C++ layer's
    // rejection tracking (Gecko's NotifyUnhandledRejections and PromiseRejectionTrackerCallback)
    rejectionEvent(type, promise, reason) {
      const init = { cancelable: type === "unhandledrejection", promise, reason };
      const event = global.PromiseRejectionEvent ? new global.PromiseRejectionEvent(type, init) : objectAssign(new Event(type, init), { promise, reason });
      global.dispatchEvent(trustEvent(event));
    },
    shared,
    clockNow,
    fireWindowLoad,
    defineEventHandlers,
    eventAttrChanged,
    preventExecution,
    frameInserted,
    frameSrcChanged,
    loadFrame,
    // a frame's window, after its document changed: its URL (bridge.js knows URLs)
    frameNavigated(url) {},
    // the resize steps reached this window (__mrtRefresh): Gecko's resize event, at the window
    fireResize() { dispatchEvent.call(global, trustEvent(new Event("resize"))); },
    // The page hibernates (Page::hibernate) as its tab goes to the background: every window of the
    // runtime is in the background at once, and each document is told in a task of its own, in tree
    // order (nsDocShell::ActivenessMaybeChanged on each docshell: SetIsBackground, then
    // PostVisibilityUpdateEvent).
    hide() {
      if (visibility.background) return;
      visibility.background = true;
      __mrtEachWindow("windowHidden");
    },
    // The page wakes (Page::wake) as its tab is shown again: every window leaves the background at
    // once (SetIsBackground(false)), and each document is told in a task of its own, in the same
    // order. What waited is due: the timeouts the 1 s gate held at once (UpdateBackgroundState
    // schedules the executor again), and the animation frame callbacks at the new PresShell's refresh
    // driver's first tick, a frame on, so after each document's visibilitychange.
    show() {
      if (!visibility.background) return;
      visibility.background = false;
      for (const t of timers.values()) {
        if (t.frame && t.at < clock.now + 16) t.at = clock.now + 16;
        else if (t.at < clock.now) t.at = clock.now;
      }
      __mrtEachWindow("windowShown");
    },
    windowShown() {
      visibility.batches.delete(global);
      visibility.gates.delete(global);
      addTimer(() => {
        documentHidden = false;
        dispatchEvent.call(document, trustEvent(new Event("visibilitychange", { bubbles: true })));
      }, 0, [], false);
    },
    // this window went to the background: its timeouts' executor is scheduled again, 1 s on
    // (TimeoutManager::UpdateBackgroundState), and a task makes its document hidden and fires
    // visibilitychange at it, bubbling, not cancelable (Document::UpdateVisibilityState)
    windowHidden() {
      visibility.gates.set(global, clock.now + BACKGROUND_TIMEOUT_MS);
      addTimer(() => {
        documentHidden = true;
        dispatchEvent.call(document, trustEvent(new Event("visibilitychange", { bubbles: true })));
      }, 0, [], false);
    },
    // a frame's document's scripts, then its load events, then `loaded` (bridge.js loads them in
    // order, and waits for what blocks the load)
    runDocument(loaded) {
      for (const el of document.querySelectorAll("script")) global.__mrt.insertedScript(el);
      global.__mrt.fireLoadEvents();
      loaded();
    },
    // what blocks the document's load event (bridge.js counts it): here nothing does
    blockOnload() { return () => {}; },
    setReadyState() {},
    // DOMContentLoaded on the document, then load on the window, as after a page's last script
    fireLoadEvents() {
      document.dispatchEvent(trustEvent(new Event("DOMContentLoaded", { bubbles: true })));
      fireWindowLoad();
    },
  });
  // (a frame's window: its parent's helper sees its console before its scripts run)
  if (global.__mrtShared && typeof shared.windowObserver === "function") {
    try { shared.windowObserver(global); } catch (_) {}
  }
})(this);
