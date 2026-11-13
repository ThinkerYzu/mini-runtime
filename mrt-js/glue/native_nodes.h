// Node, CharacterData, Text and ChildNode members in C++ (A27 native bindings stage 4, task 13f40,
// NATIVE-DOM-BINDINGS.md "Stage 4"). Included once, by mrt_js.cpp, after the trampolines and the
// tree, mutation and live range helpers it uses; not a header of its own.
//
// These members were JS functions every window instantiated (prelude.js, bridge.js). Here each is
// a MemberTrampoline made where the JS defined it: prelude.js and bridge.js call __mrtNodeMember at
// the same point, so each prototype keeps its own key order, and record the functions as native
// members, which their receiver-check pass then leaves alone.
//
// An Attr is still bridge.js's JS object until stage 5 (e9dce). A Node member that takes an Attr as
// its receiver or an argument reads it through one adapter, __mrt.attrInfo (AttrOf below).

// ---- the Attr adapter (until stage 5) ----

// What a node member needs of an Attr: its owner element (0 when detached), its names, the value
// it keeps while detached, and its place in the order of disconnected trees.
struct AttrInfo {
  uint32_t element = 0;
  std::optional<std::string> ns, prefix;
  std::string local, detachedValue;
  double order = 0;
  JSObject* object = nullptr;  // (unwrapped; only compared, never kept across a GC)
};

// Whether `v` is an Attr; its data in *out. A node, or anything that is not an object, is not
// one, and costs no call into JS.
static bool AttrOf(JSContext* cx, JS::HandleValue v, AttrInfo* out, bool* isAttr) {
  *isAttr = false;
  if (!v.isObject() || NodeOf(v)) return true;
  // (a global whose bridge.js has not run, a worker's or a test page's, has no Attr)
  JS::RootedObject global(cx, JS::CurrentGlobalOrNull(cx));
  JS::RootedValue mrt(cx), hook(cx), info(cx);
  if (!global || !JS_GetProperty(cx, global, "__mrt", &mrt)) return false;
  if (!mrt.isObject()) return true;
  JS::RootedObject mrtObj(cx, &mrt.toObject());
  if (!JS_GetProperty(cx, mrtObj, "attrInfo", &hook)) return false;
  if (!hook.isObject() || !JS::IsCallable(&hook.toObject())) return true;
  JS::RootedValueArray<1> hookArgs(cx);
  hookArgs[0].set(v);
  if (!JS::Call(cx, mrt, hook, hookArgs, &info)) return false;
  if (!info.isObject()) return true;
  JS::RootedObject arr(cx, &info.toObject());
  JS::RootedValue part(cx);
  if (!JS_GetElement(cx, arr, 0, &part)) return false;
  out->element = NodeOf(part);
  std::string s;
  for (int i : {1, 2}) {
    if (!JS_GetElement(cx, arr, i, &part)) return false;
    if (part.isNullOrUndefined()) continue;
    if (!ArgUTF8(cx, part, s)) return false;
    (i == 1 ? out->ns : out->prefix) = s;
  }
  if (!JS_GetElement(cx, arr, 3, &part) || !ArgUTF8(cx, part, out->local)) return false;
  if (!JS_GetElement(cx, arr, 4, &part) || !ArgDOMString(cx, part, out->detachedValue)) return false;
  if (!JS_GetElement(cx, arr, 5, &part)) return false;
  out->order = part.isNumber() ? part.toNumber() : 0;
  out->object = js::CheckedUnwrapStatic(&v.toObject());
  *isAttr = true;
  return true;
}

// An Attr's value: its element's attribute while it has one (Attr::GetValue), else the one it kept.
static std::string AttrValue(const AttrInfo& a) {
  if (a.element) {
    const char* s;
    size_t len;
    const std::string& ns = a.ns ? *a.ns : std::string();
    if (mrt_dom_get_attr_ns(tJs->host, a.element, ns.data(), ns.size(), a.local.data(), a.local.size(), &s, &len)) {
      return std::string(s, len);
    }
  }
  return a.detachedValue;
}

// `this` of a Node member: a node (*id) or an Attr (*isAttr, *attr); anything else throws the
// trampoline's TypeError.
static bool ThisNodeOrAttr(JSContext* cx, const JS::CallArgs& args, uint32_t* id, AttrInfo* attr, bool* isAttr) {
  *id = NodeOf(args.thisv());
  *isAttr = false;
  if (*id) return true;
  if (!AttrOf(cx, args.thisv(), attr, isAttr)) return false;
  return *isAttr || ThrowNotImplementing(cx, args);
}

// Node's own members check their argument count after `this` (Web IDL #dfn-create-operation-function
// steps 2 and 5): the trampoline does not check a Node member's receiver (an Attr is one), so it
// leaves the count to them (Global_mrtNodeMember gives their trampolines no required count).
static bool NodeArgCount(JSContext* cx, const JS::CallArgs& args, const char* member, unsigned required) {
  if (args.length() >= required) return true;
  return ThrowTypeError(cx, "Node.%s: At least %u argument%s required, but only %u passed", member, required, required == 1 ? "" : "s",
                        args.length());
}

// A Node argument (Web IDL's interface conversion with Gecko's messages): a node in *id or an Attr in
// *attr; null when `nullable` and null or undefined (both 0 and not an Attr).
static bool ArgNodeOrAttr(JSContext* cx, const JS::CallArgs& args, const char* member, unsigned i, uint32_t* id, AttrInfo* attr,
                          bool* isAttr, bool nullable) {
  *id = 0;
  *isAttr = false;
  JS::HandleValue v = args.get(i);
  if (nullable && v.isNullOrUndefined()) return true;
  if (!v.isObject()) return ThrowTypeError(cx, "Node.%s: Argument %u is not an object.", member, i + 1);
  if ((*id = NodeOf(v))) return true;
  if (!AttrOf(cx, v, attr, isAttr)) return false;
  return *isAttr || ThrowTypeError(cx, "Node.%s: Argument %u does not implement interface Node.", member, i + 1);
}

// ---- small readers of the arena ----

static std::optional<std::string> ElementPart(uint32_t el, int32_t part) {
  const char* s;
  size_t len;
  if (!mrt_dom_element_part(tJs->host, el, part, &s, &len)) return std::nullopt;
  return std::string(s, len);
}
static std::optional<std::string> AttrPart(uint32_t el, uint32_t i, int32_t part) {
  const char* s;
  size_t len;
  if (!mrt_dom_attr_part(tJs->host, el, i, part, &s, &len)) return std::nullopt;
  return std::string(s, len);
}
static uint32_t AttrCount(uint32_t el) {
  uint32_t n = 0;
  while (AttrPart(el, n, 2)) n++;
  return n;
}
static std::string TextData(uint32_t node) {
  const char* s;
  size_t len;
  mrt_dom_text_content(tJs->host, node, &s, &len);
  return std::string(s, len);
}
static std::string NameOf(uint32_t node) {
  const char* s;
  size_t len;
  mrt_dom_name(tJs->host, node, &s, &len);
  return std::string(s, len);
}
static std::string DoctypeIdOf(uint32_t node, int which) {
  const char* s;
  size_t len;
  mrt_dom_doctype_id(tJs->host, node, which, &s, &len);
  return std::string(s, len);
}
static bool IsCharacterDataType(int type) { return type == 3 || type == 4 || type == 7 || type == 8; }
// (Text or CDATASection, the nodes Text's members and wholeText take)
static bool IsTextNode(uint32_t node) { return node && mrt_dom_kind(tJs->host, node) == KIND_TEXT; }

// A character data node's data as a JS string (UTF-16, lone surrogates kept).
static JSString* DataString(JSContext* cx, uint32_t node) {
  std::string data = TextData(node);
  JS::RootedValue v(cx);
  if (!NewString(cx, data.data(), data.size(), &v)) return nullptr;
  return v.toString();
}

static bool ThrowIndexSizeError(JSContext* cx) {
  return ThrowNamedDOMException(cx, "IndexSizeError", "Index or size is negative or greater than the allowed amount");
}

// DOM #concept-cd-replace (CharacterData::SetTextInternal): count UTF-16 units at offset replaced by
// `data`, the data set once (one characterData record with the whole old value), the live ranges
// moved. An offset past the length is an IndexSizeError; a count past the end is clamped.
static bool ReplaceData(JSContext* cx, uint32_t node, uint32_t offset, uint32_t count, JS::HandleString data) {
  JS::RootedString old(cx, DataString(cx, node));
  if (!old) return false;
  size_t length = JS_GetStringLength(old);
  if (offset > length) return ThrowIndexSizeError(cx);
  if (count > length - offset) count = uint32_t(length - offset);
  JS::RootedString head(cx, JS_NewDependentString(cx, old, 0, offset));
  JS::RootedString tail(cx, head ? JS_NewDependentString(cx, old, offset + count, length - offset - count) : nullptr);
  if (!tail) return false;
  JS::RootedString joined(cx, JS_ConcatStrings(cx, head, data));
  if (joined) joined = JS_ConcatStrings(cx, joined, tail);
  if (!joined) return false;
  std::string text;
  JS::RootedValue joinedValue(cx, JS::StringValue(joined));
  if (!ArgDOMString(cx, joinedValue, text)) return false;
  NotifyCharacterDataWillChange(node);
  mrt_dom_set_text_content(tJs->host, node, text.data(), text.size());
  LiveRangesReplaceData(node, offset, count, uint32_t(JS_GetStringLength(data)));
  return true;
}

// Web IDL's unsigned long: ToUint32.
static bool ArgUnsignedLong(JSContext* cx, JS::HandleValue v, uint32_t* out) { return JS::ToUint32(cx, v, out); }

// ---- Node ----

// Node.isSameNode(otherNode) (DOM #dom-node-issamenode)
NATIVE(Node_isSameNode) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  uint32_t self, other;
  AttrInfo selfAttr, otherAttr;
  bool selfIsAttr, otherIsAttr;
  if (!ThisNodeOrAttr(cx, args, &self, &selfAttr, &selfIsAttr) || !NodeArgCount(cx, args, "isSameNode", 1) ||
      !ArgNodeOrAttr(cx, args, "isSameNode", 0, &other, &otherAttr, &otherIsAttr, true)) {
    return false;
  }
  args.rval().setBoolean(selfIsAttr ? otherIsAttr && otherAttr.object == selfAttr.object : other == self);
  return true;
}

// Two nodes' own parts equal (DOM #concept-node-equals steps 1 and 2; Gecko's nsINode::IsEqualNode):
// an element by namespace, prefix, local name and its attributes as a set (namespace, local name,
// value); character data by its data, a PI by its target too, a doctype by its name and ids.
static bool ShallowEqual(uint32_t a, uint32_t b) {
  int type = NodeTypeOf(a);
  if (type != NodeTypeOf(b)) return false;
  switch (type) {
    case 1: {
      if (ElementPart(a, 0) != ElementPart(b, 0) || ElementPart(a, 1) != ElementPart(b, 1) || LocalName(a) != LocalName(b)) return false;
      uint32_t n = AttrCount(a);
      if (n != AttrCount(b)) return false;
      for (uint32_t i = 0; i < n; i++) {
        std::string ns = AttrPart(a, i, 0).value_or(""), local = *AttrPart(a, i, 2), value = AttrPart(a, i, 3).value_or("");
        const char* s;
        size_t len;
        if (!mrt_dom_get_attr_ns(tJs->host, b, ns.data(), ns.size(), local.data(), local.size(), &s, &len) || value != std::string(s, len)) {
          return false;
        }
      }
      return true;
    }
    case 7:
      if (NameOf(a) != NameOf(b)) return false;
      [[fallthrough]];
    case 3:
    case 4:
    case 8: return TextData(a) == TextData(b);
    case 10: return NameOf(a) == NameOf(b) && DoctypeIdOf(a, 0) == DoctypeIdOf(b, 0) && DoctypeIdOf(a, 1) == DoctypeIdOf(b, 1);
    default: return true;
  }
}

// Node.isEqualNode(otherNode) (DOM #dom-node-isequalnode): the two trees compared node by node, each
// node's children in order. An Attr equals an Attr of the same namespace, local name and value.
NATIVE(Node_isEqualNode) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  uint32_t self, other;
  AttrInfo selfAttr, otherAttr;
  bool selfIsAttr, otherIsAttr;
  if (!ThisNodeOrAttr(cx, args, &self, &selfAttr, &selfIsAttr) || !NodeArgCount(cx, args, "isEqualNode", 1) ||
      !ArgNodeOrAttr(cx, args, "isEqualNode", 0, &other, &otherAttr, &otherIsAttr, true)) {
    return false;
  }
  if (!other && !otherIsAttr) {
    args.rval().setBoolean(false);
    return true;
  }
  if (selfIsAttr || otherIsAttr) {
    args.rval().setBoolean(selfIsAttr && otherIsAttr && selfAttr.ns == otherAttr.ns && selfAttr.local == otherAttr.local &&
                           AttrValue(selfAttr) == AttrValue(otherAttr));
    return true;
  }
  // (a stack of pairs, not recursion: a deep tree must not exhaust the C stack)
  std::vector<std::pair<uint32_t, uint32_t>> pairs{{self, other}};
  bool equal = true;
  while (equal && !pairs.empty()) {
    auto [a, b] = pairs.back();
    pairs.pop_back();
    if (a == b) continue;
    if (!ShallowEqual(a, b)) {
      equal = false;
      break;
    }
    uint32_t x = FirstChild(a), y = FirstChild(b);
    for (; x && y; x = NextSibling(x), y = NextSibling(y)) pairs.emplace_back(x, y);
    if (x || y) equal = false;
  }
  args.rval().setBoolean(equal);
  return true;
}

// Node.compareDocumentPosition(other) (DOM #dom-node-comparedocumentposition, as Gecko's
// nsINode::CompareDocumentPosition): the two parent chains compared from their roots, then the order
// of the two siblings where they part. An Attr is placed by its owner element, after it and before
// its children, and two Attrs of one element by the order of its attributes. Nodes of different
// trees are disconnected, ordered by their roots: a node root by its node id (ids only grow, and a
// compaction that renumbers them keeps their order, so no table is kept), a detached Attr after
// every node, by the order bridge.js gave it.
enum : int32_t {
  POSITION_DISCONNECTED = 1, POSITION_PRECEDING = 2, POSITION_FOLLOWING = 4, POSITION_CONTAINS = 8,
  POSITION_CONTAINED_BY = 16, POSITION_IMPLEMENTATION_SPECIFIC = 32
};
// (the index of an element's attribute of this namespace and local name, or -1)
static int64_t AttrIndexOf(uint32_t el, const AttrInfo& a) {
  for (uint32_t i = 0;; i++) {
    std::optional<std::string> local = AttrPart(el, i, 2);
    if (!local) return -1;
    if (*local == a.local && AttrPart(el, i, 0) == a.ns) return i;
  }
}
NATIVE(Node_compareDocumentPosition) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  uint32_t self, other;
  AttrInfo attr2, attr1;
  bool isAttr2, isAttr1;
  if (!ThisNodeOrAttr(cx, args, &self, &attr2, &isAttr2) || !NodeArgCount(cx, args, "compareDocumentPosition", 1) ||
      !ArgNodeOrAttr(cx, args, "compareDocumentPosition", 0, &other, &attr1, &isAttr1, false)) {
    return false;
  }
  auto result = [&](int32_t r) {
    args.rval().setInt32(r);
    return true;
  };
  if (isAttr1 == isAttr2 && (isAttr1 ? attr1.object == attr2.object : other == self)) return result(0);
  // node1 is `other`, node2 is `this`; an Attr stands for its owner element, a detached one for itself (0)
  uint32_t node1 = isAttr1 ? attr1.element : other, node2 = isAttr2 ? attr2.element : self;
  if (isAttr1 && isAttr2 && node1 && node1 == node2) {
    int64_t i1 = AttrIndexOf(node2, attr1), i2 = AttrIndexOf(node2, attr2);
    return result(POSITION_IMPLEMENTATION_SPECIFIC | (i1 >= 0 && (i2 < 0 || i1 < i2) ? POSITION_PRECEDING : POSITION_FOLLOWING));
  }
  // the roots: a node's subtree root, or a detached Attr itself
  auto rootKey = [](uint32_t node, const AttrInfo& attr) { return node ? double(SubtreeRoot(node)) : 4294967296.0 + attr.order; };
  double root1 = rootKey(node1, attr1), root2 = rootKey(node2, attr2);
  if (root1 != root2 || !node1) {
    return result(POSITION_DISCONNECTED | POSITION_IMPLEMENTATION_SPECIFIC | (root1 < root2 ? POSITION_PRECEDING : POSITION_FOLLOWING));
  }
  // one Attr's owner element is the other node
  if (node1 == node2) {
    return result(isAttr2 ? POSITION_CONTAINS | POSITION_PRECEDING : POSITION_CONTAINED_BY | POSITION_FOLLOWING);
  }
  std::vector<uint32_t> mine, theirs;
  for (uint32_t n = node2; n; n = ParentNode(n)) mine.push_back(n);
  for (uint32_t n = node1; n; n = ParentNode(n)) theirs.push_back(n);
  ptrdiff_t i = ptrdiff_t(mine.size()) - 1, j = ptrdiff_t(theirs.size()) - 1;
  while (i >= 0 && j >= 0 && mine[i] == theirs[j]) {
    i--;
    j--;
  }
  // one chain ended: that node is an ancestor of the other (an Attr's ancestors are its owner's, so
  // its owner's ancestor only precedes it)
  if (i < 0) return result(isAttr2 ? POSITION_FOLLOWING : POSITION_CONTAINED_BY | POSITION_FOLLOWING);
  if (j < 0) return result(isAttr1 ? POSITION_PRECEDING : POSITION_CONTAINS | POSITION_PRECEDING);
  for (uint32_t s = NextSibling(mine[i]); s; s = NextSibling(s)) {
    if (s == theirs[j]) return result(POSITION_FOLLOWING);
  }
  return result(POSITION_PRECEDING);
}

// DOM #locate-a-namespace and #locate-a-namespace-prefix, for lookupNamespaceURI, lookupPrefix and
// isDefaultNamespace. The search starts at the node's element (Gecko's GetNameSpaceElement): an
// element itself, a document's root element, an attribute's owner, character data's parent element,
// nothing for a fragment or a doctype. From it the inclusive ancestor elements are searched, each for
// its own namespace and prefix first, then for its declarations (attributes in the XMLNS namespace).
// Gecko looks at the declarations only (nsIContent::LookupNamespaceURIInternal, the WPT expectations
// of Node-lookupNamespaceURI.html); the DOM Standard decides here (task 3ac91).
static const char kXMLNamespace[] = "http://www.w3.org/XML/1998/namespace";
static const char kXMLNSNamespace[] = "http://www.w3.org/2000/xmlns/";
static uint32_t NamespaceElement(uint32_t node, bool isAttr, const AttrInfo& attr) {
  if (isAttr) return attr.element;
  switch (NodeTypeOf(node)) {
    case 1: return node;
    case 9:
      for (uint32_t c = FirstChild(node); c; c = NextSibling(c)) {
        if (mrt_dom_kind(tJs->host, c) == KIND_ELEMENT) return c;
      }
      return 0;
    case 10:
    case 11: return 0;
    default: {
      uint32_t parent = ParentNode(node);
      return parent && mrt_dom_kind(tJs->host, parent) == KIND_ELEMENT ? parent : 0;
    }
  }
}
static uint32_t ParentElement(uint32_t el) {
  uint32_t parent = ParentNode(el);
  return parent && mrt_dom_kind(tJs->host, parent) == KIND_ELEMENT ? parent : 0;
}
// the namespace `prefix` (none for the default namespace) stands for at element `el`
static std::optional<std::string> LocateNamespace(uint32_t el, const std::optional<std::string>& prefix) {
  if (prefix == "xml") return std::string(kXMLNamespace);
  if (prefix == "xmlns") return std::string(kXMLNSNamespace);
  for (uint32_t e = el; e; e = ParentElement(e)) {
    std::optional<std::string> ns = ElementPart(e, 0);
    if (ns && ElementPart(e, 1) == prefix) return ns;
    for (uint32_t i = 0;; i++) {
      std::optional<std::string> local = AttrPart(e, i, 2);
      if (!local) break;
      if (AttrPart(e, i, 0) != kXMLNSNamespace) continue;
      std::optional<std::string> attrPrefix = AttrPart(e, i, 1);
      if (prefix ? attrPrefix == "xmlns" && *local == *prefix : !attrPrefix && *local == "xmlns") {
        std::string value = AttrPart(e, i, 3).value_or("");
        if (value.empty()) return std::nullopt;
        return value;
      }
    }
  }
  return std::nullopt;
}
// A DOMString? argument where the empty string is null too (the prefix and namespace arguments).
static bool ArgOptionalName(JSContext* cx, JS::HandleValue v, std::optional<std::string>* out) {
  out->reset();
  if (v.isNullOrUndefined()) return true;
  std::string s;
  if (!ArgDOMString(cx, v, s)) return false;
  if (!s.empty()) *out = std::move(s);
  return true;
}
static bool OptionalString(JSContext* cx, const std::optional<std::string>& s, JS::MutableHandleValue rval) {
  if (!s) {
    rval.setNull();
    return true;
  }
  return NewString(cx, s->data(), s->size(), rval);
}

NATIVE(Node_lookupNamespaceURI) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  uint32_t self;
  AttrInfo attr;
  bool isAttr;
  std::optional<std::string> prefix;
  if (!ThisNodeOrAttr(cx, args, &self, &attr, &isAttr) || !NodeArgCount(cx, args, "lookupNamespaceURI", 1) ||
      !ArgOptionalName(cx, args.get(0), &prefix)) {
    return false;
  }
  uint32_t el = NamespaceElement(self, isAttr, attr);
  return OptionalString(cx, el ? LocateNamespace(el, prefix) : std::nullopt, args.rval());
}

NATIVE(Node_lookupPrefix) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  uint32_t self;
  AttrInfo attr;
  bool isAttr;
  std::optional<std::string> ns;
  if (!ThisNodeOrAttr(cx, args, &self, &attr, &isAttr) || !NodeArgCount(cx, args, "lookupPrefix", 1) ||
      !ArgOptionalName(cx, args.get(0), &ns)) {
    return false;
  }
  args.rval().setNull();
  if (!ns) return true;
  for (uint32_t e = NamespaceElement(self, isAttr, attr); e; e = ParentElement(e)) {
    std::optional<std::string> prefix = ElementPart(e, 1);
    if (prefix && ElementPart(e, 0) == ns) return OptionalString(cx, prefix, args.rval());
    for (uint32_t i = 0;; i++) {
      std::optional<std::string> local = AttrPart(e, i, 2);
      if (!local) break;
      if (AttrPart(e, i, 1) == "xmlns" && AttrPart(e, i, 3).value_or("") == *ns) return OptionalString(cx, local, args.rval());
    }
  }
  return true;
}

NATIVE(Node_isDefaultNamespace) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  uint32_t self;
  AttrInfo attr;
  bool isAttr;
  std::optional<std::string> ns;
  if (!ThisNodeOrAttr(cx, args, &self, &attr, &isAttr) || !NodeArgCount(cx, args, "isDefaultNamespace", 1) ||
      !ArgOptionalName(cx, args.get(0), &ns)) {
    return false;
  }
  uint32_t el = NamespaceElement(self, isAttr, attr);
  args.rval().setBoolean((el ? LocateNamespace(el, std::nullopt) : std::nullopt) == ns);
  return true;
}

// Node.nodeValue: a CharacterData node's data (Text, CDATASection, ProcessingInstruction, Comment),
// set with null as the empty string ([LegacyNullToEmptyString]); null and ignored for the others. An
// Attr has its own nodeValue (bridge.js); this one, called on an Attr, reads null, as the JS did.
NATIVE(Node_nodeValue) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  uint32_t self;
  AttrInfo attr;
  bool isAttr;
  if (!ThisNodeOrAttr(cx, args, &self, &attr, &isAttr)) return false;
  if (isAttr || !IsCharacterDataType(NodeTypeOf(self))) {
    args.rval().setNull();
    return true;
  }
  std::string data = TextData(self);
  return NewString(cx, data.data(), data.size(), args.rval());
}
NATIVE(Node_set_nodeValue) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  uint32_t self;
  AttrInfo attr;
  bool isAttr;
  if (!ThisNodeOrAttr(cx, args, &self, &attr, &isAttr)) return false;
  AutoCEReaction ceReaction(cx);
  std::string text;
  if (!args.get(0).isNull() && !ArgDOMString(cx, args.get(0), text)) return false;
  if (!isAttr && IsCharacterDataType(NodeTypeOf(self))) SetTextContent(cx, self, text);
  args.rval().setUndefined();
  return true;
}

// Node.normalize() (DOM #dom-node-normalize): each descendant exclusive Text node in tree order, an
// empty one removed, the next ones merged into it with their live range steps. An Attr has no
// children.
NATIVE(Node_normalize) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  uint32_t self;
  AttrInfo attr;
  bool isAttr;
  if (!ThisNodeOrAttr(cx, args, &self, &attr, &isAttr)) return false;
  args.rval().setUndefined();
  if (isAttr) return true;
  AutoCEReaction ceReaction(cx);
  auto dataLength = [&](uint32_t n, size_t* length) {
    JSString* s = DataString(cx, n);
    if (!s) return false;
    *length = JS_GetStringLength(s);
    return true;
  };
  auto isExclusiveText = [](uint32_t n) { return n && NodeTypeOf(n) == 3; };
  // (the next node of each level being walked, below the one walked now)
  std::vector<uint32_t> resume;
  uint32_t node = FirstChild(self);
  for (;;) {
    if (!node) {
      if (resume.empty()) break;
      node = resume.back();
      resume.pop_back();
      continue;
    }
    if (!isExclusiveText(node)) {
      resume.push_back(NextSibling(node));
      node = FirstChild(node);
      continue;
    }
    uint32_t parent = ParentNode(node);
    size_t length;
    if (!dataLength(node, &length)) return false;
    if (length == 0) {
      uint32_t next = NextSibling(node);
      RemoveChildInternal(cx, parent, node);
      node = next;
      continue;
    }
    JS::RootedString data(cx, JS_GetEmptyString(cx));
    for (uint32_t c = NextSibling(node); isExclusiveText(c); c = NextSibling(c)) {
      JS::RootedString more(cx, DataString(cx, c));
      if (!more || !(data = JS_ConcatStrings(cx, data, more))) return false;
    }
    if (JS_GetStringLength(data) && !ReplaceData(cx, node, uint32_t(length), 0, data)) return false;
    size_t merged = length;
    for (uint32_t c = NextSibling(node); isExclusiveText(c); c = NextSibling(c)) {
      LiveRangesMergeText(node, c, uint32_t(merged));
      size_t more;
      if (!dataLength(c, &more)) return false;
      merged += more;
    }
    for (uint32_t c = NextSibling(node); isExclusiveText(c);) {
      uint32_t next = NextSibling(c);
      RemoveChildInternal(cx, parent, c);
      c = next;
    }
    node = NextSibling(node);
  }
  return true;
}

// ---- ChildNode ----

// ChildNode.remove() (DOM #dom-childnode-remove, nsINode::Remove): out of its parent, if it has one,
// as removeChild takes it (a page's removeChild is not called).
NATIVE(ChildNode_remove) {
  THIS_NODE;
  AutoCEReaction ceReaction(cx);
  if (uint32_t parent = ParentNode(self)) RemoveChildInternal(cx, parent, self);
  args.rval().setUndefined();
  return true;
}

// ---- CharacterData (CharacterData.webidl; Gecko's CharacterData::SubstringData, SetTextInternal) ----
//
// Offsets and counts are UTF-16 units, as JS strings are; an offset past the length throws
// IndexSizeError and a count past the end is clamped. Each edit sets the data once (ReplaceData).

NATIVE(CharacterData_substringData) {
  THIS_NODE;
  uint32_t offset, count;
  if (!ArgUnsignedLong(cx, args.get(0), &offset) || !ArgUnsignedLong(cx, args.get(1), &count)) return false;
  JS::RootedString data(cx, DataString(cx, self));
  if (!data) return false;
  size_t length = JS_GetStringLength(data);
  if (offset > length) return ThrowIndexSizeError(cx);
  size_t end = count < length - offset ? offset + count : length;
  JSString* sub = JS_NewDependentString(cx, data, offset, end - offset);
  if (!sub) return false;
  args.rval().setString(sub);
  return true;
}
NATIVE(CharacterData_appendData) {
  THIS_NODE;
  AutoCEReaction ceReaction(cx);
  JS::RootedString data(cx, JS::ToString(cx, args.get(0)));
  if (!data) return false;
  JSString* old = DataString(cx, self);
  if (!old || !ReplaceData(cx, self, uint32_t(JS_GetStringLength(old)), 0, data)) return false;
  args.rval().setUndefined();
  return true;
}
NATIVE(CharacterData_insertData) {
  THIS_NODE;
  AutoCEReaction ceReaction(cx);
  uint32_t offset;
  if (!ArgUnsignedLong(cx, args.get(0), &offset)) return false;
  JS::RootedString data(cx, JS::ToString(cx, args.get(1)));
  if (!data || !ReplaceData(cx, self, offset, 0, data)) return false;
  args.rval().setUndefined();
  return true;
}
NATIVE(CharacterData_deleteData) {
  THIS_NODE;
  AutoCEReaction ceReaction(cx);
  uint32_t offset, count;
  if (!ArgUnsignedLong(cx, args.get(0), &offset) || !ArgUnsignedLong(cx, args.get(1), &count)) return false;
  JS::RootedString empty(cx, JS_GetEmptyString(cx));
  if (!ReplaceData(cx, self, offset, count, empty)) return false;
  args.rval().setUndefined();
  return true;
}
NATIVE(CharacterData_replaceData) {
  THIS_NODE;
  AutoCEReaction ceReaction(cx);
  uint32_t offset, count;
  if (!ArgUnsignedLong(cx, args.get(0), &offset) || !ArgUnsignedLong(cx, args.get(1), &count)) return false;
  JS::RootedString data(cx, JS::ToString(cx, args.get(2)));
  if (!data || !ReplaceData(cx, self, offset, count, data)) return false;
  args.rval().setUndefined();
  return true;
}

// ---- Text ----

// Text.splitText(offset) (DOM #concept-text-split, Gecko's Text::SplitText): a new node of this
// node's kind (a CDATASection's is a CDATASection) with the data after offset, inserted after this
// one with the live range steps, then this node's data cut.
NATIVE(Text_splitText) {
  THIS_NODE;
  AutoCEReaction ceReaction(cx);
  uint32_t offset;
  if (!ArgUnsignedLong(cx, args.get(0), &offset)) return false;
  JS::RootedString data(cx, DataString(cx, self));
  if (!data) return false;
  size_t length = JS_GetStringLength(data);
  if (offset > length) return ThrowIndexSizeError(cx);
  JS::RootedValue rest(cx);
  JSString* restString = JS_NewDependentString(cx, data, offset, length - offset);
  if (!restString) return false;
  rest.setString(restString);
  std::string text;
  if (!ArgDOMString(cx, rest, text)) return false;
  bool cdata = mrt_dom_node_flags(tJs->host, self) & TEXT_CDATA;
  uint32_t newNode = cdata ? mrt_dom_create_node(tJs->host, 8, text.data(), text.size()) : mrt_dom_create_text(tJs->host, text.data(), text.size());
  OwnedBy(mrt_dom_node_document(tJs->host, self), newNode);
  if (uint32_t parent = ParentNode(self)) {
    if (int32_t r = InsertInternal(cx, parent, newNode, NextSibling(self))) return ThrowDOMException(cx, r);
    LiveRangesSplitText(self, newNode, offset);
  }
  JS::RootedString empty(cx, JS_GetEmptyString(cx));
  if (!ReplaceData(cx, self, offset, uint32_t(length - offset), empty)) return false;
  return Wrap(cx, newNode, args.rval());
}

// Text.wholeText: the data of the contiguous Text nodes (CDATASections included), in tree order.
NATIVE(Text_wholeText) {
  THIS_NODE;
  uint32_t first = self;
  for (uint32_t p = PreviousSibling(first); IsTextNode(p); p = PreviousSibling(p)) first = p;
  std::string out;
  for (uint32_t n = first; IsTextNode(n); n = NextSibling(n)) out += TextData(n);
  return NewString(cx, out.data(), out.size(), args.rval());
}

// ---- NonElementParentNode on DocumentFragment (Document's and ShadowRoot's getElementById are
// mrt_js.cpp's): the first element in tree order whose id is elementId ----

NATIVE(DocumentFragment_getElementById) {
  THIS_NODE;
  std::string id;
  if (!ArgDOMString(cx, args.get(0), id)) return false;
  return Wrap(cx, mrt_dom_get_element_by_id(tJs->host, self, id.data(), id.size()), args.rval());
}

// ---- where the JS glue defined them ----

// The members above, by interface and name: what __mrtNodeMember puts on the interface's prototype.
struct NodeMember {
  int slot;
  const char* name;
  JSNative fn;      // an operation, or an attribute's getter
  JSNative setter;  // (an attribute's)
  uint16_t nargs;
  bool attribute;
};
static const NodeMember kNodeMembers[] = {
    {SLOT_NODE, "normalize", Node_normalize, nullptr, 0, false},
    {SLOT_NODE, "nodeValue", Node_nodeValue, Node_set_nodeValue, 0, true},
    {SLOT_NODE, "isSameNode", Node_isSameNode, nullptr, 1, false},
    {SLOT_NODE, "isEqualNode", Node_isEqualNode, nullptr, 1, false},
    {SLOT_NODE, "compareDocumentPosition", Node_compareDocumentPosition, nullptr, 1, false},
    {SLOT_NODE, "lookupPrefix", Node_lookupPrefix, nullptr, 1, false},
    {SLOT_NODE, "lookupNamespaceURI", Node_lookupNamespaceURI, nullptr, 1, false},
    {SLOT_NODE, "isDefaultNamespace", Node_isDefaultNamespace, nullptr, 1, false},
    {SLOT_ELEMENT, "remove", ChildNode_remove, nullptr, 0, false},
    {SLOT_CHARACTER_DATA, "remove", ChildNode_remove, nullptr, 0, false},
    {SLOT_DOCUMENT_TYPE, "remove", ChildNode_remove, nullptr, 0, false},
    {SLOT_CHARACTER_DATA, "substringData", CharacterData_substringData, nullptr, 2, false},
    {SLOT_CHARACTER_DATA, "appendData", CharacterData_appendData, nullptr, 1, false},
    {SLOT_CHARACTER_DATA, "insertData", CharacterData_insertData, nullptr, 2, false},
    {SLOT_CHARACTER_DATA, "deleteData", CharacterData_deleteData, nullptr, 2, false},
    {SLOT_CHARACTER_DATA, "replaceData", CharacterData_replaceData, nullptr, 3, false},
    {SLOT_TEXT, "splitText", Text_splitText, nullptr, 1, false},
    {SLOT_TEXT, "wholeText", Text_wholeText, nullptr, 0, true},
    {SLOT_DOCUMENT_FRAGMENT, "getElementById", DocumentFragment_getElementById, nullptr, 1, false},
};

// __mrtNodeMember(interface, name): puts member `name` of node interface `interface` on this window's
// prototype, as the JS glue put its own there (an operation writable, enumerable and configurable; an
// attribute an enumerable, configurable accessor), and returns its functions as an array, which
// prelude.js records as native members.
static bool Global_mrtNodeMember(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  std::string iface, name;
  if (!ArgUTF8(cx, args.get(0), iface) || !ArgUTF8(cx, args.get(1), name)) return false;
  JS::RootedObject global(cx, JS::CurrentGlobalOrNull(cx));
  for (const NodeMember& m : kNodeMembers) {
    int parent;
    if (name != m.name || iface != SlotInterface(m.slot, &parent)) continue;
    JS::RootedObject proto(cx, &JS::GetReservedSlot(global, m.slot).toObject());
    JS::RootedObject arr(cx, JS::NewArrayObject(cx, 0));
    if (!arr) return false;
    if (!m.attribute) {
      // (Node's own check their count themselves, after `this`: NodeArgCount)
      JS::RootedObject fun(cx, NewTrampoline(cx, m.fn, m.nargs, m.name, m.slot, m.slot == SLOT_NODE ? 0 : m.nargs));
      if (!fun || !JS_DefineProperty(cx, proto, m.name, fun, JSPROP_ENUMERATE) || !JS_SetElement(cx, arr, 0, fun)) return false;
    } else {
      std::string label = std::string("get ") + m.name;
      JS::RootedObject getter(cx, NewTrampoline(cx, m.fn, 0, label.c_str(), m.slot, 0)), setter(cx);
      if (!getter || !JS_SetElement(cx, arr, 0, getter)) return false;
      if (m.setter) {
        label[0] = 's';
        if (!(setter = NewTrampoline(cx, m.setter, 1, label.c_str(), m.slot, 0)) || !JS_SetElement(cx, arr, 1, setter)) return false;
      }
      if (!JS_DefineProperty(cx, proto, m.name, getter, setter, JSPROP_ENUMERATE)) return false;
    }
    args.rval().setObject(*arr);
    return true;
  }
  return ThrowTypeError(cx, "__mrtNodeMember: no member %s.%s", iface.c_str(), name.c_str());
}
