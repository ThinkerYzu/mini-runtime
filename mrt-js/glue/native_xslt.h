// XSLTProcessor in C++ (A27 native bindings stage 7, task 5bd41, checkpoint 7d; NATIVE-DOM-BINDINGS.md
// "Stage 7"). Included once, by mrt_js.cpp, after the XSLT engine's glue (the stylesheet class and the
// engine's host calls) and native_xpath.h; native_interfaces.h declares what its table names. Not a
// header of its own.
//
// txMozillaXSLTProcessor's bindings, which were bridge.js's piece "traversal": the argument
// conversions, the processor's state (the stylesheet's node and its compiled form, the parameters,
// the reentrancy state) in reserved slots, the compiled stylesheet and its document's watch owned by
// the processor. The compiled stylesheet is dropped when its document changes (Gecko's processor is
// that document's mutation observer: a watch record in tJs->xpathResults) and compiled again at the
// next transform. Gecko's ChromeOnly members (flags, DISABLE_ALL_LOADS) are not exposed.
//
// What stays JS is the host the engine calls back (mrt_xslt::Hooks: xsl:import and xsl:include's
// synchronous load through XMLHttpRequest, EXSLT's regular expressions, URL resolution, xsl:sort's
// collation) and the two URLs a compile needs (the page's and the document's): bridge.js's piece
// "xslt-host", made on a window's first compile, reached through the adapter __mrt.xsltHost.

enum XSLTProcessorSlot { XS_STYLESHEET, XS_WATCH, XS_DOCUMENT, XS_ROOT, XS_PARAMS, XS_STATE, XS_SLOTS };
enum { XSLT_STATE_NONE, XSLT_STATE_COMPILING, XSLT_STATE_TRANSFORMING };
// a parameter's kind (XS_PARAMS's values are [namespaceURI, localName, kind, value])
enum { XPARAM_NUMBER, XPARAM_BOOLEAN, XPARAM_STRING, XPARAM_NODE, XPARAM_SEQUENCE, XPARAM_RESULT };

static void XSLTProcessor_finalize(JS::GCContext* gcx, JSObject* obj) {
  mrt_xslt::Free(JS::GetMaybePtrFromReservedSlot<mrt_xslt::Stylesheet>(obj, XS_STYLESHEET));
  DeleteXPathResultWatch(JS::GetMaybePtrFromReservedSlot<XPathResultWatch>(obj, XS_WATCH));
}
static const JSClassOps kXSLTProcessorOps = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, XSLTProcessor_finalize, nullptr, nullptr, nullptr};
static const JSClass kXSLTProcessorClass = {"XSLTProcessor", JSCLASS_HAS_RESERVED_SLOTS(XS_SLOTS) | JSCLASS_FOREGROUND_FINALIZE,
                                            &kXSLTProcessorOps};
static bool XSLTProcessor_implements(JSContext* cx, JS::HandleObject obj, bool* yes) {
  *yes = JS::GetClass(obj) == &kXSLTProcessorClass;
  return true;
}

static int XSLTState(JSObject* p) { return JS::GetReservedSlot(p, XS_STATE).toInt32(); }
static void SetXSLTState(JSObject* p, int state) { JS::SetReservedSlot(p, XS_STATE, JS::Int32Value(state)); }
static void SetStylesheet(JSObject* p, mrt_xslt::Stylesheet* s) {
  mrt_xslt::Free(JS::GetMaybePtrFromReservedSlot<mrt_xslt::Stylesheet>(p, XS_STYLESHEET));
  JS::SetReservedSlot(p, XS_STYLESHEET, s ? JS::PrivateValue(s) : JS::UndefinedValue());
}
static void SetStylesheetWatch(JSObject* p, XPathResultWatch* w) {
  DeleteXPathResultWatch(JS::GetMaybePtrFromReservedSlot<XPathResultWatch>(p, XS_WATCH));
  JS::SetReservedSlot(p, XS_WATCH, w ? JS::PrivateValue(w) : JS::UndefinedValue());
}
static XPathResultWatch* NewDocumentWatch(uint32_t document) {
  auto* w = new XPathResultWatch{document, 0, false, tJs->xpathResults.size()};
  tJs->xpathResults.push_back(w);
  return w;
}

// ---- errors ----

static const uint32_t NS_ERROR_FAILURE_ = 0x80004005, NS_ERROR_DOM_INVALID_STATE_ERR_ = 0x8053000b;

// The host object of `global`'s window (bridge.js's piece "xslt-host", made on first use).
static bool XSLTHostOf(JSContext* cx, JS::HandleObject global, JS::MutableHandleObject host) {
  JSAutoRealm ar(cx, global);
  JS::RootedValue mrt(cx), fn(cx), rval(cx);
  if (!JS_GetProperty(cx, global, "__mrt", &mrt) || !mrt.isObject()) return ThrowTypeError(cx, "XSLTProcessor: no host");
  JS::RootedObject mrtObj(cx, &mrt.toObject());
  if (!JS_GetProperty(cx, mrtObj, "xsltHost", &fn) || !JS_CallFunctionValue(cx, mrtObj, fn, JS::HandleValueArray::empty(), &rval)) {
    return false;
  }
  if (!rval.isObject()) return ThrowTypeError(cx, "XSLTProcessor: no host");
  host.set(&rval.toObject());
  return true;
}

// ErrorResult::Throw(nsresult): a DOMException for the DOM module's results, else an XPCOM Exception
// named from xpc.msg (none for the XSLT module's own results), whose message is the one XPConnect kept
// with a JS exception of txEXSLTRegExFunctions.sys.mjs (the host's `error`). False, to return.
static bool ThrowXSLTError(JSContext* cx, JS::HandleObject global, JS::HandleObject host, uint32_t rv) {
  struct DOMError {
    uint32_t rv;
    const char* name;
    const char* message;
  };
  static const DOMError kDOMErrors[] = {
      {0x80530003, "HierarchyRequestError", "Node cannot be inserted at the specified point in the hierarchy"},
      {0x80530005, "InvalidCharacterError", "String contains an invalid character"},
      {0x80530009, "NotSupportedError", "Operation is not supported"},
      {0x8053000b, "InvalidStateError", "An attempt was made to use an object that is not, or is no longer, usable"},
      {0x8053000c, "SyntaxError", "An invalid or illegal string was specified"},
      {0x8053000e, "NamespaceError", "An attempt was made to create or change an object in a way which is incorrect with regard to namespaces"},
      {0x80530012, "SecurityError", "The operation is insecure."}};
  for (const DOMError& e : kDOMErrors) {
    if (e.rv == rv) return ThrowNamedDOMException(cx, e.name, "%s", e.message);
  }
  struct XPCMessage {
    uint32_t rv;
    const char* name;
    const char* message;
  };
  static const XPCMessage kXPCMessages[] = {
      {0x80004005, "NS_ERROR_FAILURE", "Failure"},
      {0x80004001, "NS_ERROR_NOT_IMPLEMENTED", "Method not implemented"},
      {0x80070057, "NS_ERROR_ILLEGAL_VALUE", "Illegal value"},
      {0xc1f30001, "NS_ERROR_NOT_INITIALIZED", "Component not initialized"},
      {0x8000ffff, "NS_ERROR_UNEXPECTED", "Unexpected error"},
      {0x80570021, "NS_ERROR_XPC_JAVASCRIPT_ERROR_WITH_DETAILS", "JavaScript component caused a JavaScript error (detailed report attached)"}};
  const XPCMessage* m = nullptr;
  for (const XPCMessage& x : kXPCMessages) {
    if (x.rv == rv) m = &x;
  }
  JS::RootedValue message(cx, JS_GetEmptyStringValue(cx));
  if (rv == 0x80570021 && host) {
    JS::RootedValue error(cx);
    JSAutoRealm ar(cx, host);
    if (!JS_GetProperty(cx, host, "error", &error)) return false;
    if (error.isString()) message = error;
  }
  return ThrowGeckoException(cx, global, m ? m->name : "", rv, m ? m->message : "<unknown>", message);
}
static bool ThrowInvalidCall(JSContext* cx) { return ThrowNamedDOMException(cx, "InvalidStateError", "Invalid call."); }

// ---- compiling ----

// TX_CompileStylesheet of node `style` (an element or a document): its base URI (Node.baseURI: the
// page's URL) and its document's URI without the fragment, which the host gives; the host's error
// cleared first. *rv: 0, or the nsresult of the failure.
static bool CompileStylesheet(JSContext* cx, JS::HandleObject host, uint32_t style, mrt_xslt::Stylesheet** out, uint32_t* rv) {
  *out = nullptr;
  uint32_t doc = mrt_dom_kind(tJs->host, style) == KIND_DOCUMENT ? style : mrt_dom_node_document(tJs->host, style);
  JS::RootedValue docValue(cx), uris(cx), v(cx);
  std::u16string baseURI, stylesheetURI;
  {
    JSAutoRealm ar(cx, host);
    if (!Wrap(cx, doc, &docValue) || !JS_CallFunctionName(cx, host, "uris", JS::HandleValueArray(docValue), &uris)) return false;
    if (!uris.isObject()) return ThrowTypeError(cx, "XSLTProcessor: no URIs");
    JS::RootedObject arr(cx, &uris.toObject());
    if (!JS_GetElement(cx, arr, 0, &v) || !ArgUTF16(cx, v, baseURI) || !JS_GetElement(cx, arr, 1, &v) || !ArgUTF16(cx, v, stylesheetURI)) {
      return false;
    }
    JS::RootedValue null(cx, JS::NullValue());
    if (!JS_SetProperty(cx, host, "error", null)) return false;
  }
  XSLTHostCall call{cx, host};
  mrt_xpath::SetHost(tJs->host);
  *rv = mrt_xslt::Compile(style, baseURI, stylesheetURI, XSLTHooks(&call), out);
  if (*rv & 0x80000000) {
    *out = nullptr;
  } else {
    *rv = 0;
  }
  return true;
}

// txMozillaXSLTProcessor::ensureStylesheet: compiled again after its document changed. *rv: 0, or the
// nsresult to throw.
static bool EnsureStylesheet(JSContext* cx, JS::HandleObject p, JS::HandleObject host, uint32_t* rv) {
  *rv = 0;
  if (XSLTState(p) != XSLT_STATE_NONE) {
    *rv = NS_ERROR_FAILURE_;
    return true;
  }
  auto* watch = JS::GetMaybePtrFromReservedSlot<XPathResultWatch>(p, XS_WATCH);
  if (JS::GetMaybePtrFromReservedSlot<mrt_xslt::Stylesheet>(p, XS_STYLESHEET) && !(watch && watch->invalid)) return true;
  SetStylesheet(p, nullptr);
  JS::RootedValue docValue(cx, JS::GetReservedSlot(p, XS_DOCUMENT)), rootValue(cx, JS::GetReservedSlot(p, XS_ROOT));
  uint32_t doc = NodeOf(docValue);
  if (!doc) {
    *rv = 0xc1f30001;  // NS_ERROR_NOT_INITIALIZED
    return true;
  }
  SetXSLTState(p, XSLT_STATE_COMPILING);
  SetStylesheetWatch(p, NewDocumentWatch(doc));
  mrt_xslt::Stylesheet* compiled;
  uint32_t style = rootValue.isNull() ? doc : NodeOf(rootValue);
  bool ok = CompileStylesheet(cx, host, style, &compiled, rv);
  SetXSLTState(p, XSLT_STATE_NONE);
  if (ok && !*rv) SetStylesheet(p, compiled);
  return ok;
}

// ---- parameters ----

// txXPathNativeNode::createXPathNode: a node, or an Attr as its element and its index there; false
// for an Attr without an element (it has no XPath node).
static bool XPathNodeOf(JSContext* cx, JS::HandleValue v, mrt_xpath::Node* out, bool* ok) {
  *ok = true;
  if (uint32_t id = NodeOf(v)) {
    *out = {id, mrt_dom_kind(tJs->host, id) == KIND_DOCUMENT ? mrt_xpath::kDocument : mrt_xpath::kContent};
    return true;
  }
  JS::RootedObject attr(cx, AttrObject(v));
  uint32_t el = attr ? AttrElement(attr) : 0;
  int64_t index = -1;
  if (el) {
    std::string ns, local;
    std::optional<std::string> prefix;
    if (!AttrNames(cx, attr, ns, prefix, local)) return false;
    index = AttrIndexByNS(el, ns, local);
  }
  if (index < 0) {
    *ok = false;
    return true;
  }
  *out = {el, uint32_t(index)};
  return true;
}
// A node-set parameter of the nodes of array `list` (an error parameter when one has no XPath node)
static bool NodesParam(JSContext* cx, JS::HandleObject list, mrt_xslt::Param& p) {
  uint32_t length;
  if (!JS::GetArrayLength(cx, list, &length)) return false;
  p.mType = mrt_xslt::PARAM_NODES;
  JS::RootedValue v(cx);
  for (uint32_t i = 0; i < length; i++) {
    mrt_xpath::Node n;
    bool ok;
    if (!JS_GetElement(cx, list, i, &v) || !XPathNodeOf(cx, v, &n, &ok)) return false;
    if (!ok) {
      p.mType = mrt_xslt::PARAM_ERROR;
      p.mError = NS_ERROR_FAILURE_;
      p.mNodes.clear();
      return true;
    }
    p.mNodes.push_back(n);
  }
  return true;
}
// txVariable::convert's input: each stored parameter as the engine's Param
static bool XSLTParams(JSContext* cx, JS::HandleObject p, std::vector<mrt_xslt::Param>& out) {
  JS::RootedObject map(cx, &JS::GetReservedSlot(p, XS_PARAMS).toObject());
  JS::RootedValue values(cx), entryValue(cx), f(cx);
  JS::RootedObject entry(cx), list(cx);
  if (!JS::MapValues(cx, map, &values)) return false;
  JS::ForOfIterator it(cx);
  if (!it.init(values)) return false;
  for (;;) {
    bool done;
    if (!it.next(&entryValue, &done)) return false;
    if (done) break;
    entry = &entryValue.toObject();
    mrt_xslt::Param& param = out.emplace_back();
    int kind;
    if (!JS_GetElement(cx, entry, 0, &f) || !ArgUTF16(cx, f, param.mNamespaceURI) || !JS_GetElement(cx, entry, 1, &f) ||
        !ArgUTF16(cx, f, param.mLocalName) || !JS_GetElement(cx, entry, 2, &f)) {
      return false;
    }
    kind = f.toInt32();
    if (!JS_GetElement(cx, entry, 3, &f)) return false;
    switch (kind) {
      case XPARAM_NUMBER: param.mType = mrt_xslt::PARAM_NUMBER; param.mNumber = f.toNumber(); break;
      case XPARAM_BOOLEAN: param.mType = mrt_xslt::PARAM_BOOLEAN; param.mBoolean = f.toBoolean(); break;
      case XPARAM_STRING: param.mType = mrt_xslt::PARAM_STRING; if (!ArgUTF16(cx, f, param.mString)) return false; break;
      case XPARAM_NODE:
        if (!(list = JS::NewArrayObject(cx, JS::HandleValueArray(f))) || !NodesParam(cx, list, param)) return false;
        break;
      case XPARAM_SEQUENCE:
        list = &f.toObject();
        if (!NodesParam(cx, list, param)) return false;
        break;
      default: {
        // an XPathResult (its clone): its value by its type, else its nodes (GetExprResult)
        JSObject* r = XPathResultObject(f);
        int type = JS::GetReservedSlot(r, XR_TYPE).toInt32();
        JS::Value value = JS::GetReservedSlot(r, XR_VALUE);
        if (type == 1) {
          param.mType = mrt_xslt::PARAM_NUMBER;
          param.mNumber = value.toNumber();
        } else if (type == 3) {
          param.mType = mrt_xslt::PARAM_BOOLEAN;
          param.mBoolean = value.toBoolean();
        } else if (type == 2) {
          param.mType = mrt_xslt::PARAM_STRING;
          JS::RootedValue s(cx, value);
          if (!ArgUTF16(cx, s, param.mString)) return false;
        } else if (IsIteratorType(type) && XPathResultInvalid(r)) {
          param.mType = mrt_xslt::PARAM_ERROR;
          param.mError = NS_ERROR_DOM_INVALID_STATE_ERR_;
        } else {
          JS::Value nodes = JS::GetReservedSlot(r, XR_NODES);
          list = nodes.isObject() ? &nodes.toObject() : JS::NewArrayObject(cx, 0);
          if (!list || !NodesParam(cx, list, param)) return false;
        }
      }
    }
  }
  return true;
}

// ([LegacyNullToEmptyString] DOMString: native_style.h's NullToEmptyString)
static bool IsXPathNodeValue(JS::HandleValue v) { return NodeOf(v) || AttrObject(v); }

// The iterator method of a sequence argument, called with its object as `this` (a for-of over an
// object whose @@iterator calls it, so @@iterator is read once, as the JS did)
enum { SEQ_OBJECT, SEQ_METHOD };
static bool SequenceIterator_call(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JS::RootedValue object(cx, js::GetFunctionNativeReserved(&args.callee(), SEQ_OBJECT));
  JS::RootedValue method(cx, js::GetFunctionNativeReserved(&args.callee(), SEQ_METHOD));
  return JS::Call(cx, object, method, JS::HandleValueArray::empty(), args.rval());
}

// The XSLTParameterValue union, (unrestricted double or boolean or DOMString or Node or sequence<Node>
// or XPathResult): [kind, value] into *kind and value.
static bool ToParameterValue(JSContext* cx, JS::HandleValue v, const char* what, int* kind, JS::MutableHandleValue value) {
  if (v.isObject()) {
    if (IsXPathNodeValue(v)) {
      *kind = XPARAM_NODE;
      value.set(v);
      return true;
    }
    if (XPathResultObject(v)) {
      *kind = XPARAM_RESULT;
      value.set(v);
      return true;
    }
    JS::RootedObject obj(cx, &v.toObject());
    JS::RootedValue iter(cx);
    JS::RootedId iteratorId(cx, JS::PropertyKey::Symbol(JS::GetWellKnownSymbol(cx, JS::SymbolCode::iterator)));
    if (!JS_GetPropertyById(cx, obj, iteratorId, &iter)) return false;
    if (!iter.isNullOrUndefined()) {
      if (!iter.isObject() || !JS::IsCallable(&iter.toObject())) return ThrowTypeError(cx, "%s: Argument 3 is not iterable.", what);
      JSFunction* fun = js::NewFunctionWithReserved(cx, SequenceIterator_call, 0, 0, nullptr);
      if (!fun) return false;
      JS::RootedObject method(cx, JS_GetFunctionObject(fun));
      js::SetFunctionNativeReserved(method, SEQ_OBJECT, v);
      js::SetFunctionNativeReserved(method, SEQ_METHOD, iter);
      JS::RootedObject iterable(cx, JS_NewPlainObject(cx));
      if (!iterable || !JS_DefinePropertyById(cx, iterable, iteratorId, method, JSPROP_ENUMERATE)) return false;
      JS::RootedValue iterableValue(cx, JS::ObjectValue(*iterable)), n(cx);
      JS::RootedObject list(cx, JS::NewArrayObject(cx, 0));
      if (!list) return false;
      JS::ForOfIterator it(cx);
      if (!it.init(iterableValue)) return false;
      for (uint32_t k = 0;; k++) {
        bool done;
        if (!it.next(&n, &done)) return false;
        if (done) break;
        if (!IsXPathNodeValue(n)) {
          ThrowTypeError(cx,
                         "%s: Element of sequence<Node> branch of (unrestricted double or boolean or DOMString or Node or sequence<Node> or "
                         "XPathResult) %s.",
                         what, n.isObject() ? "does not implement interface Node" : "is not an object");
          it.closeThrow();
          return false;
        }
        if (!JS_SetElement(cx, list, k, n)) {
          it.closeThrow();
          return false;
        }
      }
      *kind = XPARAM_SEQUENCE;
      value.setObject(*list);
      return true;
    }
  }
  if (v.isBoolean()) {
    *kind = XPARAM_BOOLEAN;
    value.set(v);
    return true;
  }
  if (v.isNumber()) {
    *kind = XPARAM_NUMBER;
    value.set(v);
    return true;
  }
  JSString* s = JS::ToString(cx, v);
  if (!s) return false;
  *kind = XPARAM_STRING;
  value.setString(s);
  return true;
}
// The parameters' key: namespace and local name
static JSString* ParamKey(JSContext* cx, JS::HandleString ns, JS::HandleString local) {
  std::string prefix = std::to_string(JS_GetStringLength(ns)) + ":";
  JS::RootedString head(cx, JS_NewStringCopyN(cx, prefix.data(), prefix.size()));
  if (!head || !(head = JS_ConcatStrings(cx, head, ns))) return nullptr;
  return JS_ConcatStrings(cx, head, local);
}

// ---- XSLTProcessor (XSLTProcessor.webidl) ----

#define XSLT_MEMBER                                  \
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);  \
  JSAutoRealm ar(cx, &args.callee());                \
  JS::RootedObject p(cx, RangeThis(args));           \
  JS::RootedObject global(cx, MemberGlobal(args))

// new XSLTProcessor(): new.target's prototype (a subclass's), its realm's
static bool XSLTProcessor_constructor(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JSAutoRealm ar(cx, &args.callee());
  if (!args.isConstructing()) return ThrowTypeError(cx, "XSLTProcessor constructor: 'new' is required");
  JS::RootedObject newTarget(cx, &args.newTarget().toObject()), proto(cx);
  if (!NewTargetPrototype(cx, newTarget, IFACE_XSLT_PROCESSOR, &proto)) return false;
  JS::RootedObject obj(cx, JS_NewObjectWithGivenProto(cx, &kXSLTProcessorClass, proto));
  JS::RootedObject map(cx, obj ? JS::NewMapObject(cx) : nullptr);
  if (!map) return false;
  JS::SetReservedSlot(obj, XS_DOCUMENT, JS::NullValue());
  JS::SetReservedSlot(obj, XS_ROOT, JS::NullValue());
  JS::SetReservedSlot(obj, XS_PARAMS, JS::ObjectValue(*map));
  SetXSLTState(obj, XSLT_STATE_NONE);
  args.rval().setObject(*obj);
  return true;
}
NATIVE(XSLTProcessor_importStylesheet) {
  XSLT_MEMBER;
  if (!ArgXPathNode(cx, args, 0, "XSLTProcessor.importStylesheet")) return false;
  // We don't support importing multiple stylesheets yet.
  if (!JS::GetReservedSlot(p, XS_DOCUMENT).isNull() || JS::GetMaybePtrFromReservedSlot<mrt_xslt::Stylesheet>(p, XS_STYLESHEET)) {
    return ThrowXSLTError(cx, global, nullptr, 0x80004001);
  }
  if (XSLTState(p) != XSLT_STATE_NONE) return ThrowInvalidCall(cx);
  uint32_t style = NodeOf(args[0]);
  int t = style ? NodeTypeOf(style) : 2;
  if (t != 1 && t != 9) return ThrowXSLTError(cx, global, nullptr, 0x80070057);
  JS::RootedObject host(cx);
  if (!XSLTHostOf(cx, global, &host)) return false;
  SetXSLTState(p, XSLT_STATE_COMPILING);
  uint32_t doc = t == 9 ? style : mrt_dom_node_document(tJs->host, style);
  XPathResultWatch* watch = NewDocumentWatch(doc);
  mrt_xslt::Stylesheet* compiled;
  uint32_t rv;
  bool ok = CompileStylesheet(cx, host, style, &compiled, &rv);
  SetXSLTState(p, XSLT_STATE_NONE);
  if (!ok || rv) {
    DeleteXPathResultWatch(watch);
    return ok ? ThrowXSLTError(cx, global, host, rv) : false;
  }
  JS::RootedValue docValue(cx);
  if (!Wrap(cx, doc, &docValue)) {
    mrt_xslt::Free(compiled);
    DeleteXPathResultWatch(watch);
    return false;
  }
  SetStylesheet(p, compiled);
  SetStylesheetWatch(p, watch);
  JS::SetReservedSlot(p, XS_DOCUMENT, docValue);
  JS::SetReservedSlot(p, XS_ROOT, t == 1 ? args[0] : JS::NullValue());
  args.rval().setUndefined();
  return true;
}
// The shared part of transformToFragment and transformToDocument: into `fragment`, or into a new
// document (*document) when it is 0.
static bool XSLTRun(JSContext* cx, JS::HandleObject p, JS::HandleObject global, JS::HandleValue source, uint32_t fragment,
                    uint32_t* document) {
  JS::RootedObject host(cx);
  if (!XSLTHostOf(cx, global, &host)) return false;
  uint32_t rv;
  if (!EnsureStylesheet(cx, p, host, &rv)) return false;
  if (rv) return ThrowXSLTError(cx, global, host, rv);
  mrt_xpath::Node node;
  bool ok;
  if (!XPathNodeOf(cx, source, &node, &ok)) return false;
  if (!ok) return ThrowGeckoException(cx, global, "NS_ERROR_OUT_OF_MEMORY", 0x8007000e, "Out of Memory");
  std::vector<mrt_xslt::Param> params;
  if (!XSLTParams(cx, p, params)) return false;
  SetXSLTState(p, XSLT_STATE_TRANSFORMING);
  {
    JSAutoRealm ar(cx, host);
    JS::RootedValue null(cx, JS::NullValue());
    if (!JS_SetProperty(cx, host, "error", null)) {
      SetXSLTState(p, XSLT_STATE_NONE);
      return false;
    }
  }
  auto* stylesheet = JS::GetMaybePtrFromReservedSlot<mrt_xslt::Stylesheet>(p, XS_STYLESHEET);
  XSLTHostCall call{cx, host};
  mrt_xpath::SetHost(tJs->host);
  rv = fragment ? mrt_xslt::TransformToFragment(stylesheet, node, fragment, params, XSLTHooks(&call))
                : mrt_xslt::TransformToDocument(stylesheet, node, params, XSLTHooks(&call), document);
  SetXSLTState(p, XSLT_STATE_NONE);
  if (rv & 0x80000000) return ThrowXSLTError(cx, global, host, rv);
  return true;
}
NATIVE(XSLTProcessor_transformToFragment) {
  XSLT_MEMBER;
  if (!ArgXPathNode(cx, args, 0, "XSLTProcessor.transformToFragment")) return false;
  uint32_t output = NodeOf(args[1]);
  if (!output || NodeTypeOf(output) != 9) {
    return ThrowTypeError(cx, "XSLTProcessor.transformToFragment: Argument 2 does not implement interface Document.");
  }
  if (XSLTState(p) != XSLT_STATE_NONE) return ThrowInvalidCall(cx);
  uint32_t fragment = NewFragmentIn(output);
  JS::RootedValue fragmentValue(cx);
  if (!Wrap(cx, fragment, &fragmentValue)) return false;
  uint32_t ignored;
  if (!XSLTRun(cx, p, global, args[0], fragment, &ignored)) return false;
  args.rval().set(fragmentValue);
  return true;
}
NATIVE(XSLTProcessor_transformToDocument) {
  XSLT_MEMBER;
  if (!ArgXPathNode(cx, args, 0, "XSLTProcessor.transformToDocument")) return false;
  if (XSLTState(p) != XSLT_STATE_NONE) return ThrowInvalidCall(cx);
  uint32_t document = 0;
  return XSLTRun(cx, p, global, args[0], 0, &document) && Wrap(cx, document, args.rval());
}
NATIVE(XSLTProcessor_setParameter) {
  XSLT_MEMBER;
  JS::RootedString ns(cx, NullToEmptyString(cx, args[0]));
  JS::RootedString local(cx, ns ? JS::ToString(cx, args[1]) : nullptr);
  if (!local) return false;
  int kind;
  JS::RootedValue value(cx);
  if (!ToParameterValue(cx, args[2], "XSLTProcessor.setParameter", &kind, &value)) return false;
  if (XSLTState(p) != XSLT_STATE_NONE) return ThrowInvalidCall(cx);
  if (kind == XPARAM_RESULT) {
    // XPathResult::GetExprResult's check, then Clone: the copy observes no document (Gecko's copy
    // constructor does not add it as a mutation observer), so it stays valid
    JSObject* r = XPathResultObject(value);
    if (IsIteratorType(JS::GetReservedSlot(r, XR_TYPE).toInt32()) && XPathResultInvalid(r)) {
      return ThrowXSLTError(cx, global, nullptr, NS_ERROR_DOM_INVALID_STATE_ERR_);
    }
    JS::RootedObject clone(cx);
    if (!CloneXPathResult(cx, global, value, &clone)) return false;
    value.setObject(*clone);
  }
  JS::RootedString key(cx, ParamKey(cx, ns, local));
  JS::RootedObject entry(cx, key ? JS::NewArrayObject(cx, 4) : nullptr);
  if (!entry) return false;
  JS::RootedValue v(cx, JS::StringValue(ns));
  if (!JS_SetElement(cx, entry, 0, v)) return false;
  v.setString(local);
  if (!JS_SetElement(cx, entry, 1, v)) return false;
  v.setInt32(kind);
  if (!JS_SetElement(cx, entry, 2, v) || !JS_SetElement(cx, entry, 3, value)) return false;
  JS::RootedObject map(cx, &JS::GetReservedSlot(p, XS_PARAMS).toObject());
  JS::RootedValue keyValue(cx, JS::StringValue(key)), entryValue(cx, JS::ObjectValue(*entry));
  args.rval().setUndefined();
  return JS::MapSet(cx, map, keyValue, entryValue);
}
// The stored entry of (namespaceURI, localName), or undefined.
static bool ParamEntry(JSContext* cx, JS::HandleObject p, const JS::CallArgs& args, JS::MutableHandleValue keyValue,
                       JS::MutableHandleValue entry) {
  JS::RootedString ns(cx, NullToEmptyString(cx, args[0]));
  JS::RootedString local(cx, ns ? JS::ToString(cx, args[1]) : nullptr);
  JS::RootedString key(cx, local ? ParamKey(cx, ns, local) : nullptr);
  if (!key) return false;
  keyValue.setString(key);
  JS::RootedObject map(cx, &JS::GetReservedSlot(p, XS_PARAMS).toObject());
  return JS::MapGet(cx, map, keyValue, entry);
}
NATIVE(XSLTProcessor_getParameter) {
  XSLT_MEMBER;
  JS::RootedValue key(cx), entry(cx), kind(cx);
  if (!ParamEntry(cx, p, args, &key, &entry)) return false;
  if (!entry.isObject()) {
    args.rval().setNull();
    return true;
  }
  JS::RootedObject e(cx, &entry.toObject());
  if (!JS_GetElement(cx, e, 2, &kind) || !JS_GetElement(cx, e, 3, args.rval())) return false;
  if (kind.toInt32() == XPARAM_SEQUENCE) {
    // a new array of the nodes, in the member's realm
    JS::RootedObject from(cx, &args.rval().toObject());
    uint32_t length;
    JS::RootedValue v(cx);
    if (!JS::GetArrayLength(cx, from, &length)) return false;
    JS::RootedObject copy(cx, JS::NewArrayObject(cx, length));
    if (!copy) return false;
    for (uint32_t k = 0; k < length; k++) {
      if (!JS_GetElement(cx, from, k, &v) || !JS_SetElement(cx, copy, k, v)) return false;
    }
    args.rval().setObject(*copy);
  }
  return JS_WrapValue(cx, args.rval());
}
NATIVE(XSLTProcessor_removeParameter) {
  XSLT_MEMBER;
  JS::RootedValue key(cx), entry(cx);
  if (!ParamEntry(cx, p, args, &key, &entry)) return false;
  if (XSLTState(p) != XSLT_STATE_NONE) return ThrowInvalidCall(cx);
  JS::RootedObject map(cx, &JS::GetReservedSlot(p, XS_PARAMS).toObject());
  bool deleted;
  args.rval().setUndefined();
  return JS::MapDelete(cx, map, key, &deleted);
}
NATIVE(XSLTProcessor_clearParameters) {
  XSLT_MEMBER;
  if (XSLTState(p) != XSLT_STATE_NONE) return ThrowInvalidCall(cx);
  JS::RootedObject map(cx, &JS::GetReservedSlot(p, XS_PARAMS).toObject());
  args.rval().setUndefined();
  return JS::MapClear(cx, map);
}
NATIVE(XSLTProcessor_reset) {
  XSLT_MEMBER;
  if (XSLTState(p) != XSLT_STATE_NONE) return ThrowInvalidCall(cx);
  SetStylesheet(p, nullptr);
  SetStylesheetWatch(p, nullptr);
  JS::SetReservedSlot(p, XS_DOCUMENT, JS::NullValue());
  JS::SetReservedSlot(p, XS_ROOT, JS::NullValue());
  JS::RootedObject map(cx, &JS::GetReservedSlot(p, XS_PARAMS).toObject());
  args.rval().setUndefined();
  return JS::MapClear(cx, map);
}
// Gecko's key order: the members, then constructor (NI_MEMBERS_FIRST)
static const JSFunctionSpec kXSLTProcessorFns[] = {
    JS_FN("importStylesheet", XSLTProcessor_importStylesheet, 1, JSPROP_ENUMERATE),
    JS_FN("transformToFragment", XSLTProcessor_transformToFragment, 2, JSPROP_ENUMERATE),
    JS_FN("transformToDocument", XSLTProcessor_transformToDocument, 1, JSPROP_ENUMERATE),
    JS_FN("setParameter", XSLTProcessor_setParameter, 3, JSPROP_ENUMERATE),
    JS_FN("getParameter", XSLTProcessor_getParameter, 2, JSPROP_ENUMERATE),
    JS_FN("removeParameter", XSLTProcessor_removeParameter, 2, JSPROP_ENUMERATE),
    JS_FN("clearParameters", XSLTProcessor_clearParameters, 0, JSPROP_ENUMERATE),
    JS_FN("reset", XSLTProcessor_reset, 0, JSPROP_ENUMERATE),
    JS_FS_END};
static bool DefineXSLTProcessorMembers(JSContext* cx, JS::HandleObject proto, int i) {
  // (the members before the constructor EnsureInterface put first, as the JS glue ordered them)
  JS::RootedValue ctor(cx);
  if (!JS_GetProperty(cx, proto, "constructor", &ctor) || !JS_DeleteProperty(cx, proto, "constructor") ||
      !DefineFunctionsChecked(cx, proto, kXSLTProcessorFns, kNativeSlotBase + i)) {
    return false;
  }
  return JS_DefineProperty(cx, proto, "constructor", ctor, 0);
}
