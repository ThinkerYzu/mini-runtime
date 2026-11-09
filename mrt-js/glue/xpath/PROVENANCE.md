# Gecko's XPath engine

`document.evaluate`, `XPathExpression` and `XPathResult` are evaluated by Firefox's own XPath 1.0 engine, built here outside Gecko. The bindings (argument conversions, errors, `XPathResult`'s state) are in `../bridge.js`; the natives that call the engine are in `../mrt_js.cpp` (`__mrtXPathCompile`, `__mrtXPathEvaluate`, `__mrtXPathWatch`, `__mrtXPathInvalid`). `build.rs` compiles every `.cpp` here as its own object, with `shim/` in place of Gecko's headers.

All files come from Firefox at public Git revision `2839629039f3c910952215d88e1a3565d9dcda29` (the engine SDK's source, `firefox-source/`). They keep their license notices: MPL-2.0 for Gecko's files, the MIT license for expat's.

| Files | From | Changes |
|-------|------|---------|
| `tx*.cpp`, `tx*.h` (the lexer, parser, expressions, core functions, node sets, results, contexts, optimizer), except the three below | `dom/xslt/xpath/` | none |
| `txDouble.cpp`, `txCore.h`, `txStack.h`, `txOwningArray.h`, `txStringUtils.h`, `txLog.h` | `dom/xslt/base/` | none |
| `txXMLUtils.h` | `dom/xslt/xml/` | none (its `.cpp` is not needed) |
| `nametab.h`, `asciitab.h`, `latin1tab.h` | `parser/expat/expat/lib/` | none |
| `xmltok_bytetypes.h` | `parser/expat/expat/lib/xmltok_impl.h` | only the byte-type enum, with the file's notice |
| `txXPathNode.h` | `dom/xslt/xpath/` | a node is an arena node id (`uint32_t`) instead of `nsCOMPtr<nsINode>`; `txXPathNodeType` holds `nsINode`'s node type constants; accessors for the glue |
| `txXPathTreeWalker.h` | `dom/xslt/xpath/` | the inline functions that read `nsIContent` are declared here and defined in `txMrtXPathTreeWalker.cpp`; `createXPathNode` takes a node id |
| `txMrtXPathTreeWalker.cpp` | `dom/xslt/xpath/txMozillaXPathTreeWalker.cpp` | the same functions in the same order over the `mrt_dom_*` accessors (`../mrt_js.h`); `getXSLTId` and `getBaseURI` left out (XSLT only) |
| `mrt_xpath.cpp`, `mrt_xpath.h` | `dom/xslt/xpath/XPathEvaluator.cpp`, `XPathExpression.cpp`, `XPathResult.cpp` | the engine side of the three: `XPathEvaluatorParseContext`, `EvalContextImpl`, `CreateExpression`, `EvaluateWithContext` and `SetExprResult`'s values, without bindings; also the shim's atom table, `nsGkAtoms`, `nsNameSpaceManager`, and expat's `MOZ_XMLIsLetter` and `MOZ_XMLIsNCNameChar` (`moz_xmltok.c`) |
| `mrt_gecko_shim.h`, `shim/` | new | the parts of XPCOM and MFBT the engine uses (`nsresult` codes, `nsString` as UTF-16, atoms, `RefPtr`, `UniquePtr`, `nsTArray`, `Maybe`, NSPR's `PR_dtoa` mode 0 through `std::to_chars`); each header in `shim/` has a Gecko header's name and only includes the shim |

The shim's case-insensitive comparison (`lang()`) lowercases as `nsUnicharUtils`' `ToLowerCase` through `mrt_to_lower_case` (`src/host.rs`, Unicode's simple mapping).

To follow a newer Firefox: copy the unchanged files again, and diff the three changed Gecko files (`txXPathNode.h`, `txXPathTreeWalker.h`, `txMozillaXPathTreeWalker.cpp`) and the three binding files against this revision to carry their changes over.
