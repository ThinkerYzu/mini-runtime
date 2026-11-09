/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

// mini-runtime: the engine side of Gecko's dom/xslt/xpath XPathEvaluator.cpp, XPathExpression.cpp
// and XPathResult::SetExprResult (2839629039f3), with Gecko's names; their bindings are in
// glue/mrt_js.cpp and glue/bridge.js. Also the shim's atom table, nsGkAtoms and
// nsNameSpaceManager, and expat's two name-character tests that txXMLUtils.h declares.

#include "mrt_xpath.h"

#include <string.h>

#include <mutex>
#include <unordered_map>

#include "txExpr.h"
#include "txExprParser.h"
#include "txExprResult.h"
#include "txIXPathContext.h"
#include "txNodeSet.h"
#include "txResultRecycler.h"
#include "txXPathTreeWalker.h"

// ---- the shim's atoms, nsGkAtoms and nsNameSpaceManager (mrt_gecko_shim.h) ----

namespace nsGkAtoms {
#define TX_DEFINE_ATOM(name, str) nsStaticAtom name##_atom(str);
TX_GK_ATOMS(TX_DEFINE_ATOM)
#undef TX_DEFINE_ATOM
}  // namespace nsGkAtoms

nsAtom* txAtomize(const std::u16string& s) {
  static std::mutex lock;
  static std::unordered_map<std::u16string, nsAtom*>* table;
  std::lock_guard<std::mutex> guard(lock);
  if (!table) {
    table = new std::unordered_map<std::u16string, nsAtom*>();
#define TX_ADD_ATOM(name, str) table->emplace(nsGkAtoms::name->String(), nsGkAtoms::name);
    TX_GK_ATOMS(TX_ADD_ATOM)
#undef TX_ADD_ATOM
  }
  auto it = table->find(s);
  if (it != table->end()) return it->second;
  nsAtom* atom = new nsAtom(s);
  table->emplace(s, atom);
  return atom;
}

nsNameSpaceManager* nsNameSpaceManager::GetInstance() {
  static thread_local nsNameSpaceManager* manager;
  if (!manager) {
    manager = new nsNameSpaceManager();
    // nsNameSpaceManager::Init's first ids: none, XMLNS, XML, XHTML
    manager->mURIs = {u"", u"http://www.w3.org/2000/xmlns/", u"http://www.w3.org/XML/1998/namespace",
                      u"http://www.w3.org/1999/xhtml"};
  }
  return manager;
}
int32_t nsNameSpaceManager::IdOf(const std::u16string& aURI) {
  for (size_t i = 0; i < mURIs.size(); ++i) {
    if (mURIs[i] == aURI) return int32_t(i);
  }
  mURIs.push_back(aURI);
  return int32_t(mURIs.size() - 1);
}
nsresult nsNameSpaceManager::RegisterNameSpace(const nsAString& aURI, int32_t& aNameSpaceID) {
  aNameSpaceID = IdOf(aURI.mData);
  return NS_OK;
}
nsresult nsNameSpaceManager::GetNameSpaceURI(int32_t aNameSpaceID, nsAString& aURI) {
  if (aNameSpaceID < 0 || size_t(aNameSpaceID) >= mURIs.size()) {
    aURI.Truncate();
    return NS_ERROR_FAILURE;
  }
  aURI.mData = mURIs[aNameSpaceID];
  return NS_OK;
}

// ---- expat's MOZ_XMLIsLetter and MOZ_XMLIsNCNameChar (parser/expat/expat/lib/moz_xmltok.c) for
// one UTF-16 code unit: BYTE_TYPE of the little-endian two-byte encoding, then the naming bitmaps
// for a character that is not Latin-1 ----

namespace {
#include "xmltok_bytetypes.h"
#include "nametab.h"
const unsigned char kAsciiTypes[256] = {
#include "asciitab.h"
#include "latin1tab.h"
};
// xmltok.c unicode_byte_type and LITTLE2_BYTE_TYPE
int ByteType(char16_t c) {
  unsigned hi = c >> 8, lo = c & 0xFF;
  if (hi == 0) return kAsciiTypes[lo];
  if (hi >= 0xD8 && hi <= 0xDB) return BT_LEAD4;
  if (hi >= 0xDC && hi <= 0xDF) return BT_TRAIL;
  if (hi == 0xFF && (lo == 0xFE || lo == 0xFF)) return BT_NONXML;
  return BT_NONASCII;
}
// xmltok.c UCS2_GET_NAMING
bool GetNaming(const unsigned char* pages, char16_t c) {
  unsigned hi = c >> 8, lo = c & 0xFF;
  return namingBitmap[(pages[hi] << 3) + (lo >> 5)] & (1u << (lo & 0x1F));
}
}  // namespace

extern "C" int MOZ_XMLIsLetter(const char* ptr) {
  char16_t c;
  memcpy(&c, ptr, 2);
  switch (ByteType(c)) {
    case BT_NONASCII:
      if (!GetNaming(nmstrtPages, c)) {
        return 0;
      }
      [[fallthrough]];
    case BT_NMSTRT:
    case BT_HEX:
      return 1;
    default:
      return 0;
  }
}

extern "C" int MOZ_XMLIsNCNameChar(const char* ptr) {
  char16_t c;
  memcpy(&c, ptr, 2);
  switch (ByteType(c)) {
    case BT_NONASCII:
      if (!GetNaming(namePages, c)) {
        return 0;
      }
      [[fallthrough]];
    case BT_NMSTRT:
    case BT_HEX:
    case BT_DIGIT:
    case BT_NAME:
    case BT_MINUS:
      return 1;
    default:
      return 0;
  }
}

// ---- XPathEvaluator.cpp ----

namespace {

// txIParseContext implementation
class XPathEvaluatorParseContext : public txIParseContext {
 public:
  XPathEvaluatorParseContext(mrt_xpath::ResolveNamespace aResolver, void* aClosure, bool aIsCaseSensitive)
      : mResolver(aResolver), mClosure(aClosure), mLastError(NS_OK), mIsCaseSensitive(aIsCaseSensitive) {}

  nsresult getError() { return mLastError; }

  int32_t resolveNamespacePrefix(nsAtom* aPrefix) override;
  nsresult resolveFunctionCall(nsAtom* aName, int32_t aID,
                               FunctionCall** aFunction) override;
  bool caseInsensitiveNameTests() override;
  void SetErrorOffset(uint32_t aOffset) override;

 private:
  mrt_xpath::ResolveNamespace mResolver;
  void* mClosure;
  nsresult mLastError;
  bool mIsCaseSensitive;
};

int32_t XPathEvaluatorParseContext::resolveNamespacePrefix(nsAtom* aPrefix) {
  if (!mResolver) {
    return kNameSpaceID_Unknown;
  }

  nsAutoString prefix;
  if (aPrefix) {
    aPrefix->ToString(prefix);
  }

  std::u16string ns;
  if (!mResolver(mClosure, &prefix.mData, ns)) {
    // DOMStringIsNull(ns), or the lookup threw
    return kNameSpaceID_Unknown;
  }

  if (ns.empty()) {
    return kNameSpaceID_None;
  }

  // get the namespaceID for the URI
  return nsNameSpaceManager::GetInstance()->IdOf(ns);
}

nsresult XPathEvaluatorParseContext::resolveFunctionCall(nsAtom* aName,
                                                         int32_t aID,
                                                         FunctionCall** aFn) {
  return NS_ERROR_XPATH_UNKNOWN_FUNCTION;
}

bool XPathEvaluatorParseContext::caseInsensitiveNameTests() {
  return !mIsCaseSensitive;
}

void XPathEvaluatorParseContext::SetErrorOffset(uint32_t aOffset) {}

// ---- XPathExpression.cpp ----

class MOZ_STACK_CLASS EvalContextImpl : public txIEvalContext {
 public:
  EvalContextImpl(const txXPathNode& aContextNode, uint32_t aContextPosition,
                  uint32_t aContextSize, txResultRecycler* aRecycler)
      : mContextNode(aContextNode),
        mContextPosition(aContextPosition),
        mContextSize(aContextSize),
        mLastError(NS_OK),
        mRecycler(aRecycler) {}

  nsresult getError() { return mLastError; }

  TX_DECL_EVAL_CONTEXT;

 private:
  const txXPathNode& mContextNode;
  uint32_t mContextPosition;
  uint32_t mContextSize;
  nsresult mLastError;
  RefPtr<txResultRecycler> mRecycler;
};

/*
 * Implementation of the txIEvalContext private to XPathExpression
 * EvalContextImpl bases on only one context node and no variables
 */

nsresult EvalContextImpl::getVariable(int32_t aNamespace, nsAtom* aLName,
                                      txAExprResult*& aResult) {
  aResult = nullptr;
  return NS_ERROR_INVALID_ARG;
}

nsresult EvalContextImpl::isStripSpaceAllowed(const txXPathNode& aNode,
                                              bool& aAllowed) {
  aAllowed = false;

  return NS_OK;
}

void* EvalContextImpl::getPrivateContext() {
  // we don't have a private context here.
  return nullptr;
}

txResultRecycler* EvalContextImpl::recycler() { return mRecycler; }

void EvalContextImpl::receiveError(const nsAString& aMsg, nsresult aRes) {
  mLastError = aRes;
  // forward aMsg to console service?
}

const txXPathNode& EvalContextImpl::getContextNode() { return mContextNode; }

uint32_t EvalContextImpl::size() { return mContextSize; }

uint32_t EvalContextImpl::position() { return mContextPosition; }

}  // namespace

// XPathExpression: the expression and the evaluator's recycler (one per expression here; Gecko
// shares an evaluator's between its expressions, which changes nothing a page sees)
struct mrt_xpath::Expression {
  mozilla::UniquePtr<Expr> mExpression;
  RefPtr<txResultRecycler> mRecycler;
};

// XPathEvaluator::CreateExpression
mrt_xpath::Expression* mrt_xpath::Compile(const std::u16string& aExpression, ResolveNamespace aResolver, void* aClosure,
                                          bool aCaseSensitive, CompileError* aError) {
  XPathEvaluatorParseContext pContext(aResolver, aClosure, aCaseSensitive);
  mozilla::UniquePtr<Expr> expression;
  nsresult rv = txExprParser::createExpr(nsAString(aExpression), &pContext, mozilla::getter_Transfers(expression));
  if (NS_FAILED(rv)) {
    *aError = rv == NS_ERROR_DOM_NAMESPACE_ERR ? COMPILE_NAMESPACE : COMPILE_SYNTAX;
    return nullptr;
  }
  *aError = COMPILE_OK;
  auto* result = new Expression();
  result->mExpression = std::move(expression);
  result->mRecycler = new txResultRecycler;
  return result;
}

void mrt_xpath::Free(Expression* aExpression) { delete aExpression; }

// XPathExpression::EvaluateWithContext from the evaluation on, and XPathResult::SetExprResult
bool mrt_xpath::Evaluate(Expression* aExpression, Node aContext, uint16_t aType, Result& aResult,
                         EvaluateError& aError) {
  txXPathNode contextNode(aContext.mNode, aContext.mIndex);
  EvalContextImpl eContext(contextNode, 1, 1, aExpression->mRecycler);
  RefPtr<txAExprResult> exprResult;
  nsresult rv = aExpression->mExpression->evaluate(&eContext, getter_AddRefs(exprResult));
  if (NS_FAILED(rv)) {
    aError.mResult = rv;
    return false;
  }

  uint16_t resultType = aType;
  if (aType == ANY_TYPE) {
    short exprResultType = exprResult->getResultType();
    switch (exprResultType) {
      case txAExprResult::NUMBER:
        resultType = NUMBER_TYPE;
        break;
      case txAExprResult::STRING:
        resultType = STRING_TYPE;
        break;
      case txAExprResult::BOOLEAN:
        resultType = BOOLEAN_TYPE;
        break;
      case txAExprResult::NODESET:
        resultType = UNORDERED_NODE_ITERATOR_TYPE;
        break;
      case txAExprResult::RESULT_TREE_FRAGMENT:
        aError.mResult = NS_ERROR_FAILURE;
        return false;
    }
  }

  // XPathResult::SetExprResult
  bool nodeType = resultType >= UNORDERED_NODE_ITERATOR_TYPE;
  if (nodeType && exprResult->getResultType() != txAExprResult::NODESET) {
    aError.mTypeMismatch = true;
    return false;
  }

  aResult.mResultType = resultType;
  switch (resultType) {
    case BOOLEAN_TYPE:
      aResult.mBooleanResult = exprResult->booleanValue();
      break;
    case NUMBER_TYPE:
      aResult.mNumberResult = exprResult->numberValue();
      break;
    case STRING_TYPE: {
      nsString s;
      exprResult->stringValue(s);
      aResult.mStringResult = std::move(s.mData);
      break;
    }
    default:
      break;
  }

  if (exprResult->getResultType() == txAExprResult::NODESET) {
    txNodeSet* nodeSet = static_cast<txNodeSet*>(exprResult.get());
    int32_t i, count = nodeSet->size();
    for (i = 0; i < count; ++i) {
      const txXPathNode& node = nodeSet->get(i);
      aResult.mResultNodes.push_back(Node{node.NodeId(), node.Index()});
    }
  }
  return true;
}
