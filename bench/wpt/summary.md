| Scope | Area | Files | Harness OK | Subtests passed | Failing where Gecko passes |
|---|---|---:|---:|---:|---:|
| dom | `/dom/*` | 9 | 8 | 368/792 | 421 |
| dom | `/dom/abort` | 6 | 6 | 35/37 | 2 |
| dom | `/dom/collections` | 10 | 10 | 52/53 | 1 |
| dom | `/dom/events` | 133 | 74 | 281/641 | 335 |
| dom | `/dom/lists` | 5 | 4 | 180/189 | 9 |
| dom | `/dom/nodes` | 311 | 259 | 5721/8628 | 2874 |
| dom | `/dom/ranges` | 38 | 13 | 13/29 | 15 |
| dom | `/dom/traversal` | 17 | 14 | 40/52 | 7 |
| other-standard | `/dom/events` | 56 | 11 | 31/76 | 45 |
| tentative | `/dom/events` | 3 | 1 | 5/6 | 1 |
| tentative | `/dom/observable` | 29 | 29 | 2/286 | 0 |
| tentative | `/dom/ranges` | 18 | 18 | 0/179 | 0 |
| webidl | `/webidl/*` | 2 | 2 | 21/192 | 162 |
| webidl | `/webidl/ecmascript-binding` | 43 | 41 | 142/306 | 161 |

| Standard section | Files | Harness OK | Subtests passed | Prerequisites |
|---|---:|---:|---:|---|
| Infrastructure: trees, ordered sets, name validation (`dom#trees, #ordered-sets, #namespaces`) | 14 | 13 | 235/977 |  |
| Events: Event, CustomEvent, EventTarget, dispatch, legacy window.event (`dom#events`) | 135 | 76 | 285/645 | css-animations, html-activation, testdriver |
| AbortController, AbortSignal (`dom#aborting-ongoing-activities`) | 6 | 6 | 35/37 |  |
| Node tree: mutation algorithms, ParentNode/ChildNode/NonDocumentTypeChildNode/Slottable mixins, moveBefore, collections (`dom#node-trees`) | 118 | 107 | 1921/2626 | cross-origin, selectors, testdriver |
| Mutation observers (`dom#mutation-observers`) | 11 | 9 | 103/137 |  |
| Node: properties, normalize, cloneNode, isEqualNode, compareDocumentPosition, contains, namespace lookups (`dom#interface-node`) | 35 | 29 | 370/708 | xml-documents |
| Document, XMLDocument, DOMImplementation, createX factories, adopt/import (`dom#interface-document`) | 79 | 74 | 678/2162 | xml-documents |
| DocumentType, DocumentFragment (`dom#interface-documenttype, #interface-documentfragment`) | 6 | 5 | 1/10 | xml-documents |
| ShadowRoot, slots, assignment, slotchange (`dom#interface-shadowroot, #shadow-tree-slots`) | 10 | 9 | 8/12 |  |
| Element, NamedNodeMap, Attr, attributes, classList, closest/matches, insertAdjacent* (`dom#interface-element, #interface-namednodemap, #interface-attr`) | 60 | 35 | 2700/2972 | selectors, xml-documents |
| CharacterData and its subclasses (`dom#interface-characterdata, #interface-text, #interface-cdatasection, #interface-processinginstruction, #interface-comment`) | 18 | 16 | 22/188 | xml-documents |
| AbstractRange, StaticRange, Range and live range updates (`dom#ranges`) | 38 | 13 | 13/29 |  |
| NodeIterator, TreeWalker, NodeFilter (`dom#traversal`) | 17 | 14 | 40/52 |  |
| DOMTokenList (`dom#sets`) | 5 | 4 | 180/189 |  |
| XPathResult, XPathExpression, XPathEvaluator (B129) (`dom#xpath`) | 3 | 3 | 61/91 |  |
| XSLTProcessor (`dom#xslt`) | 0 | 0 | 0/0 |  |
| Historical removals, exposed interface objects, IDL (idlharness) (`dom#historical, #interface-objects`) | 5 | 4 | 363/783 |  |
| Web IDL JavaScript binding (`webidl#js-interfaces, #js-platform-objects, #js-legacy-platform-objects, #js-exceptions, #js-type-mapping, #js-extended-attributes, #js-overloads`) | 45 | 43 | 163/498 |  |

unmapped acceptance files: 0 []

acceptance set (dom+webidl): files 574, harness OK 431, subtests 6853/10919; outside: 106 files
