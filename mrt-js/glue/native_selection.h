// Selection in C++ (A27 native bindings stage 7, task 5bd41, checkpoint 7e; NATIVE-DOM-BINDINGS.md
// "Stage 7"). Included once, by native_nodes.h, after native_ranges.h, whose live ranges it gives;
// not a header of its own.
//
// The document's Selection (Gecko's Selection.webidl) as bridge.js's class had it: the bridge
// tab's, as the owner's input left it (realsite --interactive: each event brings the tab's type,
// text, anchor and focus, which bridge.js puts with _set); with no input, nothing selected ("None").
// Its range is a live Range from the anchor to the focus, made when asked for; toString() is the
// tab's text. What the page does to it stays here: the tab's selection does not follow (GAPS B152).
// The state is the object's reserved slots (the JS kept it in own properties `_s` and `_range`).
// The members keep the class's behavior exactly: _set stores what it is given, the others call
// this._set, this.collapse and this.removeAllRanges as the class's methods did, and none checks its
// argument count. `_set` stays on the prototype, where the key-order fixture pins it (stage 8
// decides).

enum SelectionSlot { SEL_TYPE, SEL_TEXT, SEL_ANCHOR, SEL_ANCHOR_OFFSET, SEL_FOCUS, SEL_FOCUS_OFFSET, SEL_RANGE, SEL_SLOTS };
static const JSClass kSelectionClass = {"Selection", JSCLASS_HAS_RESERVED_SLOTS(SEL_SLOTS)};
static bool Selection_implements(JSContext* cx, JS::HandleObject obj, bool* yes) {
  *yes = JS::GetClass(obj) == &kSelectionClass;
  return true;
}

// Whether value `v` is the string `s` (the class's === against a string literal)
static bool ValueIsString(JSContext* cx, JS::HandleValue v, const char* s, bool* yes) {
  *yes = false;
  if (!v.isString()) return true;
  return JS_StringEqualsAscii(cx, v.toString(), s, yes);
}
// ToObject of `v` for reading `property` of it, with the engine's message for `what.property` on
// null or undefined (the class read them as plain property accesses)
static JSObject* ObjectFor(JSContext* cx, JS::HandleValue v, const char* what, const char* property) {
  if (v.isNullOrUndefined()) {
    ThrowTypeError(cx, "can't access property \"%s\", %s is %s", property, what, v.isNull() ? "null" : "undefined");
    return nullptr;
  }
  return JS::ToObject(cx, v);
}
// The class's Number(v) | 0
static bool NumberOr0(JSContext* cx, JS::HandleValue v, JS::MutableHandleValue rval) {
  double d;
  if (!JS::ToNumber(cx, v, &d)) return false;
  rval.setInt32(JS::ToInt32(d));
  return true;
}

#define SELECTION_MEMBER                             \
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);  \
  JSAutoRealm ar(cx, &args.callee());                \
  JS::RootedObject sel(cx, RangeThis(args))

template <int Slot>
static bool Selection_slot(JSContext* cx, unsigned argc, JS::Value* vp) {
  SELECTION_MEMBER;
  args.rval().set(JS::GetReservedSlot(sel, Slot));
  return JS_WrapValue(cx, args.rval());
}
NATIVE(Selection_isCollapsed) {
  SELECTION_MEMBER;
  JS::RootedValue type(cx, JS::GetReservedSlot(sel, SEL_TYPE));
  bool range;
  if (!ValueIsString(cx, type, "Range", &range)) return false;
  args.rval().setBoolean(!range);
  return true;
}
NATIVE(Selection_rangeCount) {
  SELECTION_MEMBER;
  JS::RootedValue type(cx, JS::GetReservedSlot(sel, SEL_TYPE));
  bool none;
  if (!ValueIsString(cx, type, "None", &none)) return false;
  args.rval().setInt32(none ? 0 : 1);
  return true;
}
NATIVE(Selection_direction) {
  SELECTION_MEMBER;
  JS::RootedValue type(cx, JS::GetReservedSlot(sel, SEL_TYPE));
  bool range;
  if (!ValueIsString(cx, type, "Range", &range)) return false;
  return NewString(cx, range ? "forward" : "none", range ? 7 : 4, args.rval());
}
// getRangeAt(index): the live range from the anchor to the focus, the same one until the selection
// changes
NATIVE(Selection_getRangeAt) {
  SELECTION_MEMBER;
  double index;
  if (!JS::ToNumber(cx, args.get(0), &index)) return false;
  JS::RootedValue type(cx, JS::GetReservedSlot(sel, SEL_TYPE));
  bool none;
  if (!ValueIsString(cx, type, "None", &none)) return false;
  if (index != 0 || none) return ThrowNamedDOMException(cx, "IndexSizeError", "The index is not in the allowed range.");
  JS::RootedValue range(cx, JS::GetReservedSlot(sel, SEL_RANGE));
  if (range.isNullOrUndefined()) {
    JS::RootedValue anchor(cx, JS::GetReservedSlot(sel, SEL_ANCHOR)), focus(cx, JS::GetReservedSlot(sel, SEL_FOCUS));
    JS::RootedValue anchorOffset(cx, JS::GetReservedSlot(sel, SEL_ANCHOR_OFFSET)), focusOffset(cx, JS::GetReservedSlot(sel, SEL_FOCUS_OFFSET));
    JS::RootedObject global(cx, JS::GetNonCCWObjectGlobal(sel));
    if (!RangeBetween(cx, global, anchor, anchorOffset, focus, focusOffset, &range)) return false;
    JS::SetReservedSlot(sel, SEL_RANGE, range);
  }
  args.rval().set(range);
  return JS_WrapValue(cx, args.rval());
}
// _set(type, anchor, anchorOffset, focus, focusOffset, text): bridge.js's, as the tab's input left the
// selection (and the members below): stored as given
NATIVE(Selection__set) {
  SELECTION_MEMBER;
  static const int kSlots[] = {SEL_TYPE, SEL_ANCHOR, SEL_ANCHOR_OFFSET, SEL_FOCUS, SEL_FOCUS_OFFSET, SEL_TEXT};
  for (unsigned i = 0; i < 6; i++) {
    JS::RootedValue v(cx, args.get(i));
    JS::SetReservedSlot(sel, kSlots[i], v);
  }
  JS::SetReservedSlot(sel, SEL_RANGE, JS::NullValue());
  args.rval().setUndefined();
  return true;
}
// this[name](...argv), as the class's methods called each other
static bool CallOwnMethod(JSContext* cx, const JS::CallArgs& args, const char* name, const JS::HandleValueArray& argv) {
  JS::RootedObject self(cx, &args.thisv().toObject());
  JS::RootedValue rval(cx);
  if (!JS_CallFunctionName(cx, self, name, argv, &rval)) return false;
  args.rval().setUndefined();
  return true;
}
static bool CallSet(JSContext* cx, const JS::CallArgs& args, const char* type, JS::HandleValue anchor, JS::HandleValue anchorOffset,
                    JS::HandleValue focus, JS::HandleValue focusOffset, JS::HandleValue text) {
  JS::RootedValueArray<6> argv(cx);
  if (!NewString(cx, type, strlen(type), argv[0])) return false;
  argv[1].set(anchor);
  argv[2].set(anchorOffset);
  argv[3].set(focus);
  argv[4].set(focusOffset);
  argv[5].set(text);
  return CallOwnMethod(cx, args, "_set", argv);
}
NATIVE(Selection_addRange) {
  SELECTION_MEMBER;
  JS::RootedValue type(cx, JS::GetReservedSlot(sel, SEL_TYPE));
  bool none;
  if (!ValueIsString(cx, type, "None", &none)) return false;
  args.rval().setUndefined();
  if (!none) return true;
  JS::RootedObject r(cx, ObjectFor(cx, args.get(0), "r", "collapsed"));
  if (!r) return false;
  JS::RootedValue collapsed(cx), sc(cx), so(cx), ec(cx), eo(cx), empty(cx, JS_GetEmptyStringValue(cx));
  if (!JS_GetProperty(cx, r, "collapsed", &collapsed) || !JS_GetProperty(cx, r, "startContainer", &sc) ||
      !JS_GetProperty(cx, r, "startOffset", &so) || !JS_GetProperty(cx, r, "endContainer", &ec) || !JS_GetProperty(cx, r, "endOffset", &eo) ||
      !CallSet(cx, args, JS::ToBoolean(collapsed) ? "Caret" : "Range", sc, so, ec, eo, empty)) {
    return false;
  }
  JS::RootedValue range(cx, args.get(0));
  JS::SetReservedSlot(sel, SEL_RANGE, range);
  args.rval().setUndefined();
  return true;
}
// removeRange(), removeAllRanges(): nothing selected
NATIVE(Selection_removeAll) {
  SELECTION_MEMBER;
  JS::RootedValue null(cx, JS::NullValue()), zero(cx, JS::Int32Value(0)), empty(cx, JS_GetEmptyStringValue(cx));
  return CallSet(cx, args, "None", null, zero, null, zero, empty);
}
NATIVE(Selection_empty) {
  SELECTION_MEMBER;
  return CallOwnMethod(cx, args, "removeAllRanges", JS::HandleValueArray::empty());
}
// collapse(node, offset = 0)
NATIVE(Selection_collapse) {
  SELECTION_MEMBER;
  if (args.get(0).isNull()) return CallOwnMethod(cx, args, "removeAllRanges", JS::HandleValueArray::empty());
  JS::RootedValue offset(cx, args.get(1).isUndefined() ? JS::Int32Value(0) : args[1]), o1(cx), o2(cx);
  JS::RootedValue node(cx, args.get(0)), empty(cx, JS_GetEmptyStringValue(cx));
  return NumberOr0(cx, offset, &o1) && NumberOr0(cx, offset, &o2) && CallSet(cx, args, "Caret", node, o1, node, o2, empty);
}
// setPosition(node, offset = 0): this.collapse(node, offset)
NATIVE(Selection_setPosition) {
  SELECTION_MEMBER;
  JS::RootedValueArray<2> argv(cx);
  argv[0].set(args.get(0));
  argv[1].set(args.get(1).isUndefined() ? JS::Int32Value(0) : args[1]);
  return CallOwnMethod(cx, args, "collapse", argv);
}
// collapseToStart(), collapseToEnd(): this.collapse at the anchor or the focus
template <bool Start>
static bool Selection_collapseTo(JSContext* cx, unsigned argc, JS::Value* vp) {
  SELECTION_MEMBER;
  JS::RootedValue type(cx, JS::GetReservedSlot(sel, SEL_TYPE));
  bool none;
  if (!ValueIsString(cx, type, "None", &none)) return false;
  args.rval().setUndefined();
  if (none) return true;
  JS::RootedValueArray<2> argv(cx);
  argv[0].set(JS::GetReservedSlot(sel, Start ? SEL_ANCHOR : SEL_FOCUS));
  argv[1].set(JS::GetReservedSlot(sel, Start ? SEL_ANCHOR_OFFSET : SEL_FOCUS_OFFSET));
  if (!JS_WrapValue(cx, argv[0])) return false;
  return CallOwnMethod(cx, args, "collapse", argv);
}
// extend(node, offset = 0)
NATIVE(Selection_extend) {
  SELECTION_MEMBER;
  JS::RootedValue type(cx, JS::GetReservedSlot(sel, SEL_TYPE));
  bool none;
  if (!ValueIsString(cx, type, "None", &none)) return false;
  args.rval().setUndefined();
  if (none) return true;
  JS::RootedValue anchor(cx, JS::GetReservedSlot(sel, SEL_ANCHOR)), anchorOffset(cx, JS::GetReservedSlot(sel, SEL_ANCHOR_OFFSET));
  JS::RootedValue offset(cx, args.get(1).isUndefined() ? JS::Int32Value(0) : args[1]), o(cx), node(cx, args.get(0));
  JS::RootedValue empty(cx, JS_GetEmptyStringValue(cx));
  return JS_WrapValue(cx, &anchor) && NumberOr0(cx, offset, &o) && CallSet(cx, args, "Range", anchor, anchorOffset, node, o, empty);
}
NATIVE(Selection_setBaseAndExtent) {
  SELECTION_MEMBER;
  bool sameNode, sameOffset;
  if (!JS::StrictlyEqual(cx, args.get(0), args.get(2), &sameNode) || !JS::StrictlyEqual(cx, args.get(1), args.get(3), &sameOffset)) return false;
  JS::RootedValue a(cx, args.get(0)), f(cx, args.get(2)), ao(cx), fo(cx), empty(cx, JS_GetEmptyStringValue(cx));
  JS::RootedValue aoIn(cx, args.get(1)), foIn(cx, args.get(3));
  return NumberOr0(cx, aoIn, &ao) && NumberOr0(cx, foIn, &fo) && CallSet(cx, args, sameNode && sameOffset ? "Caret" : "Range", a, ao, f, fo, empty);
}
// selectAllChildren(node): this._set("Range", node, 0, node, node.childNodes.length, node.textContent)
NATIVE(Selection_selectAllChildren) {
  SELECTION_MEMBER;
  JS::RootedValue node(cx, args.get(0)), childNodes(cx), length(cx), text(cx), zero(cx, JS::Int32Value(0));
  JS::RootedObject obj(cx, ObjectFor(cx, node, "node", "childNodes"));
  if (!obj || !JS_GetProperty(cx, obj, "childNodes", &childNodes)) return false;
  JS::RootedObject list(cx, ObjectFor(cx, childNodes, "node.childNodes", "length"));
  if (!list || !JS_GetProperty(cx, list, "length", &length) || !JS_GetProperty(cx, obj, "textContent", &text)) return false;
  return CallSet(cx, args, "Range", node, zero, node, length, text);
}
NATIVE(Selection_false) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  args.rval().setBoolean(false);
  return true;
}
NATIVE(Selection_nothing) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  args.rval().setUndefined();
  return true;
}

// The prototype's members after its constructor, in the class's order (the key-order fixture's);
// the class's methods checked no argument count.
static bool DefineSelectionMembers(JSContext* cx, JS::HandleObject proto, int i) {
  int slot = kNativeSlotBase + i;
  struct Getter {
    const char* name;
    const char* label;
    JSNative get;
  };
  static const Getter kGetters[] = {{"type", "get type", Selection_slot<SEL_TYPE>},
                                    {"anchorNode", "get anchorNode", Selection_slot<SEL_ANCHOR>},
                                    {"anchorOffset", "get anchorOffset", Selection_slot<SEL_ANCHOR_OFFSET>},
                                    {"focusNode", "get focusNode", Selection_slot<SEL_FOCUS>},
                                    {"focusOffset", "get focusOffset", Selection_slot<SEL_FOCUS_OFFSET>},
                                    {"isCollapsed", "get isCollapsed", Selection_isCollapsed},
                                    {"rangeCount", "get rangeCount", Selection_rangeCount},
                                    {"direction", "get direction", Selection_direction}};
  JS::RootedObject f(cx);
  for (const Getter& g : kGetters) {
    if (!(f = NewTrampoline(cx, g.get, 0, g.label, slot, 0)) || !JS_DefineProperty(cx, proto, g.name, f, nullptr, 0)) return false;
  }
  struct Fn {
    const char* name;
    JSNative fn;
    unsigned nargs;
  };
  static const Fn kFns[] = {{"getRangeAt", Selection_getRangeAt, 1},
                            {"_set", Selection__set, 6},
                            {"addRange", Selection_addRange, 1},
                            {"removeRange", Selection_removeAll, 0},
                            {"removeAllRanges", Selection_removeAll, 0},
                            {"empty", Selection_empty, 0},
                            {"collapse", Selection_collapse, 1},
                            {"setPosition", Selection_setPosition, 1},
                            {"collapseToStart", Selection_collapseTo<true>, 0},
                            {"collapseToEnd", Selection_collapseTo<false>, 0},
                            {"extend", Selection_extend, 1},
                            {"setBaseAndExtent", Selection_setBaseAndExtent, 4},
                            {"selectAllChildren", Selection_selectAllChildren, 1},
                            {"containsNode", Selection_false, 0},
                            {"deleteFromDocument", Selection_nothing, 0},
                            {"modify", Selection_nothing, 0},
                            {"toString", Selection_slot<SEL_TEXT>, 0}};
  for (const Fn& fn : kFns) {
    // (_set not enumerable: the JS glue's shaping left its own `_` members as the class made them)
    unsigned attrs = fn.name[0] == '_' ? 0 : JSPROP_ENUMERATE;
    if (!(f = NewTrampoline(cx, fn.fn, fn.nargs, fn.name, slot, 0)) || !JS_DefineProperty(cx, proto, fn.name, f, attrs)) return false;
  }
  return true;
}

// __mrtNewSelection(): the window's Selection, nothing selected (taken by bridge.js and deleted)
static bool Global_mrtNewSelection(JSContext* cx, unsigned argc, JS::Value* vp) {
  JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
  JS::RootedObject global(cx, JS::CurrentGlobalOrNull(cx)), proto(cx), ctor(cx);
  if (!EnsureInterface(cx, global, IFACE_SELECTION, &proto, &ctor)) return false;
  JS::RootedObject sel(cx, JS_NewObjectWithGivenProto(cx, &kSelectionClass, proto));
  if (!sel) return false;
  JS::RootedValue none(cx);
  if (!NewString(cx, "None", 4, &none)) return false;
  JS::SetReservedSlot(sel, SEL_TYPE, none);
  JS::SetReservedSlot(sel, SEL_TEXT, JS_GetEmptyStringValue(cx));
  JS::SetReservedSlot(sel, SEL_ANCHOR, JS::NullValue());
  JS::SetReservedSlot(sel, SEL_ANCHOR_OFFSET, JS::Int32Value(0));
  JS::SetReservedSlot(sel, SEL_FOCUS, JS::NullValue());
  JS::SetReservedSlot(sel, SEL_FOCUS_OFFSET, JS::Int32Value(0));
  JS::SetReservedSlot(sel, SEL_RANGE, JS::NullValue());
  args.rval().setObject(*sel);
  return true;
}
