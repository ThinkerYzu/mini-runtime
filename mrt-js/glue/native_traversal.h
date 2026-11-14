// NodeFilter, NodeIterator, TreeWalker and Document's createNodeIterator and createTreeWalker in C++
// (A27 native bindings stage 7, task 5bd41, checkpoint 7b; NATIVE-DOM-BINDINGS.md "Stage 7").
// Included once, by native_nodes.h, after native_ranges.h, whose boundary nodes (RNode: an arena
// node or an Attr, which has no parent and no children) it uses; not a header of its own.
//
// These were bridge.js's piece "traversal" (DOM #traversal): JS objects whose state was a shared
// WeakMap entry. Here each is a native object whose reserved slots hold its root, whatToShow,
// filter, the "active" flag and its current node (TreeWalker) or, for a NodeIterator, its record in
// the boundary table (reference, pointerBeforeReference and root, which the native removals move
// with the pre-removing steps; its finalizer takes it out). A NodeIterator whose root is an Attr has
// no record (nothing can move it): its reference and flag are slots. The nodes are kept as the
// values the page gave (reflectors or Attrs), as the JS kept them. A filter is called as Web IDL
// calls a callback interface (CallNodeFilter, in the filter's realm).

// ---- the objects ----

enum TraversalSlot { TRAV_ROOT, TRAV_WHAT_TO_SHOW, TRAV_FILTER, TRAV_ACTIVE, TRAV_CURRENT, TRAV_BEFORE, TRAV_RECORD, TRAV_SLOTS };

static void NodeIterator_finalize(JS::GCContext* gcx, JSObject* obj) {
  DeleteLiveBoundary(JS::GetMaybePtrFromReservedSlot<LiveBoundary>(obj, TRAV_RECORD));
}
static const JSClassOps kNodeIteratorOps = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, NodeIterator_finalize, nullptr, nullptr, nullptr};
static const JSClass kNodeIteratorClass = {"NodeIterator", JSCLASS_HAS_RESERVED_SLOTS(TRAV_SLOTS) | JSCLASS_FOREGROUND_FINALIZE,
                                           &kNodeIteratorOps};
static const JSClass kTreeWalkerClass = {"TreeWalker", JSCLASS_HAS_RESERVED_SLOTS(TRAV_SLOTS)};

static bool NodeIterator_implements(JSContext* cx, JS::HandleObject obj, bool* yes) {
  *yes = JS::GetClass(obj) == &kNodeIteratorClass;
  return true;
}
static bool TreeWalker_implements(JSContext* cx, JS::HandleObject obj, bool* yes) {
  *yes = JS::GetClass(obj) == &kTreeWalkerClass;
  return true;
}
// NodeFilter has no objects (a callback interface; its interface object holds the constants)
static bool NodeFilter_implements(JSContext* cx, JS::HandleObject obj, bool* yes) {
  *yes = false;
  return true;
}
// Calling NodeFilter (Web IDL's legacy callback interface object, the JS glue's message)
static bool NodeFilter_call(JSContext* cx, unsigned argc, JS::Value* vp) { return ThrowTypeError(cx, "NodeFilter is not a constructor"); }

static const NativeConst kNodeFilterConsts[] = {
    {"FILTER_ACCEPT", 1}, {"FILTER_REJECT", 2}, {"FILTER_SKIP", 3}, {"SHOW_ALL", -1}, {"SHOW_ELEMENT", 0x1},
    {"SHOW_ATTRIBUTE", 0x2}, {"SHOW_TEXT", 0x4}, {"SHOW_CDATA_SECTION", 0x8}, {"SHOW_ENTITY_REFERENCE", 0x10},
    {"SHOW_ENTITY", 0x20}, {"SHOW_PROCESSING_INSTRUCTION", 0x40}, {"SHOW_COMMENT", 0x80}, {"SHOW_DOCUMENT", 0x100},
    {"SHOW_DOCUMENT_TYPE", 0x200}, {"SHOW_DOCUMENT_FRAGMENT", 0x400}, {"SHOW_NOTATION", 0x800}, {nullptr, 0}};

// The node a slot holds (a reflector or an Attr) as an RNode.
static RNode SlotRNode(JSObject* obj, int slot, RangeAttrs& attrs) {
  JS::Value v = JS::GetReservedSlot(obj, slot);
  RNode n;
  if (!v.isObject()) return n;
  JSObject* o = js::IsCrossCompartmentWrapper(&v.toObject()) ? js::CheckedUnwrapStatic(&v.toObject()) : &v.toObject();
  if (!o) return n;
  if (uint32_t id = ReflectorNode(o)) n.id = id;
  else if (JS::GetClass(o) == &kAttrClass) n.attr = attrs.Tag(o);
  return n;
}
// Puts node n in a slot (its reflector, or its Attr).
static bool SetSlotRNode(JSContext* cx, JS::HandleObject obj, int slot, const RangeAttrs& attrs, RNode n) {
  JS::RootedValue v(cx);
  if (!RNodeValue(cx, attrs, n, &v)) return false;
  JS::SetReservedSlot(obj, slot, v);
  return true;
}

// ---- filtering ----

// DOM #concept-node-filter: 1 accept, 2 reject, 3 skip; false with an exception (the filter's, or an
// InvalidStateError when the filter is already running).
static bool FilterNode(JSContext* cx, JS::HandleObject trav, const RangeAttrs& attrs, RNode node, uint16_t* result) {
  if (JS::GetReservedSlot(trav, TRAV_ACTIVE).isTrue()) return ThrowNamedDOMException(cx, "InvalidStateError", "The filter is already running");
  uint32_t whatToShow = uint32_t(JS::GetReservedSlot(trav, TRAV_WHAT_TO_SHOW).toNumber());
  int n = RType(node) - 1;
  if (!((whatToShow >> n) & 1)) {
    *result = 3;
    return true;
  }
  JS::RootedValue filter(cx, JS::GetReservedSlot(trav, TRAV_FILTER));
  if (filter.isNull()) {
    *result = 1;
    return true;
  }
  JS::SetReservedSlot(trav, TRAV_ACTIVE, JS::TrueValue());
  JS::RootedValue nodeValue(cx), r(cx);
  bool ok = RNodeValue(cx, attrs, node, &nodeValue) && CallNodeFilter(cx, filter, nodeValue, &r) && JS::ToUint16(cx, r, result);
  JS::SetReservedSlot(trav, TRAV_ACTIVE, JS::FalseValue());
  return ok;
}

// ---- TreeWalker (DOM #interface-treewalker) ----

#define TRAVERSAL_MEMBER                             \
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);  \
  JSAutoRealm ar(cx, &args.callee());                \
  JS::RootedObject trav(cx, RangeThis(args));        \
  RangeAttrs attrs(cx)

template <int Slot>
static bool Traversal_slot(JSContext* cx, unsigned argc, JS::Value* vp) {
  TRAVERSAL_MEMBER;
  args.rval().set(JS::GetReservedSlot(trav, Slot));
  return JS_WrapValue(cx, args.rval());
}
NATIVE(TreeWalker_set_currentNode) {
  TRAVERSAL_MEMBER;
  RNode node;
  if (!ArgRNode(cx, args, 0, "TreeWalker.currentNode setter", attrs, &node)) return false;
  JS::RootedValue v(cx, args[0]);
  JS::SetReservedSlot(trav, TRAV_CURRENT, v);
  args.rval().setUndefined();
  return true;
}
// Accepts node: it becomes the current node and the result.
static bool WalkerAccept(JSContext* cx, JS::HandleObject trav, const RangeAttrs& attrs, RNode node, JS::MutableHandleValue rval) {
  return SetSlotRNode(cx, trav, TRAV_CURRENT, attrs, node) && RNodeValue(cx, attrs, node, rval);
}
NATIVE(TreeWalker_parentNode) {
  TRAVERSAL_MEMBER;
  RNode root = SlotRNode(trav, TRAV_ROOT, attrs), node = SlotRNode(trav, TRAV_CURRENT, attrs);
  while (!node.null() && node != root) {
    node = RParent(node);
    uint16_t result;
    if (!node.null()) {
      if (!FilterNode(cx, trav, attrs, node, &result)) return false;
      if (result == 1) return WalkerAccept(cx, trav, attrs, node, args.rval());
    }
  }
  args.rval().setNull();
  return true;
}
// DOM #concept-traverse-children: first (firstChild) or last (lastChild)
template <bool First>
static bool TreeWalker_children(JSContext* cx, unsigned argc, JS::Value* vp) {
  TRAVERSAL_MEMBER;
  RNode root = SlotRNode(trav, TRAV_ROOT, attrs), current = SlotRNode(trav, TRAV_CURRENT, attrs);
  RNode node = First ? RFirstChild(current) : RLastChild(current);
  while (!node.null()) {
    uint16_t result;
    if (!FilterNode(cx, trav, attrs, node, &result)) return false;
    if (result == 1) return WalkerAccept(cx, trav, attrs, node, args.rval());
    if (result == 3) {
      RNode child = First ? RFirstChild(node) : RLastChild(node);
      if (!child.null()) {
        node = child;
        continue;
      }
    }
    for (;;) {
      RNode sibling = First ? RNext(node) : RPrevious(node);
      if (!sibling.null()) {
        node = sibling;
        break;
      }
      RNode parent = RParent(node);
      // (the current node as it is now: the filter may have moved it)
      if (parent.null() || parent == root || parent == SlotRNode(trav, TRAV_CURRENT, attrs)) {
        args.rval().setNull();
        return true;
      }
      node = parent;
    }
  }
  args.rval().setNull();
  return true;
}
// DOM #concept-traverse-siblings: next (nextSibling) or previous (previousSibling)
template <bool Next>
static bool TreeWalker_siblings(JSContext* cx, unsigned argc, JS::Value* vp) {
  TRAVERSAL_MEMBER;
  RNode root = SlotRNode(trav, TRAV_ROOT, attrs), node = SlotRNode(trav, TRAV_CURRENT, attrs);
  args.rval().setNull();
  if (node == root) return true;
  for (;;) {
    RNode sibling = Next ? RNext(node) : RPrevious(node);
    while (!sibling.null()) {
      node = sibling;
      uint16_t result;
      if (!FilterNode(cx, trav, attrs, node, &result)) return false;
      if (result == 1) return WalkerAccept(cx, trav, attrs, node, args.rval());
      sibling = Next ? RFirstChild(node) : RLastChild(node);
      if (result == 2 || sibling.null()) sibling = Next ? RNext(node) : RPrevious(node);
    }
    node = RParent(node);
    if (node.null() || node == root) return true;
    uint16_t result;
    if (!FilterNode(cx, trav, attrs, node, &result)) return false;
    if (result == 1) return true;
  }
}
NATIVE(TreeWalker_previousNode) {
  TRAVERSAL_MEMBER;
  RNode root = SlotRNode(trav, TRAV_ROOT, attrs), node = SlotRNode(trav, TRAV_CURRENT, attrs);
  uint16_t result;
  while (node != root) {
    RNode sibling = RPrevious(node);
    while (!sibling.null()) {
      node = sibling;
      if (!FilterNode(cx, trav, attrs, node, &result)) return false;
      while (result != 2 && !RLastChild(node).null()) {
        node = RLastChild(node);
        if (!FilterNode(cx, trav, attrs, node, &result)) return false;
      }
      if (result == 1) return WalkerAccept(cx, trav, attrs, node, args.rval());
      sibling = RPrevious(node);
    }
    if (node == root || RParent(node).null()) break;
    node = RParent(node);
    if (!FilterNode(cx, trav, attrs, node, &result)) return false;
    if (result == 1) return WalkerAccept(cx, trav, attrs, node, args.rval());
  }
  args.rval().setNull();
  return true;
}
NATIVE(TreeWalker_nextNode) {
  TRAVERSAL_MEMBER;
  RNode root = SlotRNode(trav, TRAV_ROOT, attrs), node = SlotRNode(trav, TRAV_CURRENT, attrs);
  uint16_t result = 1;
  args.rval().setNull();
  for (;;) {
    while (result != 2 && !RFirstChild(node).null()) {
      node = RFirstChild(node);
      if (!FilterNode(cx, trav, attrs, node, &result)) return false;
      if (result == 1) return WalkerAccept(cx, trav, attrs, node, args.rval());
    }
    RNode sibling;
    for (RNode temporary = node; !temporary.null(); temporary = RParent(temporary)) {
      if (temporary == root) return true;
      sibling = RNext(temporary);
      if (!sibling.null()) {
        node = sibling;
        break;
      }
    }
    if (sibling.null()) return true;
    if (!FilterNode(cx, trav, attrs, node, &result)) return false;
    if (result == 1) return WalkerAccept(cx, trav, attrs, node, args.rval());
  }
}

// The prototype's members after its constructor, in the JS glue's order (the key-order fixture's).
static bool DefineTreeWalkerMembers(JSContext* cx, JS::HandleObject proto, int i) {
  int slot = kNativeSlotBase + i;
  struct Attr_ {
    const char* name;
    const char* getterName;
    JSNative get;
  };
  static const Attr_ kAttrs[] = {{"root", "get root", Traversal_slot<TRAV_ROOT>},
                                 {"whatToShow", "get whatToShow", Traversal_slot<TRAV_WHAT_TO_SHOW>},
                                 {"filter", "get filter", Traversal_slot<TRAV_FILTER>}};
  JS::RootedObject g(cx), s(cx);
  for (const Attr_& a : kAttrs) {
    if (!(g = NewTrampoline(cx, a.get, 0, a.getterName, slot, 0)) || !JS_DefineProperty(cx, proto, a.name, g, nullptr, JSPROP_ENUMERATE)) {
      return false;
    }
  }
  if (!(g = NewTrampoline(cx, Traversal_slot<TRAV_CURRENT>, 0, "get currentNode", slot, 0)) ||
      !(s = NewTrampoline(cx, TreeWalker_set_currentNode, 1, "set currentNode", slot, 0)) ||
      !JS_DefineProperty(cx, proto, "currentNode", g, s, JSPROP_ENUMERATE)) {
    return false;
  }
  struct Fn {
    const char* name;
    JSNative fn;
  };
  static const Fn kFns[] = {{"parentNode", TreeWalker_parentNode},          {"firstChild", TreeWalker_children<true>},
                            {"lastChild", TreeWalker_children<false>},      {"previousSibling", TreeWalker_siblings<false>},
                            {"nextSibling", TreeWalker_siblings<true>},     {"previousNode", TreeWalker_previousNode},
                            {"nextNode", TreeWalker_nextNode}};
  for (const Fn& fn : kFns) {
    if (!(g = NewTrampoline(cx, fn.fn, 0, fn.name, slot, 0)) || !JS_DefineProperty(cx, proto, fn.name, g, JSPROP_ENUMERATE)) return false;
  }
  return true;
}

// ---- NodeIterator (DOM #interface-nodeiterator) ----

// The reference and pointerBeforeReference: the record's, or the slots' for an Attr root.
static void IteratorReference(JSObject* it, RangeAttrs& attrs, RNode* reference, bool* before) {
  if (LiveBoundary* r = JS::GetMaybePtrFromReservedSlot<LiveBoundary>(it, TRAV_RECORD)) {
    *reference = RNode{r->node1};
    *before = r->offset1 == 1;
    return;
  }
  *reference = SlotRNode(it, TRAV_CURRENT, attrs);
  *before = JS::GetReservedSlot(it, TRAV_BEFORE).isTrue();
}
NATIVE(NodeIterator_referenceNode) {
  TRAVERSAL_MEMBER;
  RNode reference;
  bool before;
  IteratorReference(trav, attrs, &reference, &before);
  return RNodeValue(cx, attrs, reference, args.rval());
}
NATIVE(NodeIterator_pointerBeforeReferenceNode) {
  TRAVERSAL_MEMBER;
  RNode reference;
  bool before;
  IteratorReference(trav, attrs, &reference, &before);
  args.rval().setBoolean(before);
  return true;
}
// DOM #concept-nodeiterator-traverse: next (nextNode) or previous (previousNode)
template <bool Next>
static bool NodeIterator_traverse(JSContext* cx, unsigned argc, JS::Value* vp) {
  TRAVERSAL_MEMBER;
  RNode root = SlotRNode(trav, TRAV_ROOT, attrs), node;
  bool before;
  IteratorReference(trav, attrs, &node, &before);
  for (;;) {
    if (Next) {
      if (!before) {
        node = RFollowing(node, root);
        if (node.null()) break;
      } else {
        before = false;
      }
    } else if (before) {
      // (the node before node in tree order, inside root)
      if (node == root) {
        node = RNode();
        break;
      }
      RNode p = RPrevious(node);
      if (p.null()) {
        node = RParent(node);
      } else {
        for (RNode last = RLastChild(p); !last.null(); last = RLastChild(p)) p = last;
        node = p;
      }
      if (node.null()) break;
    } else {
      before = true;
    }
    uint16_t result;
    if (!FilterNode(cx, trav, attrs, node, &result)) return false;
    if (result == 1) {
      if (LiveBoundary* r = JS::GetMaybePtrFromReservedSlot<LiveBoundary>(trav, TRAV_RECORD)) {
        r->node1 = node.id;
        r->offset1 = before ? 1 : 0;
      } else {
        if (!SetSlotRNode(cx, trav, TRAV_CURRENT, attrs, node)) return false;
        JS::SetReservedSlot(trav, TRAV_BEFORE, JS::BooleanValue(before));
      }
      return RNodeValue(cx, attrs, node, args.rval());
    }
  }
  args.rval().setNull();
  return true;
}
NATIVE(NodeIterator_detach) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  args.rval().setUndefined();
  return true;
}
static bool DefineNodeIteratorMembers(JSContext* cx, JS::HandleObject proto, int i) {
  int slot = kNativeSlotBase + i;
  struct Attr_ {
    const char* name;
    const char* getterName;
    JSNative get;
  };
  static const Attr_ kAttrs[] = {{"root", "get root", Traversal_slot<TRAV_ROOT>},
                                 {"referenceNode", "get referenceNode", NodeIterator_referenceNode},
                                 {"pointerBeforeReferenceNode", "get pointerBeforeReferenceNode", NodeIterator_pointerBeforeReferenceNode},
                                 {"whatToShow", "get whatToShow", Traversal_slot<TRAV_WHAT_TO_SHOW>},
                                 {"filter", "get filter", Traversal_slot<TRAV_FILTER>}};
  JS::RootedObject g(cx);
  for (const Attr_& a : kAttrs) {
    if (!(g = NewTrampoline(cx, a.get, 0, a.getterName, slot, 0)) || !JS_DefineProperty(cx, proto, a.name, g, nullptr, JSPROP_ENUMERATE)) {
      return false;
    }
  }
  struct Fn {
    const char* name;
    JSNative fn;
  };
  static const Fn kFns[] = {{"nextNode", NodeIterator_traverse<true>}, {"previousNode", NodeIterator_traverse<false>},
                            {"detach", NodeIterator_detach}};
  for (const Fn& fn : kFns) {
    if (!(g = NewTrampoline(cx, fn.fn, 0, fn.name, slot, 0)) || !JS_DefineProperty(cx, proto, fn.name, g, JSPROP_ENUMERATE)) return false;
  }
  return true;
}

// ---- Document.createNodeIterator and createTreeWalker ----

// (root, whatToShow = 0xFFFFFFFF, filter = null), converted in order; the new object in the
// document's window (the realm of `this`), with the root, whatToShow and filter in its slots.
template <bool Iterator>
static bool Document_createTraversal(JSContext* cx, unsigned argc, JS::Value* vp) {
  THIS_NODE;
  (void)self;
  const char* what = Iterator ? "Document.createNodeIterator" : "Document.createTreeWalker";
  RangeAttrs attrs(cx);
  RNode root;
  if (!ArgRNode(cx, args, 0, what, attrs, &root)) return false;
  uint32_t whatToShow = 0xFFFFFFFF;
  if (!args.get(1).isUndefined() && !JS::ToUint32(cx, args[1], &whatToShow)) return false;
  JS::RootedValue filter(cx, JS::NullValue());
  if (!args.get(2).isNullOrUndefined()) {
    if (!args[2].isObject()) return ThrowTypeError(cx, "%s: Argument 3 is not an object.", what);
    filter = args[2];
  }
  JSObject* doc = js::CheckedUnwrapStatic(&args.thisv().toObject());
  JS::RootedObject global(cx, JS::GetNonCCWObjectGlobal(doc)), proto(cx), ctor(cx);
  if (!EnsureInterface(cx, global, Iterator ? IFACE_NODE_ITERATOR : IFACE_TREE_WALKER, &proto, &ctor)) return false;
  JS::RootedObject obj(cx);
  {
    JSAutoRealm ar(cx, global);
    obj = JS_NewObjectWithGivenProto(cx, Iterator ? &kNodeIteratorClass : &kTreeWalkerClass, proto);
  }
  if (!obj) return false;
  JS::RootedValue rootValue(cx, args[0]);
  JS::SetReservedSlot(obj, TRAV_ROOT, rootValue);
  JS::SetReservedSlot(obj, TRAV_WHAT_TO_SHOW, JS::NumberValue(whatToShow));
  JS::SetReservedSlot(obj, TRAV_FILTER, filter);
  JS::SetReservedSlot(obj, TRAV_ACTIVE, JS::FalseValue());
  JS::SetReservedSlot(obj, TRAV_CURRENT, rootValue);
  JS::SetReservedSlot(obj, TRAV_BEFORE, JS::TrueValue());
  if (Iterator && !root.attr) {
    JS::SetReservedSlot(obj, TRAV_RECORD, JS::PrivateValue(NewLiveBoundary(LIVE_NODE_ITERATOR, root.id, 1, root.id, 0)));
  }
  args.rval().setObject(*obj);
  return JS_WrapValue(cx, args.rval());
}
