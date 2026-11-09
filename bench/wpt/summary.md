| Scope | Area | Files | Harness OK | Subtests passed | Failing where Gecko passes |
|---|---|---:|---:|---:|---:|
| dom | `/dom/*` | 11 | 11 | 2367/2453 | 86 |
| dom | `/dom/abort` | 10 | 10 | 72/72 | 0 |
| dom | `/dom/collections` | 10 | 10 | 52/53 | 1 |
| dom | `/dom/events` | 142 | 125 | 555/724 | 139 |
| dom | `/dom/lists` | 5 | 5 | 188/188 | 0 |
| dom | `/dom/nodes` | 305 | 299 | 14135/14869 | 723 |
| dom | `/dom/ranges` | 38 | 38 | 44356/44356 | 0 |
| dom | `/dom/traversal` | 17 | 17 | 1602/1602 | 0 |
| other-standard | `/dom/*` | 1 | 0 | 0/0 | 0 |
| other-standard | `/dom/events` | 57 | 47 | 80/132 | 41 |
| other-standard | `/dom/nodes` | 12 | 10 | 2/25 | 23 |
| other-standard | `/webidl/ecmascript-binding` | 2 | 0 | 0/0 | 0 |
| tentative | `/dom/events` | 3 | 3 | 8/11 | 1 |
| tentative | `/dom/observable` | 52 | 52 | 2/525 | 0 |
| tentative | `/dom/ranges` | 18 | 18 | 0/179 | 0 |
| webidl | `/webidl/*` | 3 | 3 | 339/351 | 11 |
| webidl | `/webidl/ecmascript-binding` | 57 | 55 | 419/460 | 39 |

| Standard section | Files | Harness OK | Subtests passed | Prerequisites |
|---|---:|---:|---:|---|
| Infrastructure: trees, ordered sets, name validation (`dom#trees, #ordered-sets, #namespaces`) | 14 | 14 | 1445/1445 |  |
| Events: Event, CustomEvent, EventTarget, dispatch, legacy window.event (`dom#events`) | 144 | 127 | 559/728 | cross-site-https-frame, css-animations, document-domain, html-activation, real-clock, testdriver |
| AbortController, AbortSignal (`dom#aborting-ongoing-activities`) | 10 | 10 | 72/72 |  |
| Node tree: mutation algorithms, ParentNode/ChildNode/NonDocumentTypeChildNode/Slottable mixins, moveBefore, collections (`dom#node-trees`) | 108 | 103 | 4519/4576 | cross-origin, css-animations, selectors, testdriver |
| Mutation observers (`dom#mutation-observers`) | 11 | 11 | 137/137 |  |
| Node: properties, normalize, cloneNode, isEqualNode, compareDocumentPosition, contains, namespace lookups (`dom#interface-node`) | 36 | 36 | 4468/4469 | xml-documents |
| Document, XMLDocument, DOMImplementation, createX factories, adopt/import (`dom#interface-document`) | 82 | 81 | 1982/2650 | xml-documents |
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

acceptance set (dom+webidl): files 598, harness OK 573, subtests 64085/65128; outside: 145 files
