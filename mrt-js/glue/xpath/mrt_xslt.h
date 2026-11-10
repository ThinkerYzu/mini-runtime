// What glue/mrt_js.cpp asks of Gecko's XSLT engine (glue/xpath, PROVENANCE.md): the engine side of
// Gecko's txMozillaXSLTProcessor (ImportStylesheet's compile, TransformToFragment,
// TransformToDocument with the global parameters) without its bindings, which are in mrt_js.cpp and
// bridge.js. Plain C++ types only, as mrt_xpath.h.
#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include "mrt_xpath.h"

namespace mrt_xslt {

struct Stylesheet;  // a compiled stylesheet (txStylesheet), owned by the caller

// The calls back into the runtime that the engine makes while it runs, set per call by the glue.
struct Hooks {
  void* mClosure = nullptr;
  // txSyncCompileObserver::loadURI's synchronous load of the document at aURI for xsl:import or
  // xsl:include: the document's id, or 0 with *aResult the error (nsresult).
  uint32_t (*mLoadDocument)(void* aClosure, const std::u16string& aURI, uint32_t* aResult) = nullptr;
  // EXSLT's regular expressions (txEXSLTRegExFunctions.sys.mjs, which Gecko runs in JS too): op 0
  // match (the matches into aOut, false when aRegex does not compile), op 1 replace (the result in
  // aOut[0]), op 2 test (aOut empty for false).
  bool (*mRegExp)(void* aClosure, int aOp, const std::u16string& aString, const std::u16string& aRegex,
                  const std::u16string& aFlags, const std::u16string& aReplace, std::vector<std::u16string>& aOut) = nullptr;
  // URIUtils::resolveHref's NS_MakeAbsoluteURI: aHref against aBase, false when either is not a
  // URL the runtime parses.
  bool (*mResolve)(void* aClosure, const std::u16string& aHref, const std::u16string& aBase, std::u16string& aOut) = nullptr;
  // xsl:sort's collation (mozilla::intl::Collator, mrt_gecko_shim.h) with the runtime's
  // Intl.Collator, base sensitivity: op 0 whether aLocale makes a collator (1 or 0), op 1 the
  // comparison of a and b in it (< 0, 0, > 0).
  int32_t (*mCollate)(void* aClosure, int aOp, const std::string& aLocale, const std::u16string& a,
                      const std::u16string& b) = nullptr;
};

// TX_CompileStylesheet: compiles the stylesheet at node aNode (an element or a document), whose
// base URI and document URI (without its fragment) are given. Returns the nsresult; on success
// *aStylesheet is the stylesheet.
uint32_t Compile(uint32_t aNode, const std::u16string& aBaseURI, const std::u16string& aStylesheetURI, const Hooks& aHooks,
                 Stylesheet** aStylesheet);
void Free(Stylesheet* aStylesheet);

// A global parameter as txVariable::convert makes it from the processor's parameter value:
// a number, a boolean, a string or a node-set (an XPathResult's value), or an error its value gives
// when it is read (an invalid iterator: NS_ERROR_DOM_INVALID_STATE_ERR).
enum ParamType { PARAM_NUMBER, PARAM_BOOLEAN, PARAM_STRING, PARAM_NODES, PARAM_ERROR };
struct Param {
  std::u16string mNamespaceURI, mLocalName;
  ParamType mType = PARAM_STRING;
  double mNumber = 0;
  bool mBoolean = false;
  std::u16string mString;
  std::vector<mrt_xpath::Node> mNodes;
  uint32_t mError = 0;
};

// txMozillaXSLTProcessor::TransformToFragment's transform of aSource into aFragment, a new
// DocumentFragment of the output document. Returns the nsresult.
uint32_t TransformToFragment(Stylesheet* aStylesheet, mrt_xpath::Node aSource, uint32_t aFragment,
                             const std::vector<Param>& aParams, const Hooks& aHooks);
// txMozillaXSLTProcessor::TransformToDoc for TransformToDocument: the result document in
// *aDocument. Returns the nsresult.
uint32_t TransformToDocument(Stylesheet* aStylesheet, mrt_xpath::Node aSource, const std::vector<Param>& aParams,
                             const Hooks& aHooks, uint32_t* aDocument);

}  // namespace mrt_xslt
