/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

// mini-runtime: the engine side of Gecko's dom/xslt/xslt/txMozillaXSLTProcessor.cpp and the
// compile of txMozillaStylesheetCompiler.cpp (2839629039f3), as mrt_xslt.h's functions
// (PROVENANCE.md). Kept in Gecko's order: the output handler factories, txVariable's conversion of
// a parameter, handleNode, txSyncCompileObserver, TX_CompileStylesheet, then TransformToDoc and
// TransformToFragment. The bindings (argument conversions, the processor's state, the parameter
// values, the stylesheet's recompile after its document changes) are in mrt_js.cpp and bridge.js.
// Not here: the transform of an XML document by its <?xml-stylesheet?> (the runtime has no
// transform observer), and the error document an observer would show.

#include <mutex>

#include "../mrt_js.h"
#include "mrt_xpath.h"
#include "mrt_xslt.h"
#include "txExecutionState.h"
#include "txExprResult.h"
#include "txMrtXMLOutput.h"
#include "txNodeSet.h"
#include "txStylesheet.h"
#include "txStylesheetCompiler.h"
#include "txURIUtils.h"
#include "txUnknownHandler.h"
#include "txXMLParser.h"
#include "txXPathTreeWalker.h"
#include "txXSLTProcessor.h"

using namespace mozilla;

namespace {

enum { KIND_DOCUMENT, KIND_ELEMENT, KIND_TEXT };
enum { LINK_FIRST = 1, LINK_NEXT = 3 };

void* Host() { return mrt_xpath::Host(); }

// The hooks of the call that runs now (the compile observer's loads, EXSLT's regular expressions)
thread_local const mrt_xslt::Hooks* sHooks;
struct AutoHooks {
  explicit AutoHooks(const mrt_xslt::Hooks& aHooks) : mOld(sHooks) { sHooks = &aHooks; }
  ~AutoHooks() { sHooks = mOld; }
  const mrt_xslt::Hooks* mOld;
};

// txMozillaXSLTProcessor::Startup, once in the process: the compile handlers' tables and EXSLT's
// function table
void Startup() {
  static std::once_flag once;
  std::call_once(once, [] { txXSLTProcessor::init(); });
}

std::u16string FromUTF8(const char* s, size_t len) { return txUTF8toUTF16(std::string(s, len)); }

}  // namespace

// The hooks of the current call, for txEXSLTFunctions.cpp
const mrt_xslt::Hooks* TX_CurrentHooks() { return sHooks; }

/**
 * Output Handler Factories
 */
class txToDocHandlerFactory : public txAOutputHandlerFactory {
 public:
  txToDocHandlerFactory(txExecutionState* aEs, uint32_t aSourceDocument)
      : mEs(aEs), mSourceDocument(aSourceDocument) {}

  TX_DECL_TXAOUTPUTHANDLERFACTORY

 private:
  txExecutionState* mEs;
  uint32_t mSourceDocument;
};

class txToFragmentHandlerFactory : public txAOutputHandlerFactory {
 public:
  explicit txToFragmentHandlerFactory(uint32_t aFragment)
      : mFragment(aFragment) {}

  TX_DECL_TXAOUTPUTHANDLERFACTORY

 private:
  uint32_t mFragment;
};

nsresult txToDocHandlerFactory::createHandlerWith(
    txOutputFormat* aFormat, txAXMLEventHandler** aHandler) {
  *aHandler = nullptr;
  switch (aFormat->mMethod) {
    case eMethodNotSet:
    case eXMLOutput: {
      *aHandler = new txUnknownHandler(mEs);
      return NS_OK;
    }

    case eHTMLOutput: {
      UniquePtr<txMozillaXMLOutput> handler(
          new txMozillaXMLOutput(mSourceDocument, aFormat));

      nsresult rv = handler->createResultDocument(
          u""_ns, kNameSpaceID_None, mSourceDocument);
      if (NS_SUCCEEDED(rv)) {
        *aHandler = handler.release();
      }

      return rv;
    }

    case eTextOutput: {
      UniquePtr<txMozillaTextOutput> handler(
          new txMozillaTextOutput(mSourceDocument));

      nsresult rv = handler->createResultDocument();
      if (NS_SUCCEEDED(rv)) {
        *aHandler = handler.release();
      }

      return rv;
    }
  }

  MOZ_CRASH("Unknown output method");

  return NS_ERROR_FAILURE;
}

nsresult txToDocHandlerFactory::createHandlerWith(
    txOutputFormat* aFormat, const nsAString& aName, int32_t aNsID,
    txAXMLEventHandler** aHandler) {
  *aHandler = nullptr;
  switch (aFormat->mMethod) {
    case eMethodNotSet: {
      NS_ERROR("How can method not be known when root element is?");
      return NS_ERROR_UNEXPECTED;
    }

    case eXMLOutput:
    case eHTMLOutput: {
      UniquePtr<txMozillaXMLOutput> handler(
          new txMozillaXMLOutput(mSourceDocument, aFormat));

      nsresult rv = handler->createResultDocument(aName, aNsID, mSourceDocument);
      if (NS_SUCCEEDED(rv)) {
        *aHandler = handler.release();
      }

      return rv;
    }

    case eTextOutput: {
      UniquePtr<txMozillaTextOutput> handler(
          new txMozillaTextOutput(mSourceDocument));

      nsresult rv = handler->createResultDocument();
      if (NS_SUCCEEDED(rv)) {
        *aHandler = handler.release();
      }

      return rv;
    }
  }

  MOZ_CRASH("Unknown output method");

  return NS_ERROR_FAILURE;
}

nsresult txToFragmentHandlerFactory::createHandlerWith(
    txOutputFormat* aFormat, txAXMLEventHandler** aHandler) {
  *aHandler = nullptr;
  switch (aFormat->mMethod) {
    case eMethodNotSet: {
      txOutputFormat format;
      format.merge(*aFormat);
      uint32_t doc = mrt_dom_node_document(Host(), mFragment);

      // Document::IsHTMLDocument (DOC_XML clear)
      if (!(mrt_dom_node_flags(Host(), doc) & 1)) {
        format.mMethod = eHTMLOutput;
      } else {
        format.mMethod = eXMLOutput;
      }

      *aHandler = new txMozillaXMLOutput(&format, mFragment, false);
      break;
    }

    case eXMLOutput:
    case eHTMLOutput: {
      *aHandler = new txMozillaXMLOutput(aFormat, mFragment, false);
      break;
    }

    case eTextOutput: {
      *aHandler = new txMozillaTextOutput(mFragment, true);
      break;
    }
  }
  return NS_OK;
}

nsresult txToFragmentHandlerFactory::createHandlerWith(
    txOutputFormat* aFormat, const nsAString& aName, int32_t aNsID,
    txAXMLEventHandler** aHandler) {
  *aHandler = nullptr;
  NS_ASSERTION(aFormat->mMethod != eMethodNotSet,
               "How can method not be known when root element is?");
  NS_ENSURE_TRUE(aFormat->mMethod != eMethodNotSet, NS_ERROR_UNEXPECTED);
  return createHandlerWith(aFormat, aHandler);
}

// A global parameter's value: txVariable::convert of the processor's value, which the bindings
// reduced to a number, a boolean, a string or nodes (mrt_xslt::Param)
class txVariable : public txIGlobalParameter {
 public:
  explicit txVariable(const mrt_xslt::Param& aValue) : mUnionValue(aValue) {}
  nsresult getValue(txAExprResult** aValue) override {
    if (!mValue) {
      nsresult rv = convert(mUnionValue, getter_AddRefs(mValue));
      NS_ENSURE_SUCCESS(rv, rv);
    }

    NS_ADDREF(*aValue = mValue);

    return NS_OK;
  }

 private:
  static nsresult convert(const mrt_xslt::Param& aUnionValue,
                          txAExprResult** aValue);

  const mrt_xslt::Param& mUnionValue;
  RefPtr<txAExprResult> mValue;
};

/* static */
nsresult txVariable::convert(const mrt_xslt::Param& aUnionValue,
                             txAExprResult** aValue) {
  switch (aUnionValue.mType) {
    case mrt_xslt::PARAM_NUMBER:
      NS_ADDREF(*aValue = new NumberResult(aUnionValue.mNumber, nullptr));
      return NS_OK;
    case mrt_xslt::PARAM_BOOLEAN:
      NS_ADDREF(*aValue = new BooleanResult(aUnionValue.mBoolean));
      return NS_OK;
    case mrt_xslt::PARAM_STRING:
      NS_ADDREF(*aValue = new StringResult(nsAString(aUnionValue.mString), nullptr));
      return NS_OK;
    case mrt_xslt::PARAM_NODES: {
      // a Node, a sequence of nodes, or an XPathResult's nodes (XPathResult::GetExprResult), each
      // appended in the order given
      RefPtr<txNodeSet> nodeSet(new txNodeSet(nullptr));
      for (const mrt_xpath::Node& node : aUnionValue.mNodes) {
        nodeSet->append(txXPathNode(node.mNode, node.mIndex));
      }
      nodeSet.forget(aValue);
      return NS_OK;
    }
    case mrt_xslt::PARAM_ERROR:
      return aUnionValue.mError;
  }
  return NS_ERROR_FAILURE;
}

/**
 * txMozillaStylesheetCompiler.cpp: handleNode, the walk of a stylesheet's nodes into the compiler
 */
static nsresult handleNode(uint32_t aNode, txStylesheetCompiler* aCompiler) {
  nsresult rv = NS_OK;
  int32_t kind = mrt_dom_kind(Host(), aNode);

  if (kind == KIND_ELEMENT) {
    uint32_t attsCount = 0;
    const char* s;
    size_t len;
    while (mrt_dom_attr_part(Host(), aNode, attsCount, 2, &s, &len)) ++attsCount;
    UniquePtr<txStylesheetAttr[]> atts;
    if (attsCount > 0) {
      atts = MakeUnique<txStylesheetAttr[]>(attsCount);
      uint32_t counter;
      for (counter = 0; counter < attsCount; ++counter) {
        txStylesheetAttr& att = atts[counter];
        // mrt_dom_attr_part: 0 the namespace, 1 the prefix (none: 0), 2 the local name, 3 the value
        att.mNamespaceID = mrt_dom_attr_part(Host(), aNode, counter, 0, &s, &len)
                               ? nsNameSpaceManager::GetInstance()->IdOf(FromUTF8(s, len))
                               : kNameSpaceID_None;
        mrt_dom_attr_part(Host(), aNode, counter, 2, &s, &len);
        att.mLocalName = txAtomize(FromUTF8(s, len));
        att.mPrefix = mrt_dom_attr_part(Host(), aNode, counter, 1, &s, &len) ? txAtomize(FromUTF8(s, len)) : nullptr;
        if (mrt_dom_attr_part(Host(), aNode, counter, 3, &s, &len)) att.mValue.mData = FromUTF8(s, len);
      }
    }

    int32_t namespaceID = mrt_dom_element_part(Host(), aNode, 0, &s, &len)
                              ? nsNameSpaceManager::GetInstance()->IdOf(FromUTF8(s, len))
                              : kNameSpaceID_None;
    mrt_dom_name(Host(), aNode, &s, &len);
    nsAtom* localName = txAtomize(FromUTF8(s, len));
    nsAtom* prefix = mrt_dom_element_part(Host(), aNode, 1, &s, &len) ? txAtomize(FromUTF8(s, len)) : nullptr;

    rv = aCompiler->startElement(namespaceID, localName, prefix, atts.get(), attsCount);
    NS_ENSURE_SUCCESS(rv, rv);

    // explicitly destroy the attrs here since we no longer need it
    atts = nullptr;

    for (uint32_t child = mrt_dom_link(Host(), aNode, LINK_FIRST); child;
         child = mrt_dom_link(Host(), child, LINK_NEXT)) {
      rv = handleNode(child, aCompiler);
      NS_ENSURE_SUCCESS(rv, rv);
    }

    rv = aCompiler->endElement();
    NS_ENSURE_SUCCESS(rv, rv);
  } else if (kind == KIND_TEXT) {
    // a Text or CDATASection node
    nsAutoString chars;
    const char* s;
    size_t len;
    mrt_dom_text_content(Host(), aNode, &s, &len);
    chars.mData = FromUTF8(s, len);
    rv = aCompiler->characters(chars);
    NS_ENSURE_SUCCESS(rv, rv);
  } else if (kind == KIND_DOCUMENT) {
    for (uint32_t child = mrt_dom_link(Host(), aNode, LINK_FIRST); child;
         child = mrt_dom_link(Host(), child, LINK_NEXT)) {
      rv = handleNode(child, aCompiler);
      NS_ENSURE_SUCCESS(rv, rv);
    }
  }

  return NS_OK;
}

class txSyncCompileObserver final : public txACompileObserver {
 public:
  txSyncCompileObserver() = default;

  TX_DECL_ACOMPILEOBSERVER
  NS_INLINE_DECL_REFCOUNTING(txSyncCompileObserver, override)

 private:
  // Private destructor, to discourage deletion outside of Release():
  ~txSyncCompileObserver() = default;
};

nsresult txSyncCompileObserver::loadURI(const nsAString& aUri,
                                        const nsAString& aReferrerUri,
                                        ReferrerPolicy aReferrerPolicy,
                                        txStylesheetCompiler* aCompiler) {
  // mini-runtime: nsSyncLoadService::LoadDocument is the runtime's load (the hook)
  if (!sHooks || !sHooks->mLoadDocument) {
    return NS_ERROR_FAILURE;
  }
  nsresult rv = NS_OK;
  uint32_t document = sHooks->mLoadDocument(sHooks->mClosure, aUri.mData, &rv);
  if (!document) {
    return NS_FAILED(rv) ? rv : NS_ERROR_FAILURE;
  }

  rv = handleNode(document, aCompiler);
  if (NS_FAILED(rv)) {
    aCompiler->cancel(rv, nullptr, aUri.get());
    return rv;
  }

  rv = aCompiler->doneLoading();
  return rv;
}

void txSyncCompileObserver::onDoneCompiling(txStylesheetCompiler* aCompiler,
                                            nsresult aResult,
                                            const char16_t* aErrorText,
                                            const char16_t* aParam) {}

uint32_t mrt_xslt::Compile(uint32_t aNode, const std::u16string& aBaseURI, const std::u16string& aStylesheetURI,
                           const Hooks& aHooks, Stylesheet** aStylesheet) {
  Startup();
  AutoHooks hooks(aHooks);
  mrt_xpath::SetBaseURI(aBaseURI);
  *aStylesheet = nullptr;

  RefPtr<txSyncCompileObserver> obs = new txSyncCompileObserver();

  RefPtr<txStylesheetCompiler> compiler =
      new txStylesheetCompiler(nsAString(aStylesheetURI), ReferrerPolicy::_empty, obs);

  compiler->setBaseURI(nsAString(aBaseURI));

  nsresult rv = handleNode(aNode, compiler);
  if (NS_FAILED(rv)) {
    compiler->cancel(rv);
    return rv;
  }

  rv = compiler->doneLoading();
  NS_ENSURE_SUCCESS(rv, rv);

  txStylesheet* stylesheet = compiler->getStylesheet();
  NS_ADDREF(stylesheet);
  *aStylesheet = reinterpret_cast<Stylesheet*>(stylesheet);

  return NS_OK;
}

void mrt_xslt::Free(Stylesheet* aStylesheet) {
  if (aStylesheet) reinterpret_cast<txStylesheet*>(aStylesheet)->Release();
}

// The processor's mVariables for one transform
static void SetVariables(const std::vector<mrt_xslt::Param>& aParams,
                         txOwningExpandedNameMap<txIGlobalParameter>& aVariables) {
  for (const mrt_xslt::Param& param : aParams) {
    int32_t nsId = kNameSpaceID_Unknown;
    nsNameSpaceManager::GetInstance()->RegisterNameSpace(nsAString(param.mNamespaceURI), nsId);
    RefPtr<nsAtom> localName = NS_Atomize(nsAString(param.mLocalName));
    txExpandedName varName(nsId, localName);
    aVariables.set(varName, new txVariable(param));
  }
}

uint32_t mrt_xslt::TransformToDocument(Stylesheet* aStylesheet, mrt_xpath::Node aSource,
                                       const std::vector<Param>& aParams, const Hooks& aHooks,
                                       uint32_t* aDocument) {
  Startup();
  AutoHooks hooks(aHooks);
  *aDocument = 0;
  txOwningExpandedNameMap<txIGlobalParameter> variables;
  SetVariables(aParams, variables);

  txXPathNode sourceNode(aSource.mNode, aSource.mIndex);

  // We enable loads if we're called because of a stylesheet PI (so we have an
  // mObserver) and loads weren't explicitly disabled.
  txExecutionState es(reinterpret_cast<txStylesheet*>(aStylesheet),
                      /* aDisableLoads = */ true);

  uint32_t sourceDoc = sourceNode.OwnerDoc();

  // XXX Need to add error observers

  // If aResult is non-null, we're a data document
  txToDocHandlerFactory handlerFactory(&es, sourceDoc);
  es.mOutputHandlerFactory = &handlerFactory;

  nsresult rv = es.init(sourceNode, &variables);

  // Process root of XML source document
  if (NS_SUCCEEDED(rv)) {
    rv = txXSLTProcessor::execute(es);
  }

  nsresult endRv = es.end(rv);
  if (NS_SUCCEEDED(rv)) {
    rv = endRv;
  }

  if (NS_SUCCEEDED(rv)) {
    txMrtOutput* handler = static_cast<txMrtOutput*>(es.mOutputHandler);
    *aDocument = handler->outputDocument();
  }

  return rv;
}

uint32_t mrt_xslt::TransformToFragment(Stylesheet* aStylesheet, mrt_xpath::Node aSource, uint32_t aFragment,
                                       const std::vector<Param>& aParams, const Hooks& aHooks) {
  Startup();
  AutoHooks hooks(aHooks);
  txOwningExpandedNameMap<txIGlobalParameter> variables;
  SetVariables(aParams, variables);

  txXPathNode sourceNode(aSource.mNode, aSource.mIndex);

  txExecutionState es(reinterpret_cast<txStylesheet*>(aStylesheet), /* aDisableLoads = */ true);

  // XXX Need to add error observers

  txToFragmentHandlerFactory handlerFactory(aFragment);
  es.mOutputHandlerFactory = &handlerFactory;

  nsresult rv = es.init(sourceNode, &variables);

  // Process root of XML source document
  if (NS_SUCCEEDED(rv)) {
    rv = txXSLTProcessor::execute(es);
  }
  // XXX setup exception context, bug 204658
  nsresult endRv = es.end(rv);
  if (NS_SUCCEEDED(rv)) {
    rv = endRv;
  }

  return rv;
}

// txURIUtils.cpp's URIUtils::resolveHref, with the runtime's URL parser (the hook)
void URIUtils::resolveHref(const nsAString& href, const nsAString& base,
                           nsAString& dest) {
  if (base.IsEmpty()) {
    dest.Append(href);
    return;
  }
  if (href.IsEmpty()) {
    dest.Append(base);
    return;
  }
  std::u16string resultHref;
  if (sHooks && sHooks->mResolve && sHooks->mResolve(sHooks->mClosure, href.mData, base.mData, resultHref)) {
    dest.Append(nsAString(resultHref));
  }
}  //-- resolveHref

// txXMLParser.cpp's txParseDocumentFromURI: document() is disabled for every transform the
// runtime runs (aDisableLoads), so it never loads
Result<txXPathNode, nsresult> txParseDocumentFromURI(const nsAString& aHref, const txXPathNode& aLoader,
                                                     nsAString& aErrMsg) {
  aErrMsg.AppendLiteral("Document load of ");
  aErrMsg.Append(aHref);
  aErrMsg.AppendLiteral(" failed.");
  return Err(NS_ERROR_XSLT_LOAD_BLOCKED_ERROR);
}

// ---- the shim's collation (mozilla::intl::Collator): the current call's hook ----

bool txCollatorValid(const std::string& aLocale) {
  return sHooks && sHooks->mCollate && sHooks->mCollate(sHooks->mClosure, 0, aLocale, u"", u"") == 1;
}
int32_t txCollatorCompare(const std::string& aLocale, const std::u16string& a, const std::u16string& b) {
  if (!sHooks || !sHooks->mCollate) return a < b ? -1 : a == b ? 0 : 1;
  return sHooks->mCollate(sHooks->mClosure, 1, aLocale, a, b);
}
