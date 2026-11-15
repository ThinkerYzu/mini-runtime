# Native core DOM bindings: ledger and baselines (A27 stage 1)

The starting point of the conversion of the core DOM bindings from JS to C++ (project docs:
NATIVE-DOM-BINDINGS.md; tracker task `acbdb`, parent A27 `4c904`). Every later stage (`8cf71` to
`52a65`) checks itself against what is here and updates the ledger with what it moved.

Everything here is public: the fixture pages, the tools, the generated ledger and derived numbers.
The Docs and Gmail recordings, their URLs and the runs' own logs stay local.

## What is here

| File | What it is |
|---|---|
| `pages/f0.html`, `f1.html`, `f4.html`, `f13.html` | 0, 1, 4 and 13 blank same-origin frames: the per-window cost |
| `pages/use7.html` | 7 frames, each using one group of interfaces once in its own realm (none, DOM building, events and abort, collections, ranges and traversal, style, HTML forms and reflection) |
| `pages/cycles.html` | five rounds of 13 frames made, used, removed: retention after frame removal |
| `pages/xorigin-stress.html`, `xorigin-stress-child.html` | stage 9 (`52a65`): frames of another origin of the site (`document.domain` relaxed, each its own compartment) made, used and removed under allocation churn; serve this directory on two ports and open `xorigin-stress.html?other=<port>&r=16`; it logs `STRESS done rounds=16 made=16000 bad=0` |
| `pages/probe-shapes.html`, `probe-worker.js`, `probe.js` | the binding probe: every member of a window, a frame window and a dedicated worker, with what implements it |
| `ledger.py` | builds the ledger from the probe's console log and a bare frame's coverage; exits 1 if any member has no destination |
| `run_memory.py` | the memory samples (local fixtures, Docs/Gmail replays) |
| `compare_wpt.py` | two WPT result files compared subtest by subtest; exits 1 on a loss |
| `check_keys.py` | two key-order dumps compared; exits 1 on a difference |
| `ledger/ledger.json`, `ledger/LEDGER.md` | the migration ledger (machine-readable; readable summary) |
| `ledger/key-order.json` | the key-order fixture: global keys before and after everything is made, and every interface's and object's own keys in order. Changed on purpose three times: stage 6a (`bd9f6`) dropped `CSSStyleDeclaration#2`, the second, JS-made CSSStyleDeclaration that CSSStyleProperties' interface object inherited from (GAPS B344, fixed); stage 8a (`c395e`) dropped 26 internal `__mrt…` natives from the window's and a frame window's global (unused since stages 4 to 7, kept only for this fixture) and `__mrtShared` from a frame window's (GAPS B345); stage 8k gave XMLSerializer, DOMParser and ValidityState their `@@toStringTag` and put CSSStyleProperties' `length` before its `name`, as Firefox has them; everything else is stage 1's |
| `ledger/functions.json` | every JS function a bare frame window instantiates: file, line, name, section, group, whether it ran |
| `baseline.json` | the pins and the baseline numbers (below) |
| `stage9.json` | stage 9 (`52a65`): the final runtime `84678bf` against the baseline binary `2c09638` in one session (5 local samples a page, 3 replays a site, alternating), with the WPT result; derived numbers only |
| `wpt-normal.json.gz`, `wpt-hibernate.json.gz` | full WPT `dom webidl` results on the baseline build, normal and hibernate/wake |

## The ledger

Each own property of each interface object, prototype, namespace and instance with own members gets:

- **impl**: what implements it now, from `__mrtBindingProbe` (a diagnostic native defined only with
  `MRT_BINDINGS_PROBE=1`): `native` (a C++ `MemberTrampoline` member, a spec-array native or an engine
  function), `guard+js` (a JS function behind a native receiver guard), `js`, `data`.
- **where**: for JS, the file and line of its source in the assembled `prelude.js` or `bridge.js`
  (generated files put in at their markers, as `lib.rs` does), the section and the group of the code.
- **dest**: `native-now`; `stage2` to `stage7` (the stage whose interfaces include it); or
  `piece:<group>`, JS that stays JS and is (or by stage 8 `c395e` becomes) a piece made on first use.
  A core member written in a service's section also gets `adapter`: the service it will call.

A stage that is done is in `DONE_STAGES`: an interface of it whose constructor and members are all
native is `native-now` with its data members (constants, `length`, `name`); one with JS left keeps its
stage. Stage 2 (`8cf71`, DOMException and QuotaExceededError) is done. A stage still in progress lists
the interfaces it has moved in `DONE_IFACES`, which count as done on the same terms (stage 3 `c925a`,
checkpoint 3a: AbortSignal and AbortController; 3b: Event, CustomEvent and the 30 other event interfaces; 3c moved listener storage, no interface of its own; stage 4 `13f40`, checkpoint 4a: Text, whose JS members were all moved with Node's and CharacterData's into `native_nodes.h`; 4b: CharacterData and DocumentType, whose ChildNode members moved with the insertion steps; 4c: DOMImplementation, a registry interface; 4d: XMLSerializer, a registry interface; 4e: DOMParser, a registry interface; stage 5 `e9dce`, checkpoint 5a: NodeList and HTMLCollection, registry interfaces whose iterable members are the engine's Array.prototype functions, which count as native: `is_engine` in ledger.py; 5b HTMLFormControlsCollection, RadioNodeList, HTMLOptionsCollection, DOMStringMap; 5c HTMLAllCollection; 5d DOMTokenList; 5e Attr and NamedNodeMap; stage 6 `bd9f6`, checkpoint 6a: CSSStyleDeclaration and CSSStyleProperties, registry interfaces whose 1,159 property accessors are native functions over the generated `glue/css_properties.h`; 6b: the node interfaces' event handler IDL attributes, native accessors over prelude.js's handler table (`MEMBER_DEST` members, no interface of their own); 6c: the simple reflected attributes (strings, nullable strings, URLs, booleans, enumerated, the integer kinds, ARIAMixin's strings and role) as native accessors over specs bridge.js gives where it defined them, interned in C++ (`reflect_specs` in `native_bindings`); 6d: the token-list attributes as a native kind, and the HTML members with JS state or JS services (the rest of the reflection section, innerText/outerText, HTMLHyperlinkElementUtils, the tables) as native stand-ins over bridge.js pieces made on first use (`__mrt.pieceMember`); 6e: ValidityState a registry interface, and the forms, images, media, canvas, frame and editing members as native stand-ins over their pieces; 6f: the legacy factory functions Image, Audio and Option native; stage 7 `5bd41`, checkpoint 7a: AbstractRange, StaticRange and Range, registry interfaces whose live ranges own their records in the C++ boundary table, and Document.createRange; 7b: NodeFilter (a callback interface object, `NI_CALLBACK_INTERFACE`), TreeWalker and NodeIterator, whose iterators own their records in the same table, and Document.createNodeIterator and createTreeWalker; 7c: XPathResult, XPathExpression and XPathEvaluator with Document's XPathEvaluatorMixin, over Gecko's engine as before; 7d: XSLTProcessor, whose engine's host callbacks stay JS as the piece `xslt-host`; 7e: Selection; stage 7 is done (`DONE_STAGES`): the ten names of the old traversal piece are one native lazy name group, put as data properties together when one is named or made). Stage 6 is done (`DONE_STAGES`): HTMLCanvasElement.getContext keeps bridge.js's realm-forwarding wrapper over its native stand-in (`MEMBER_DEST`: stage 8). Stage 5 is done (`DONE_STAGES`); DOMStringList, IndexedDB's class, goes with the storage piece. Stage 4 is done (`DONE_STAGES`): the members of its interfaces whose JS belongs to code another stage or a service owns have that destination instead (`MEMBER_DEST` in ledger.py: the event handler attributes and HTML's members to stage 6, collections and Attr to stage 5, ranges and XPath to stage 7, CSSOM View, animations and the window's state to their pieces), with the service as their adapter.

The temporary adapters (JS a native member still calls until the stage owning the other side moves it, and natives kept only for the window's key order) are listed in `ADAPTERS` and written to the ledger's "Temporary adapters" section.

Interfaces go to stages by name (`IFACE_STAGE`), services by name (`IFACE_GROUP`), and an interface
whose JS is all in one service's code goes to that service (an `IDBVersionChangeEvent` stays with
IndexedDB). The window's own members follow the section that writes them. Sections and their parts
(`SECTIONS`, `SUBSECTIONS`) give each line of the two files a group; `CORE` lists the groups a stage
replaces. The tables are in `ledger.py`; a new section or interface with no rule fails the build of
the ledger.

The bare frame's functions come from SpiderMonkey's per-realm coverage: every function of the
eager stencils is listed, run or not, and each is a `JSFunction` and a lazy `BaseScript` in every
window. `LEDGER.md` sums them by section and part; `functions.json` lists each.

The per-window JS side tables (top-level `Map`/`Set`/`WeakMap`/`WeakSet`) are listed with their
owners. The C++ tables (wrapper cache, custom elements, mutation observers, live boundaries, frame
windows) and what save, restore and compaction do with them are DESIGN's "Page state outside the
arena"; `mrt_js_memory_detail` now reports their allocated sizes as `native_bindings`, with the registry's per-realm records (`realm_bindings` bytes and `realm_binding_records`, every thread's; one per window or worker global, freed with it) since stage 2, the AbortSignal states (`abort_signals` bytes and `abort_signal_records`) since stage 3a, the targets' listener lists (`listener_lists` bytes and `listener_list_records`) since 3c, and the native lists' states (`lists` bytes and `list_records`, every thread's) with the table that finds [SameObject] and getElementsBy* lists again (`list_table` bytes and `list_table_entries`) since 5a. Since stage 8b (`c395e`) the malloc group has `window_stencils`: the stencils of prelude.js, bridge.js and the pieces, compiled once for the page's frames and kept for the next one (1.25 MB with one frame or more); `realsite` drops them at the memory-pressure measurement (`uss_pressure_mb`), so a frame page's live and pressure numbers differ by about 1 MiB more than before.

## Lifetime stress

`pages/stress.html` (stage 8, `c395e`) uses every native binding table and drops what it made, round
after round: `?mode=page&r=N` in the page's own window, `?mode=frames&r=N` in frames it removes.
Run it as the probe is run (`ONLY=s EXTRA_SITES='{"s":"http://127.0.0.1:8931/pages/stress.html?mode=page&r=8"}'`)
for a few round counts and compare the report's `memory.js.native_bindings` records and `js_mb`.
On `f6cd511`: in page mode only the listener lists of detached elements (B10: nodes are never
freed, and a listener preserves its node's reflector) and the pending `AbortSignal.timeout` signals
grow, and with `&nl&skip=ce` (no listeners, timeouts or new custom element definitions) the records
and the JS heap are flat; in frames mode each removed frame keeps its window (A28), a constant
amount per frame; in docs mode (`?mode=docs`: detached documents, and a frame navigated each round) the
realm and window records stay flat (a navigated frame's old window is freed) and only the detached
documents' listener lists grow (B10).

## Regenerating

From the runtime checkout, with a build of `realsite` (the probe and the reporting fields need a
build after the baseline commit; the baseline numbers were taken with the baseline binary):

```sh
# a static server for the pages
(cd bench/native-bindings && python3 -m http.server 8931 --bind 127.0.0.1) &
# 1. the probe: three NBPROBE "done" records and NBPROBE-END in the console log
MRT_BINDINGS_PROBE=1 NO_FIREFOX=1 MISSING_LOG=0 ONLY=probe REALSITE_ARGS=--console MINI_DIR=/tmp/nb-probe \
  MINI_OUT=/tmp/nb-probe.json EXTRA_SITES='{"probe":"http://127.0.0.1:8931/pages/probe-shapes.html"}' \
  python3 -S bench/mini_realsites.py
# 2. a bare frame's coverage: the frame realm's file is the one without SF:driver
JS_CODE_COVERAGE_OUTPUT_DIR=/tmp/nb-lcov NO_FIREFOX=1 MISSING_LOG=0 ONLY=f1 MINI_DIR=/tmp/nb-lcov-run \
  MINI_OUT=/tmp/nb-lcov.json EXTRA_SITES='{"f1":"http://127.0.0.1:8931/pages/f1.html"}' python3 -S bench/mini_realsites.py
# 3. the ledger (to a new directory; compare key orders with the committed one)
python3 -S bench/native-bindings/ledger.py /tmp/nb-probe/probe.log "$(grep -L SF:driver /tmp/nb-lcov/*.info)" /tmp/nb-ledger
python3 -S bench/native-bindings/check_keys.py bench/native-bindings/ledger/key-order.json /tmp/nb-ledger/key-order.json
# 4. memory: three local samples per page, two replays per site (GDOC_URL: the recorded document)
python3 -S bench/native-bindings/run_memory.py /tmp/nb-local.json local
GDOC_URL=... python3 -S bench/native-bindings/run_memory.py /tmp/nb-replay.json replay
# 5. WPT, then by subtest against the baseline
WPT_JOBS=16 WPT_OUT=/tmp/wpt.json python3 -S bench/wpt_run.py dom webidl
WPT_JOBS=16 WPT_HIBERNATE=1 WPT_OUT=/tmp/wpt-h.json python3 -S bench/wpt_run.py dom webidl
python3 -S bench/native-bindings/compare_wpt.py bench/native-bindings/wpt-normal.json.gz /tmp/wpt.json
python3 -S bench/native-bindings/compare_wpt.py bench/native-bindings/wpt-hibernate.json.gz /tmp/wpt-h.json
```

Run one measurement at a time, and no Firefox harness beside them. The coverage run's memory is not
a measurement (coverage counters), nor is the probe run's (the probe compiles lazy functions). In a
coverage run the runtime leaves its memory reports empty: SpiderMonkey's `CollectRuntimeStats`
crashes there (a zone's script counts table), on any page.
