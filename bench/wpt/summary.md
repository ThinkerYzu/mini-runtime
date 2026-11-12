| Scope | Area | Files | Harness OK | Subtests passed | Firefox 160 passes | Failing where Gecko's metadata passes | Failing where Firefox 160 passes |
|---|---|---:|---:|---:|---:|---:|---:|
| dom | `/dom/*` | 11 | 11 | 2501/2501 | 2501 | 0 | 0 |
| dom | `/dom/abort` | 10 | 10 | 72/72 | 72 | 0 | 0 |
| dom | `/dom/collections` | 10 | 10 | 53/53 | 53 | 0 | 0 |
| dom | `/dom/events` | 129 | 129 | 671/721 | 695 | 39 | 39 |
| dom | `/dom/lists` | 5 | 5 | 188/188 | 187 | 0 | 0 |
| dom | `/dom/nodes` | 302 | 302 | 14841/14860 | 14828 | 19 | 19 |
| dom | `/dom/ranges` | 38 | 38 | 44356/44356 | 44354 | 0 | 0 |
| dom | `/dom/traversal` | 17 | 17 | 1602/1602 | 1597 | 0 | 0 |
| equivalent | `/dom/events` | 2 | 0 | 0/2 | 2 | 2 | 2 |
| other-standard | `/dom/*` | 1 | 0 | 0/0 | 0 | 0 | 0 |
| other-standard | `/dom/events` | 68 | 57 | 95/141 | 115 | 22 | 22 |
| other-standard | `/dom/nodes` | 15 | 14 | 2/34 | 29 | 27 | 27 |
| other-standard | `/webidl/ecmascript-binding` | 2 | 0 | 0/0 | 0 | 0 | 0 |
| tentative | `/dom/events` | 3 | 3 | 8/11 | 9 | 1 | 1 |
| tentative | `/dom/observable` | 52 | 52 | 2/525 | 2 | 0 | 0 |
| tentative | `/dom/ranges` | 18 | 18 | 0/179 | 0 | 0 | 0 |
| webidl | `/webidl/*` | 3 | 3 | 350/350 | 349 | 0 | 0 |
| webidl | `/webidl/ecmascript-binding` | 57 | 56 | 461/461 | 456 | 0 | 0 |

| Standard section | Files | Harness OK | Subtests passed | Prerequisites |
|---|---:|---:|---:|---|
| Infrastructure: trees, ordered sets, name validation (`dom#trees, #ordered-sets, #namespaces`) | 14 | 14 | 1445/1445 |  |
| Events: Event, CustomEvent, EventTarget, dispatch, legacy window.event (`dom#events`) | 131 | 131 | 675/725 | cross-origin, css-animations, html-activation, testdriver |
| AbortController, AbortSignal (`dom#aborting-ongoing-activities`) | 10 | 10 | 72/72 |  |
| Node tree: mutation algorithms, ParentNode/ChildNode/NonDocumentTypeChildNode/Slottable mixins, moveBefore, collections (`dom#node-trees`) | 105 | 105 | 4567/4567 | cross-origin, css-animations, selectors |
| Mutation observers (`dom#mutation-observers`) | 11 | 11 | 137/137 |  |
| Node: properties, normalize, cloneNode, isEqualNode, compareDocumentPosition, contains, namespace lookups (`dom#interface-node`) | 36 | 36 | 4468/4469 | document-write, xml-documents |
| Document, XMLDocument, DOMImplementation, createX factories, adopt/import (`dom#interface-document`) | 82 | 82 | 2632/2650 | xml-documents |
| DocumentType, DocumentFragment (`dom#interface-documenttype, #interface-documentfragment`) | 6 | 6 | 14/14 | xml-documents |
| ShadowRoot, slots, assignment, slotchange (`dom#interface-shadowroot, #shadow-tree-slots`) | 10 | 10 | 13/14 | css-animations, document-write |
| Element, NamedNodeMap, Attr, attributes, classList, closest/matches, insertAdjacent* (`dom#interface-element, #interface-namednodemap, #interface-attr`) | 60 | 60 | 2996/2996 | selectors, xml-documents |
| CharacterData and its subclasses (`dom#interface-characterdata, #interface-text, #interface-cdatasection, #interface-processinginstruction, #interface-comment`) | 18 | 18 | 201/201 | xml-documents |
| AbstractRange, StaticRange, Range and live range updates (`dom#ranges`) | 38 | 38 | 44356/44356 |  |
| NodeIterator, TreeWalker, NodeFilter (`dom#traversal`) | 17 | 17 | 1602/1602 |  |
| DOMTokenList (`dom#sets`) | 5 | 5 | 188/188 |  |
| XPathResult, XPathExpression, XPathEvaluator (B129) (`dom#xpath`) | 3 | 3 | 91/91 |  |
| XSLTProcessor (`dom#xslt`) | 0 | 0 | 0/0 |  |
| Historical removals, exposed interface objects, IDL (idlharness) (`dom#historical, #interface-objects`) | 7 | 7 | 2492/2492 |  |
| Web IDL JavaScript binding (`webidl#js-interfaces, #js-platform-objects, #js-legacy-platform-objects, #js-exceptions, #js-type-mapping, #js-extended-attributes, #js-overloads`) | 60 | 59 | 811/811 |  |

unmapped acceptance files: 0 []

acceptance set (dom+webidl): files 582, harness OK 581, subtests 65095/65164 (Firefox 160 passes 65092; 58 fail here and pass there); outside: 161 files
