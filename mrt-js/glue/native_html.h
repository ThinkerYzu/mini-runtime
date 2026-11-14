// HTML's members on the node interfaces in C++ (A27 native bindings stage 6, task bd9f6,
// NATIVE-DOM-BINDINGS.md "Stage 6"). Included once, by native_nodes.h, after native_style.h; not a
// header of its own.
//
// Checkpoint 6b: the event handler IDL attributes of the node interfaces (GlobalEventHandlers on
// HTMLElement and Document, WindowEventHandlers on <body> and <frameset>, ShadowRoot's onslotchange,
// Element's onfullscreenchange and onfullscreenerror). Each is a native getter and setter, as Gecko's
// binding has, whose reserved slots hold the handler's name and the interface it checks `this`
// against. The handlers themselves stay where stage 3 left them, in prelude.js's per-target table
// (eventHandlers, the listener lists' handler entries): the accessors call one adapter,
// __mrt.handlerAccess(self, name, mode, value, set), which finds the target (an HTML <body> or
// <frameset> forwards the window's handlers to its document's window) and reads or sets the handler.

// The reserved slots of an event handler accessor: its name (a string); its interface's prototype
// slot, its forwarding mode (EH_MODE_*) and EH_LENIENT as slot | mode << 16 | lenient.
enum { EH_NAME, EH_CHECK };
// [LegacyLenientThis] (Gecko's GlobalEventHandlers.webidl and Document.webidl, prelude.js's
// LENIENT_THIS): for any other `this` the getter returns undefined and the setter does nothing
static const int32_t EH_LENIENT = 1 << 20;
static bool IsLenientHandler(int slot, const std::string& name) {
  if (name == "onmouseenter" || name == "onmouseleave") {
    return slot == SLOT_HTML_ELEMENT || slot == SLOT_SVG_ELEMENT || slot == SLOT_DOCUMENT;
  }
  return name == "onreadystatechange" && slot == SLOT_DOCUMENT;
}
// How <body> and <frameset> forward: not at all (Document, ShadowRoot, Element), the window's
// forwarded names only (HTMLElement's GlobalEventHandlers), all of them (HTMLBodyElement's and
// HTMLFrameSetElement's own WindowEventHandlers).
enum { EH_MODE_NONE, EH_MODE_FORWARDED, EH_MODE_ALL };

static bool EventHandlerAccess(JSContext* cx, unsigned argc, JS::Value* vp, bool set) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JSObject* callee = &args.callee();
  int32_t check = js::GetFunctionNativeReserved(callee, EH_CHECK).toInt32();
  int slot = check & 0xffff, mode = (check >> 16) & 0xf;
  uint32_t id = NodeOf(args.thisv());
  if (!id || !NodeImplementsSlot(id, slot)) {
    if (check & EH_LENIENT) {
      args.rval().setUndefined();
      return true;
    }
    JSAutoRealm ar(cx, callee);
    JS::RootedString fid(cx, JS_GetMaybePartialFunctionId(JS_GetObjectFunction(callee)));
    JS::UniqueChars member = fid ? JS_EncodeStringToUTF8(cx, fid) : nullptr;
    return ThrowTypeError(cx, "'%s' called on an object that does not implement interface %s.", member ? member.get() : "",
                          TrampolineInterface(slot));
  }
  // (the adapter of the member's window)
  JSAutoRealm ar(cx, callee);
  JS::RootedValueArray<5> argv(cx);
  argv[0].set(args.thisv());
  argv[1].set(js::GetFunctionNativeReserved(callee, EH_NAME));
  argv[2].setInt32(mode);
  argv[3].set(set ? args.get(0) : JS::UndefinedValue());
  argv[4].setBoolean(set);
  if (!JS_WrapValue(cx, argv[0]) || !JS_WrapValue(cx, argv[3])) return false;
  if (!CallMrtHook(cx, "handlerAccess", argv, args.rval())) {
    return JS_IsExceptionPending(cx) ? false : ThrowTypeError(cx, "no event handlers");
  }
  if (set) args.rval().setUndefined();
  return JS_WrapValue(cx, args.rval());
}
static bool EventHandler_get(JSContext* cx, unsigned argc, JS::Value* vp) { return EventHandlerAccess(cx, argc, vp, false); }
static bool EventHandler_set(JSContext* cx, unsigned argc, JS::Value* vp) { return EventHandlerAccess(cx, argc, vp, true); }

// The prototype slot of `proto` in `global`, or -1 when it is no node interface's prototype.
static int NodePrototypeSlot(JSObject* global, JSObject* proto) {
  for (int slot = SLOT_NODE; slot < SLOT_HTML_INTERFACES + HTML_INTERFACE_COUNT; slot++) {
    JS::Value v = JS::GetReservedSlot(global, slot);
    if (v.isObject() && &v.toObject() == proto) return slot;
  }
  return -1;
}

// __mrtEventHandlers(proto, names, mode): puts a native event handler accessor pair on node
// interface prototype `proto` for each of `names` (an array of strings), {enumerable, configurable},
// in order, and returns the functions as an array, which prelude.js records as native members; null
// when `proto` is not a node interface's prototype (prelude.js then makes its own).
static bool Global_mrtEventHandlers(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JS::RootedObject global(cx, JS::CurrentGlobalOrNull(cx));
  int slot = args.get(0).isObject() ? NodePrototypeSlot(global, &args[0].toObject()) : -1;
  int32_t mode = 0;
  if (slot < 0 || !args.get(1).isObject() || !JS::ToInt32(cx, args.get(2), &mode)) {
    args.rval().setNull();
    return !JS_IsExceptionPending(cx);
  }
  JS::RootedObject proto(cx, &args[0].toObject()), names(cx, &args[1].toObject());
  uint32_t n;
  if (!JS::GetArrayLength(cx, names, &n)) return false;
  JS::RootedObject out(cx, JS::NewArrayObject(cx, 0));
  if (!out) return false;
  JS::RootedValue name(cx);
  JS::RootedId id(cx);
  uint32_t k = 0;
  for (uint32_t i = 0; i < n; i++) {
    std::string s;
    if (!JS_GetElement(cx, names, i, &name) || !ArgUTF8(cx, name, s)) return false;
    JSString* atom = JS_AtomizeAndPinString(cx, s.c_str());
    if (!atom) return false;
    std::string label = "get " + s;
    JSFunction* g = js::NewFunctionWithReserved(cx, EventHandler_get, 0, 0, label.c_str());
    label[0] = 's';
    JSFunction* f = g ? js::NewFunctionWithReserved(cx, EventHandler_set, 1, 0, label.c_str()) : nullptr;
    if (!f) return false;
    JS::RootedObject getter(cx, JS_GetFunctionObject(g)), setter(cx, JS_GetFunctionObject(f));
    for (JSObject* fn : {getter.get(), setter.get()}) {
      js::SetFunctionNativeReserved(fn, EH_NAME, JS::StringValue(atom));
      js::SetFunctionNativeReserved(fn, EH_CHECK, JS::Int32Value(int32_t(slot | (mode << 16)) | (IsLenientHandler(slot, s) ? EH_LENIENT : 0)));
    }
    id = JS::PropertyKey::NonIntAtom(atom);
    if (!JS_DefinePropertyById(cx, proto, id, getter, setter, JSPROP_ENUMERATE) || !JS_SetElement(cx, out, k++, getter) ||
        !JS_SetElement(cx, out, k++, setter)) {
      return false;
    }
  }
  args.rval().setObject(*out);
  return true;
}
