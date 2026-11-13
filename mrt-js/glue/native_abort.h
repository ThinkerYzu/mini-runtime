// AbortSignal and AbortController as native platform objects (DOM #interface-abortsignal,
// #interface-abortcontroller; Gecko's dom/abort), task c925a (A27 native bindings stage 3).
// Included once, by native_interfaces.h, before the registry table that names these members.
//
// A signal is an object of kAbortSignalClass whose reserved slot holds its AbortSignalState: whether
// it is aborted, its reason, its abort algorithms ("followers": the runtime's callbacks, Gecko's
// AbortFollower), and for AbortSignal.any its source and dependent signals. The state's JS values
// are traced through the signal, so a follower lives exactly as long as its signal does; a pending
// AbortSignal.timeout keeps its signal through the timer's callback (a function holding the signal
// in a reserved slot), which the timer list releases when it fires. A controller is an object of
// kAbortControllerClass whose reserved slot is its signal ([SameObject]).
//
// Until dispatch is native (stage 3d), the `abort` event goes through the signal's window's JS
// dispatch (prelude.js's __mrt.fireAbort), and onabort through its handler storage
// (__mrt.handlerGet/handlerSet). The scheduler (TaskSignal, TaskController), Web Locks and
// prelude.js's addEventListener use the signals through __mrtAbort's natives (DefineAbortAdapters).

// ---- the state ----

struct AbortFollower {
  uint32_t id;
  JS::Heap<JSObject*> fn;
  bool active;
};

struct AbortSignalState {
  bool aborted = false;
  // made by AbortSignal.any (Gecko's mDependent)
  bool dependent = false;
  // undefined while aborted without one, until the reason getter makes the AbortError
  // (MaybeAssignAbortError: once, so every read sees the same exception)
  JS::Heap<JS::Value> reason;
  std::vector<AbortFollower> followers;
  // the followers the abort steps are running (taken from `followers`, so one removed meanwhile
  // is marked inactive here)
  std::vector<AbortFollower> running;
  // held strongly, as the JS glue held them (DOM says weakly; Gecko's dependents are strong)
  std::vector<JS::Heap<JSObject*>> sources, dependents;
  // the bytes counted in sAbortSignalBytes
  size_t accounted = 0;
  size_t Bytes() const {
    return sizeof(*this) + (followers.capacity() + running.capacity()) * sizeof(AbortFollower) +
           (sources.capacity() + dependents.capacity()) * sizeof(JS::Heap<JSObject*>);
  }
};

// Live signal states and their allocated bytes, every thread's (the native_bindings report).
static std::atomic<size_t> sAbortSignalsLive{0}, sAbortSignalBytes{0};
// follower ids, never 0 (0: "nothing followed", the signal was aborted)
static std::atomic<uint32_t> sNextAbortFollower{0};

static void AccountAbortSignal(AbortSignalState* st) {
  size_t b = st->Bytes();
  sAbortSignalBytes += b;
  sAbortSignalBytes -= st->accounted;
  st->accounted = b;
}

static void AbortSignal_trace(JSTracer* trc, JSObject* obj) {
  auto* st = JS::GetMaybePtrFromReservedSlot<AbortSignalState>(obj, 0);
  if (!st) return;
  JS::TraceEdge(trc, &st->reason, "abort reason");
  for (auto& f : st->followers) JS::TraceEdge(trc, &f.fn, "abort follower");
  for (auto& f : st->running) JS::TraceEdge(trc, &f.fn, "abort follower");
  for (auto& s : st->sources) JS::TraceEdge(trc, &s, "abort source");
  for (auto& s : st->dependents) JS::TraceEdge(trc, &s, "abort dependent");
}
static void AbortSignal_finalize(JS::GCContext* gcx, JSObject* obj) {
  auto* st = JS::GetMaybePtrFromReservedSlot<AbortSignalState>(obj, 0);
  if (!st) return;
  sAbortSignalsLive--;
  sAbortSignalBytes -= st->accounted;
  delete st;
}
static const JSClassOps kAbortSignalOps = {nullptr, nullptr, nullptr, nullptr, nullptr,
                                           nullptr, AbortSignal_finalize, nullptr, nullptr, AbortSignal_trace};
static const JSClass kAbortSignalClass = {"AbortSignal", JSCLASS_HAS_RESERVED_SLOTS(1) | JSCLASS_FOREGROUND_FINALIZE,
                                          &kAbortSignalOps};
static const JSClass kAbortControllerClass = {"AbortController", JSCLASS_HAS_RESERVED_SLOTS(1)};

static AbortSignalState* AbortStateOf(JSObject* signal) {
  return JS::GetClass(signal) == &kAbortSignalClass ? JS::GetMaybePtrFromReservedSlot<AbortSignalState>(signal, 0) : nullptr;
}

// The signal `v` is, seen through a permitted wrapper, when it is one of the current compartment
// (the page's windows share one); null otherwise.
static JSObject* AbortSignalFromValue(JSContext* cx, JS::HandleValue v) {
  if (!v.isObject()) return nullptr;
  JSObject* obj = &v.toObject();
  if (js::IsCrossCompartmentWrapper(obj)) obj = js::CheckedUnwrapStatic(obj);
  if (!obj || JS::GetClass(obj) != &kAbortSignalClass) return nullptr;
  if (JS::GetCompartment(obj) != js::GetContextCompartment(cx)) return nullptr;
  return obj;
}

static bool AbortSignal_implements(JSContext* cx, JS::HandleObject obj, bool* yes) {
  *yes = JS::GetClass(obj) == &kAbortSignalClass;
  return true;
}
static bool AbortController_implements(JSContext* cx, JS::HandleObject obj, bool* yes) {
  *yes = JS::GetClass(obj) == &kAbortControllerClass;
  return true;
}

// The receiver of a member the trampoline has checked, unwrapped.
static JSObject* AbortReceiver(const JS::CallArgs& args) {
  JSObject* obj = &args.thisv().toObject();
  if (js::IsCrossCompartmentWrapper(obj)) obj = js::CheckedUnwrapStatic(obj);
  return obj;
}

static bool EnsureInterface(JSContext* cx, JS::HandleObject global, int i, JS::MutableHandleObject aProto,
                            JS::MutableHandleObject aCtor);
static bool EnsureInterfaceObject(JSContext* cx, JS::HandleObject global, int i, JS::MutableHandleObject aCtor);

// AbortSignal::Create: a new signal of the current realm with prototype `proto`.
static bool NewAbortSignal(JSContext* cx, JS::HandleObject proto, JS::MutableHandleObject rval) {
  rval.set(JS_NewObjectWithGivenProto(cx, &kAbortSignalClass, proto));
  if (!rval) return false;
  auto* st = new AbortSignalState();
  JS::SetReservedSlot(rval, 0, JS::PrivateValue(st));
  sAbortSignalsLive++;
  AccountAbortSignal(st);
  return true;
}
// A new signal with the current realm's AbortSignal.prototype.
static bool NewRealmAbortSignal(JSContext* cx, JS::MutableHandleObject rval) {
  JS::RootedObject global(cx, JS::CurrentGlobalOrNull(cx)), proto(cx), ctor(cx);
  return EnsureInterface(cx, global, IFACE_ABORT_SIGNAL, &proto, &ctor) && NewAbortSignal(cx, proto, rval);
}

// A new DOMException named `aName` with message `aText`, of `global`'s realm (made from the realm's
// own interface, whatever the page did to window.DOMException), wrapped for the current compartment.
static bool NewNativeDOMException(JSContext* cx, JS::HandleObject global, const char* aName, const char* aText,
                                  JS::MutableHandleValue rval) {
  JS::RootedObject obj(cx);
  {
    JSAutoRealm ar(cx, global);
    JS::RootedObject ctor(cx);
    JS::RootedString message(cx, JS_NewStringCopyZ(cx, aText)), name(cx, JS_NewStringCopyZ(cx, aName));
    if (!message || !name || !EnsureInterfaceObject(cx, global, IFACE_DOM_EXCEPTION, &ctor) ||
        !NewException(cx, ctor, name, message, JS::UndefinedHandleValue, JS::UndefinedHandleValue, &obj)) {
      return false;
    }
  }
  rval.setObject(*obj);
  return JS_WrapValue(cx, rval);
}

// AbortSignalImpl::GetReason: undefined when not aborted; the AbortError made on first read when it
// was aborted without a reason (of the signal's realm, as the JS glue's DOMException of the window
// that made the signal).
static bool AbortReasonOf(JSContext* cx, JS::HandleObject signal, JS::MutableHandleValue rval) {
  AbortSignalState* st = AbortStateOf(signal);
  if (!st->aborted) {
    rval.setUndefined();
    return true;
  }
  if (st->reason.get().isUndefined()) {
    JS::RootedObject global(cx, JS::GetNonCCWObjectGlobal(signal));
    JS::RootedValue error(cx);
    {
      JSAutoRealm ar(cx, signal);
      if (!NewNativeDOMException(cx, global, "AbortError", "The operation was aborted. ", &error)) return false;
    }
    st->reason = error;
  }
  rval.set(st->reason);
  return JS_WrapValue(cx, rval);
}

// The `abort` event at `signal`: trusted, through its window's dispatch (prelude.js's
// __mrt.fireAbort) until dispatch is native.
static bool FireAbortEvent(JSContext* cx, JS::HandleObject signal) {
  JS::RootedObject global(cx, JS::GetNonCCWObjectGlobal(signal));
  JSAutoRealm ar(cx, global);
  JS::RootedValue mrt(cx), fire(cx), rval(cx);
  if (!JS_GetProperty(cx, global, "__mrt", &mrt)) return false;
  if (!mrt.isObject()) return true;
  JS::RootedObject mrtObj(cx, &mrt.toObject());
  if (!JS_GetProperty(cx, mrtObj, "fireAbort", &fire)) return false;
  if (!fire.isObject()) return true;
  JS::RootedValue arg(cx, JS::ObjectValue(*signal));
  return JS_CallFunctionValue(cx, nullptr, fire, JS::HandleValueArray(arg), &rval);
}

// AbortSignal::RunAbortSteps: the abort algorithms (a follower removed by an earlier one does not
// run), then the trusted `abort` event. An exception from a follower ends the steps, as the JS glue's
// did.
static bool RunAbortSteps(JSContext* cx, JS::HandleObject signal) {
  AbortSignalState* st = AbortStateOf(signal);
  st->running = std::move(st->followers);
  st->followers.clear();
  AccountAbortSignal(st);
  for (size_t i = 0; i < st->running.size(); i++) {
    if (!st->running[i].active) continue;
    st->running[i].active = false;
    JS::RootedValue fn(cx, JS::ObjectValue(*st->running[i].fn)), rv(cx);
    if (!JS_CallFunctionValue(cx, nullptr, fn, JS::HandleValueArray::empty(), &rv)) {
      st->running.clear();
      return false;
    }
  }
  st->running.clear();
  st->running.shrink_to_fit();
  AccountAbortSignal(st);
  return FireAbortEvent(cx, signal);
}

// AbortSignalImpl::SignalAbort with AbortSignal::SignalAbortWithDependents: the dependents not yet
// aborted take the reason first, then the signal's abort steps run, then each dependent's.
static bool SignalAbort(JSContext* cx, JS::HandleObject signal, JS::HandleValue aReason) {
  AbortSignalState* st = AbortStateOf(signal);
  if (st->aborted) return true;
  JS::RootedValue reason(cx, aReason);
  {
    JSAutoRealm ar(cx, signal);
    if (!JS_WrapValue(cx, &reason)) return false;
  }
  st->aborted = true;
  st->reason = reason;
  JS::RootedVector<JSObject*> dependents(cx), toAbort(cx);
  for (auto& d : st->dependents) {
    if (!dependents.append(d.get())) return false;
  }
  st->dependents.clear();
  st->dependents.shrink_to_fit();
  AccountAbortSignal(st);
  if (!dependents.empty()) {
    JS::RootedValue r(cx);
    if (!AbortReasonOf(cx, signal, &r)) return false;
    for (JSObject* d : dependents) {
      AbortSignalState* ds = AbortStateOf(d);
      if (ds->aborted) continue;
      ds->aborted = true;
      ds->reason = r;
      if (!toAbort.append(d)) return false;
    }
  }
  if (!RunAbortSteps(cx, signal)) return false;
  for (size_t i = 0; i < toAbort.length(); i++) {
    JS::RootedObject d(cx, toAbort[i]);
    if (!RunAbortSteps(cx, d)) return false;
  }
  return true;
}

static bool ContainsSignal(const std::vector<JS::Heap<JSObject*>>& list, JSObject* s) {
  for (auto& e : list) {
    if (e.get() == s) return true;
  }
  return false;
}

// AbortSignal::Any: `result` (a new signal) becomes aborted with the first aborted signal's reason,
// or dependent on the signals that are not dependent and the sources of those that are.
static bool MakeDependentSignal(JSContext* cx, JS::HandleObject result, JS::HandleObjectVector signals) {
  AbortSignalState* rs = AbortStateOf(result);
  for (size_t i = 0; i < signals.length(); i++) {
    JS::RootedObject s(cx, signals[i]);
    if (AbortStateOf(s)->aborted) {
      JS::RootedValue r(cx);
      if (!AbortReasonOf(cx, s, &r)) return false;
      rs->aborted = true;
      rs->reason = r;
      return true;
    }
  }
  rs->dependent = true;
  auto dependOn = [&](JSObject* source) {
    if (!ContainsSignal(rs->sources, source)) rs->sources.emplace_back(source);
    AbortSignalState* ss = AbortStateOf(source);
    if (!ContainsSignal(ss->dependents, result)) ss->dependents.emplace_back(result.get());
    AccountAbortSignal(ss);
  };
  for (size_t i = 0; i < signals.length(); i++) {
    AbortSignalState* st = AbortStateOf(signals[i]);
    if (!st->dependent) {
      dependOn(signals[i]);
      continue;
    }
    JS::RootedVector<JSObject*> sources(cx);
    for (auto& src : st->sources) {
      if (!sources.append(src.get())) return false;
    }
    for (JSObject* src : sources) dependOn(src);
  }
  AccountAbortSignal(rs);
  return true;
}

// sequence<AbortSignal>'s conversion (Web IDL #es-sequence: @@iterator read, then the iterator
// protocol), with Gecko's binding messages for `method` ("AbortSignal.any").
static bool AbortSignalSequence(JSContext* cx, JS::HandleValue v, const char* method, JS::MutableHandleObjectVector out) {
  auto notSequence = [&] { return ThrowTypeError(cx, "%s: Argument 1 can't be converted to a sequence.", method); };
  if (!v.isObject() || JS::IsCallable(&v.toObject())) return notSequence();
  JS::RootedObject obj(cx, &v.toObject());
  JS::RootedId iteratorId(cx, JS::PropertyKey::Symbol(JS::GetWellKnownSymbol(cx, JS::SymbolCode::iterator)));
  JS::RootedValue iteratorFn(cx);
  if (!JS_GetPropertyById(cx, obj, iteratorId, &iteratorFn)) return false;
  if (!iteratorFn.isObject() || !JS::IsCallable(&iteratorFn.toObject())) return notSequence();
  JS::ForOfIterator it(cx);
  if (!it.init(v, JS::ForOfIterator::AllowNonIterable)) return false;
  if (!it.valueIsIterable()) return notSequence();
  JS::RootedValue e(cx);
  for (;;) {
    bool done;
    if (!it.next(&e, &done)) return false;
    if (done) break;
    if (!e.isObject() || JS::IsCallable(&e.toObject())) {
      ThrowTypeError(cx, "%s: Element of argument 1 is not an object.", method);
      it.closeThrow();
      return false;
    }
    JSObject* s = AbortSignalFromValue(cx, e);
    if (!s) {
      ThrowTypeError(cx, "%s: Element of argument 1 does not implement interface AbortSignal.", method);
      it.closeThrow();
      return false;
    }
    if (!out.append(s)) return false;
  }
  return true;
}

// ---- AbortSignal's members ----

// static AbortSignal abort(optional any reason)
static bool AbortSignal_abort(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JSAutoRealm ar(cx, &args.callee());
  JS::RootedObject signal(cx);
  if (!NewRealmAbortSignal(cx, &signal)) return false;
  AbortSignalState* st = AbortStateOf(signal);
  st->aborted = true;
  st->reason = args.get(0);
  args.rval().setObject(*signal);
  return JS_WrapValue(cx, args.rval());
}

// AbortSignalTimeoutHandler::Call: the timer's callback, its signal in reserved slot 0.
static bool AbortSignal_timeoutFired(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  // (before rval is set: it shares its slot with the callee)
  JS::RootedObject signal(cx, &js::GetFunctionNativeReserved(&args.callee(), 0).toObject());
  args.rval().setUndefined();
  JS::RootedObject global(cx, JS::GetNonCCWObjectGlobal(signal));
  JS::RootedValue error(cx);
  JSAutoRealm ar(cx, signal);
  return NewNativeDOMException(cx, global, "TimeoutError", "The operation timed out.", &error) &&
         SignalAbort(cx, signal, error);
}

// static AbortSignal timeout([EnforceRange] unsigned long long milliseconds): the delay capped at
// int32's maximum, as Gecko's timers; queued on the window's timers (prelude.js's queueTimeout,
// without a nesting level)
static bool AbortSignal_timeout(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JSAutoRealm ar(cx, &args.callee());
  if (args.length() < 1) return ThrowTypeError(cx, "AbortSignal.timeout: At least 1 argument required, but only 0 passed");
  double n;
  if (!JS::ToNumber(cx, args[0], &n)) return false;
  if (!std::isfinite(n)) {
    return ThrowTypeError(cx, "AbortSignal.timeout: Argument 1 is not a finite value, so is out of range for unsigned long long.");
  }
  double ms = std::trunc(n);
  if (ms < 0 || ms > 9007199254740991.0) {
    return ThrowTypeError(cx, "AbortSignal.timeout: Argument 1 is out of range for unsigned long long.");
  }
  JS::RootedObject signal(cx);
  if (!NewRealmAbortSignal(cx, &signal)) return false;
  JSFunction* fun = js::NewFunctionWithReserved(cx, AbortSignal_timeoutFired, 0, 0, nullptr);
  if (!fun) return false;
  JS::RootedObject fired(cx, JS_GetFunctionObject(fun));
  js::SetFunctionNativeReserved(fired, 0, JS::ObjectValue(*signal));
  JS::RootedObject global(cx, JS::CurrentGlobalOrNull(cx));
  JS::RootedValue mrt(cx), queue(cx), rv(cx);
  if (!JS_GetProperty(cx, global, "__mrt", &mrt) || !mrt.isObject()) return ThrowTypeError(cx, "AbortSignal.timeout: no timers");
  JS::RootedObject mrtObj(cx, &mrt.toObject());
  if (!JS_GetProperty(cx, mrtObj, "queueTimeout", &queue)) return false;
  JS::RootedValueArray<2> queueArgs(cx);
  queueArgs[0].setObject(*fired);
  queueArgs[1].setNumber(ms < 2147483647.0 ? ms : 2147483647.0);
  if (!JS_CallFunctionValue(cx, mrtObj, queue, queueArgs, &rv)) return false;
  args.rval().setObject(*signal);
  return JS_WrapValue(cx, args.rval());
}

// static AbortSignal any(sequence<AbortSignal> signals)
static bool AbortSignal_any(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JSAutoRealm ar(cx, &args.callee());
  if (args.length() < 1) return ThrowTypeError(cx, "AbortSignal.any: At least 1 argument required, but only 0 passed");
  JS::RootedObjectVector signals(cx);
  JS::RootedObject result(cx);
  if (!AbortSignalSequence(cx, args[0], "AbortSignal.any", &signals) || !NewRealmAbortSignal(cx, &result) ||
      !MakeDependentSignal(cx, result, signals)) {
    return false;
  }
  args.rval().setObject(*result);
  return JS_WrapValue(cx, args.rval());
}

// undefined throwIfAborted()
static bool AbortSignal_throwIfAborted(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JS::RootedObject signal(cx, AbortReceiver(args));
  args.rval().setUndefined();
  if (!AbortStateOf(signal)->aborted) return true;
  JS::RootedValue reason(cx);
  if (!AbortReasonOf(cx, signal, &reason)) return false;
  JS_SetPendingException(cx, reason);
  return false;
}

static bool AbortSignal_getAborted(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  args.rval().setBoolean(AbortStateOf(AbortReceiver(args))->aborted);
  return true;
}
static bool AbortSignal_getReason(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JS::RootedObject signal(cx, AbortReceiver(args));
  return AbortReasonOf(cx, signal, args.rval());
}

// An event handler attribute of a registry interface (onabort), kept in the window's event handler
// storage until the listeners are native: prelude.js's __mrt.handlerGet and handlerSet, of the
// member's window.
static bool CallHandlerHook(JSContext* cx, const JS::CallArgs& args, const char* hook, const char* name, bool set) {
  JSAutoRealm ar(cx, &args.callee());
  JS::RootedObject global(cx, JS::CurrentGlobalOrNull(cx));
  JS::RootedValue mrt(cx), fn(cx);
  if (!JS_GetProperty(cx, global, "__mrt", &mrt) || !mrt.isObject()) return ThrowTypeError(cx, "no event handlers");
  JS::RootedObject mrtObj(cx, &mrt.toObject());
  if (!JS_GetProperty(cx, mrtObj, hook, &fn)) return false;
  JS::RootedValueArray<3> hookArgs(cx);
  hookArgs[0].set(args.thisv());
  if (!JS_WrapValue(cx, hookArgs[0]) || !NewString(cx, name, strlen(name), hookArgs[1])) return false;
  hookArgs[2].set(set ? args.get(0) : JS::UndefinedValue());
  if (!JS_WrapValue(cx, hookArgs[2])) return false;
  if (!JS_CallFunctionValue(cx, mrtObj, fn, hookArgs, args.rval())) return false;
  if (set) args.rval().setUndefined();
  return JS_WrapValue(cx, args.rval());
}
static bool AbortSignal_getOnabort(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  return CallHandlerHook(cx, args, "handlerGet", "onabort", false);
}
static bool AbortSignal_setOnabort(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  return CallHandlerHook(cx, args, "handlerSet", "onabort", true);
}

// (in the order the JS glue had them: the operation, then the attributes)
static const JSFunctionSpec kAbortSignalFns[] = {JS_FN("throwIfAborted", AbortSignal_throwIfAborted, 0, JSPROP_ENUMERATE),
                                                 JS_FS_END};
static const JSPropertySpec kAbortSignalProps[] = {
    JS_PSG("aborted", AbortSignal_getAborted, JSPROP_ENUMERATE),
    JS_PSG("reason", AbortSignal_getReason, JSPROP_ENUMERATE),
    JS_PSGS("onabort", AbortSignal_getOnabort, AbortSignal_setOnabort, JSPROP_ENUMERATE),
    JS_PS_END};
static const JSFunctionSpec kAbortSignalStatics[] = {JS_FN("abort", AbortSignal_abort, 0, JSPROP_ENUMERATE),
                                                     JS_FN("timeout", AbortSignal_timeout, 1, JSPROP_ENUMERATE),
                                                     JS_FN("any", AbortSignal_any, 1, JSPROP_ENUMERATE), JS_FS_END};

// ---- AbortController's members ----

// new AbortController(): its signal made with it; the prototype NewTarget's "prototype", or this
// realm's AbortController.prototype when that is not an object (as the JS glue did)
static bool AbortController_constructor(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JSAutoRealm ar(cx, &args.callee());
  if (!args.isConstructing()) return ThrowTypeError(cx, "AbortController constructor: 'new' is required");
  JS::RootedObject newTarget(cx, &args.newTarget().toObject()), proto(cx), signal(cx);
  JS::RootedValue p(cx);
  if (!JS_GetProperty(cx, newTarget, "prototype", &p)) return false;
  if (p.isObject()) {
    proto = &p.toObject();
  } else {
    JS::RootedObject global(cx, JS::CurrentGlobalOrNull(cx)), ctor(cx);
    if (!EnsureInterface(cx, global, IFACE_ABORT_CONTROLLER, &proto, &ctor)) return false;
  }
  if (!JS_WrapObject(cx, &proto) || !NewRealmAbortSignal(cx, &signal)) return false;
  JS::RootedObject self(cx, JS_NewObjectWithGivenProto(cx, &kAbortControllerClass, proto));
  if (!self) return false;
  JS::SetReservedSlot(self, 0, JS::ObjectValue(*signal));
  args.rval().setObject(*self);
  return true;
}
static bool AbortController_abort(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JS::RootedObject signal(cx, &JS::GetReservedSlot(AbortReceiver(args), 0).toObject());
  args.rval().setUndefined();
  return SignalAbort(cx, signal, args.get(0));
}
static bool AbortController_getSignal(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  args.rval().set(JS::GetReservedSlot(AbortReceiver(args), 0));
  return JS_WrapValue(cx, args.rval());
}
static const JSFunctionSpec kAbortControllerFns[] = {JS_FN("abort", AbortController_abort, 0, JSPROP_ENUMERATE), JS_FS_END};
static const JSPropertySpec kAbortControllerProps[] = {JS_PSG("signal", AbortController_getSignal, JSPROP_ENUMERATE),
                                                       JS_PS_END};

// ---- __mrtAbort: what the JS glue that stays JS uses ----
//
// prelude.js takes it at load (and deletes the global's name): addEventListener's signal option,
// the scheduler's TaskSignal and TaskController (subclasses whose objects are native signals and
// controllers), Web Locks. Each checks its arguments and throws a TypeError on misuse.

static bool AbortAdapterSignal(JSContext* cx, const JS::CallArgs& args, JS::MutableHandleObject signal) {
  signal.set(AbortSignalFromValue(cx, args.get(0)));
  return signal ? true : ThrowTypeError(cx, "not an AbortSignal");
}
// isSignal(v)
static bool AbortAdapter_isSignal(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  args.rval().setBoolean(AbortSignalFromValue(cx, args.get(0)) != nullptr);
  return true;
}
// aborted(signal)
static bool AbortAdapter_aborted(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JS::RootedObject signal(cx);
  if (!AbortAdapterSignal(cx, args, &signal)) return false;
  args.rval().setBoolean(AbortStateOf(signal)->aborted);
  return true;
}
// reason(signal): the reason getter's value
static bool AbortAdapter_reason(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JS::RootedObject signal(cx);
  return AbortAdapterSignal(cx, args, &signal) && AbortReasonOf(cx, signal, args.rval());
}
// AbortSignal::AddAlgorithm: `fn` (wrapped for the signal's compartment) runs when `signal` aborts;
// the follower's id, or 0 when the signal is aborted already (nothing followed).
static bool AbortFollow(JSContext* cx, JS::HandleObject signal, JS::HandleObject aFn, uint32_t* aId) {
  *aId = 0;
  AbortSignalState* st = AbortStateOf(signal);
  if (st->aborted) return true;
  JS::RootedObject fn(cx, aFn);
  {
    JSAutoRealm ar(cx, signal);
    if (!JS_WrapObject(cx, &fn)) return false;
  }
  uint32_t id = ++sNextAbortFollower;
  if (id == 0) id = ++sNextAbortFollower;
  st->followers.push_back(AbortFollower{id, JS::Heap<JSObject*>(fn), true});
  AccountAbortSignal(st);
  *aId = id;
  return true;
}
// AbortFollower::Unfollow: follower `id` of `signal` does not run (also when the abort steps are
// running and have not reached it).
static void AbortUnfollow(JSObject* signal, uint32_t id) {
  if (id == 0) return;
  AbortSignalState* st = AbortStateOf(signal);
  for (auto& f : st->running) {
    if (f.id == id) f.active = false;
  }
  for (size_t i = 0; i < st->followers.size(); i++) {
    if (st->followers[i].id == id) {
      st->followers.erase(st->followers.begin() + i);
      break;
    }
  }
}

// follow(signal, fn): AbortFollower::Follow, fn run by the abort steps unless unfollowed first; its
// id, or 0 for an aborted signal (nothing follows one)
static bool AbortAdapter_follow(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JS::RootedObject signal(cx);
  if (!AbortAdapterSignal(cx, args, &signal)) return false;
  if (!args.get(1).isObject() || !JS::IsCallable(&args[1].toObject())) return ThrowTypeError(cx, "not a function");
  JS::RootedObject fn(cx, &args[1].toObject());
  uint32_t id;
  if (!AbortFollow(cx, signal, fn, &id)) return false;
  args.rval().setNumber(id);
  return true;
}
// unfollow(signal, id): AbortFollower::Unfollow
static bool AbortAdapter_unfollow(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JS::RootedObject signal(cx);
  if (!AbortAdapterSignal(cx, args, &signal)) return false;
  args.rval().setUndefined();
  double id = args.get(1).isNumber() ? args[1].toNumber() : 0;
  AbortUnfollow(signal, uint32_t(id));
  return true;
}
// signalAbort(signal, reason)
static bool AbortAdapter_signalAbort(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JS::RootedObject signal(cx);
  args.rval().setUndefined();
  return AbortAdapterSignal(cx, args, &signal) && SignalAbort(cx, signal, args.get(1));
}
// create(proto): a new signal with that prototype (TaskSignal's)
static bool AbortAdapter_create(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  if (!args.get(0).isObject()) return ThrowTypeError(cx, "not a prototype");
  JS::RootedObject proto(cx, &args[0].toObject()), signal(cx);
  if (!NewAbortSignal(cx, proto, &signal)) return false;
  args.rval().setObject(*signal);
  return true;
}
// sequence(v, method): sequence<AbortSignal>'s conversion, an array of the signals
static bool AbortAdapter_sequence(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JS::UniqueChars method = args.get(1).isString() ? JS_EncodeStringToUTF8(cx, JS::RootedString(cx, args[1].toString())) : nullptr;
  JS::RootedObjectVector signals(cx);
  if (!AbortSignalSequence(cx, args.get(0), method ? method.get() : "", &signals)) return false;
  JS::RootedValueVector values(cx);
  for (JSObject* s : signals) {
    if (!values.append(JS::ObjectValue(*s))) return false;
  }
  JSObject* array = JS::NewArrayObject(cx, values);
  if (!array) return false;
  args.rval().setObject(*array);
  return true;
}
// any(signals, create): AbortSignal::Any over an array the sequence conversion made, the result made
// by `create` (TaskSignal::Any's)
static bool AbortAdapter_any(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  if (!args.get(0).isObject()) return ThrowTypeError(cx, "not a list");
  JS::RootedObject list(cx, &args[0].toObject());
  uint32_t length;
  if (!JS::GetArrayLength(cx, list, &length)) return false;
  JS::RootedObjectVector signals(cx);
  JS::RootedValue e(cx), made(cx);
  for (uint32_t i = 0; i < length; i++) {
    if (!JS_GetElement(cx, list, i, &e)) return false;
    JSObject* s = AbortSignalFromValue(cx, e);
    if (!s) return ThrowTypeError(cx, "not an AbortSignal");
    if (!signals.append(s)) return false;
  }
  if (!JS_CallFunctionValue(cx, nullptr, args.get(1), JS::HandleValueArray::empty(), &made)) return false;
  JS::RootedObject result(cx, AbortSignalFromValue(cx, made));
  if (!result) return ThrowTypeError(cx, "not an AbortSignal");
  if (!MakeDependentSignal(cx, result, signals)) return false;
  args.rval().setObject(*result);
  return true;
}
// controller(proto, signal): a new controller with that prototype and signal (TaskController's)
static bool AbortAdapter_controller(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  if (!args.get(0).isObject()) return ThrowTypeError(cx, "not a prototype");
  JS::RootedObject proto(cx, &args[0].toObject()), signal(cx, AbortSignalFromValue(cx, args.get(1)));
  if (!signal) return ThrowTypeError(cx, "not an AbortSignal");
  JS::RootedObject self(cx, JS_NewObjectWithGivenProto(cx, &kAbortControllerClass, proto));
  if (!self) return false;
  JS::SetReservedSlot(self, 0, JS::ObjectValue(*signal));
  args.rval().setObject(*self);
  return true;
}
// signalOf(controller): its signal, or undefined for anything else
static bool AbortAdapter_signalOf(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  args.rval().setUndefined();
  if (!args.get(0).isObject()) return true;
  JSObject* obj = &args[0].toObject();
  if (js::IsCrossCompartmentWrapper(obj)) obj = js::CheckedUnwrapStatic(obj);
  if (!obj || JS::GetClass(obj) != &kAbortControllerClass) return true;
  args.rval().set(JS::GetReservedSlot(obj, 0));
  return JS_WrapValue(cx, args.rval());
}
static const JSFunctionSpec kAbortAdapterFns[] = {
    JS_FN("isSignal", AbortAdapter_isSignal, 1, 0),       JS_FN("aborted", AbortAdapter_aborted, 1, 0),
    JS_FN("reason", AbortAdapter_reason, 1, 0),           JS_FN("follow", AbortAdapter_follow, 2, 0),
    JS_FN("unfollow", AbortAdapter_unfollow, 2, 0),       JS_FN("signalAbort", AbortAdapter_signalAbort, 2, 0),
    JS_FN("create", AbortAdapter_create, 1, 0),           JS_FN("sequence", AbortAdapter_sequence, 2, 0),
    JS_FN("any", AbortAdapter_any, 2, 0),                 JS_FN("controller", AbortAdapter_controller, 2, 0),
    JS_FN("signalOf", AbortAdapter_signalOf, 1, 0),       JS_FS_END};

// Puts __mrtAbort on a new window's or worker's global.
static bool DefineAbortAdapters(JSContext* cx, JS::HandleObject global) {
  JS::RootedObject adapters(cx, JS_NewPlainObject(cx));
  return adapters && JS_DefineFunctions(cx, adapters, kAbortAdapterFns) &&
         JS_DefineProperty(cx, global, "__mrtAbort", adapters, 0);
}
