| Scope | Area | Files | Harness OK | Subtests passed | Firefox 160 passes | Failing where Gecko's metadata passes | Failing where Firefox 160 passes |
|---|---|---:|---:|---:|---:|---:|---:|
| dom | `/dom/*` | 11 | 11 | 2367/2453 | 2453 | 86 | 86 |
| dom | `/dom/abort` | 10 | 10 | 72/72 | 72 | 0 | 0 |
| dom | `/dom/collections` | 10 | 10 | 52/53 | 53 | 1 | 1 |
| dom | `/dom/events` | 129 | 120 | 623/720 | 694 | 78 | 78 |
| dom | `/dom/lists` | 5 | 5 | 188/188 | 187 | 0 | 0 |
| dom | `/dom/nodes` | 302 | 296 | 14141/14860 | 14828 | 719 | 718 |
| dom | `/dom/ranges` | 38 | 38 | 44356/44356 | 44354 | 0 | 0 |
| dom | `/dom/traversal` | 17 | 17 | 1602/1602 | 1597 | 0 | 0 |
| equivalent | `/dom/events` | 2 | 0 | 0/2 | 2 | 2 | 2 |
| other-standard | `/dom/*` | 1 | 0 | 0/0 | 0 | 0 | 0 |
| other-standard | `/dom/events` | 68 | 57 | 93/143 | 117 | 26 | 26 |
| other-standard | `/dom/nodes` | 15 | 14 | 2/34 | 29 | 27 | 27 |
| other-standard | `/webidl/ecmascript-binding` | 2 | 0 | 0/0 | 0 | 0 | 0 |
| tentative | `/dom/events` | 3 | 3 | 8/11 | 9 | 1 | 1 |
| tentative | `/dom/observable` | 52 | 52 | 2/525 | 2 | 0 | 0 |
| tentative | `/dom/ranges` | 18 | 18 | 0/179 | 0 | 0 | 0 |
| webidl | `/webidl/*` | 3 | 3 | 339/351 | 350 | 11 | 11 |
| webidl | `/webidl/ecmascript-binding` | 57 | 55 | 419/460 | 454 | 39 | 39 |

| Standard section | Files | Harness OK | Subtests passed | Prerequisites |
|---|---:|---:|---:|---|
| Infrastructure: trees, ordered sets, name validation (`dom#trees, #ordered-sets, #namespaces`) | 14 | 14 | 1445/1445 |  |
| Events: Event, CustomEvent, EventTarget, dispatch, legacy window.event (`dom#events`) | 131 | 122 | 627/724 | css-animations, document-domain, html-activation, real-clock, testdriver |
| AbortController, AbortSignal (`dom#aborting-ongoing-activities`) | 10 | 10 | 72/72 |  |
| Node tree: mutation algorithms, ParentNode/ChildNode/NonDocumentTypeChildNode/Slottable mixins, moveBefore, collections (`dom#node-trees`) | 105 | 100 | 4519/4567 | cross-origin, css-animations, selectors |
| Mutation observers (`dom#mutation-observers`) | 11 | 11 | 137/137 |  |
| Node: properties, normalize, cloneNode, isEqualNode, compareDocumentPosition, contains, namespace lookups (`dom#interface-node`) | 36 | 36 | 4468/4469 | xml-documents |
| Document, XMLDocument, DOMImplementation, createX factories, adopt/import (`dom#interface-document`) | 82 | 81 | 1988/2650 | xml-documents |
| DocumentType, DocumentFragment (`dom#interface-documenttype, #interface-documentfragment`) | 6 | 6 | 14/14 | xml-documents |
| ShadowRoot, slots, assignment, slotchange (`dom#interface-shadowroot, #shadow-tree-slots`) | 10 | 10 | 12/14 | css-animations |
| Element, NamedNodeMap, Attr, attributes, classList, closest/matches, insertAdjacent* (`dom#interface-element, #interface-namednodemap, #interface-attr`) | 60 | 60 | 2994/2996 | selectors, xml-documents |
| CharacterData and its subclasses (`dom#interface-characterdata, #interface-text, #interface-cdatasection, #interface-processinginstruction, #interface-comment`) | 18 | 18 | 194/201 | xml-documents |
| AbstractRange, StaticRange, Range and live range updates (`dom#ranges`) | 38 | 38 | 44356/44356 |  |
| NodeIterator, TreeWalker, NodeFilter (`dom#traversal`) | 17 | 17 | 1602/1602 |  |
| DOMTokenList (`dom#sets`) | 5 | 5 | 188/188 |  |
| XPathResult, XPathExpression, XPathEvaluator (B129) (`dom#xpath`) | 3 | 3 | 90/91 |  |
| XSLTProcessor (`dom#xslt`) | 0 | 0 | 0/0 |  |
| Historical removals, exposed interface objects, IDL (idlharness) (`dom#historical, #interface-objects`) | 7 | 7 | 2359/2444 |  |
| Web IDL JavaScript binding (`webidl#js-interfaces, #js-platform-objects, #js-legacy-platform-objects, #js-exceptions, #js-type-mapping, #js-extended-attributes, #js-overloads`) | 60 | 58 | 758/811 |  |

unmapped acceptance files: 0 []

acceptance set (dom+webidl): files 582, harness OK 565, subtests 64159/65115 (Firefox 160 passes 65042; 933 fail here and pass there); outside: 161 files
