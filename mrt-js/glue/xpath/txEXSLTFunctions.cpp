/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

// mini-runtime: Gecko's dom/xslt/xslt/txEXSLTFunctions.cpp (2839629039f3) with the nodes it makes
// (exsl:node-set, str:split, str:tokenize, regexp:match) made in the arena (mrt_dom_*), the
// regular expressions of txEXSLTRegExFunctions.sys.mjs run by the runtime's JS (the
// mrt_xslt::Hooks), date:date-time's clock from the C library, and the descriptor table filled
// without MFBT's macro helpers (PROVENANCE.md).

#include <inttypes.h>
#include <stdio.h>
#include <sys/time.h>
#include <time.h>

#include "../mrt_js.h"
#include "mozilla/EnumeratedArray.h"
#include "mozilla/FloatingPoint.h"
#include "mrt_xpath.h"
#include "mrt_xslt.h"
#include "nsAtom.h"
#include "nsGkAtoms.h"
#include "txExecutionState.h"
#include "txExpr.h"
#include "txIXPathContext.h"
#include "txMrtXMLOutput.h"
#include "txNodeSet.h"
#include "txOutputFormat.h"
#include "txRtfHandler.h"
#include "txXPathTreeWalker.h"

using namespace mozilla;
using namespace mozilla::dom;

class txStylesheetCompilerState;

// ------------------------------------------------------------------
// Utility functions
// ------------------------------------------------------------------

// mini-runtime: the DOM calls over mrt_dom; a node is a node id
static void* host() { return mrt_xpath::Host(); }
static uint32_t newFragment(uint32_t aDocument) {
  uint32_t frag = mrt_dom_create_node(host(), 5, nullptr, 0);
  if (aDocument != 1) mrt_dom_set_node_document(host(), frag, aDocument);
  return frag;
}
static uint32_t newText(uint32_t aDocument, const nsAString& aValue) {
  std::string s = mrt_xpath::ToUTF8(aValue.mData);
  uint32_t text = mrt_dom_create_text(host(), s.data(), s.size());
  if (aDocument != 1) mrt_dom_set_node_document(host(), text, aDocument);
  return text;
}
// txXPathNode(nsINode*): a document, or content
static txXPathNode xpathNode(uint32_t aNode) {
  return txXPathNode(aNode, mrt_dom_kind(host(), aNode) == 0 ? txXPathNode::eDocument : txXPathNode::eContent);
}

static uint32_t getSourceDocument(txIEvalContext* aContext) {
  txExecutionState* es =
      static_cast<txExecutionState*>(aContext->getPrivateContext());
  if (!es) {
    NS_ERROR("Need txExecutionState!");

    return 0;
  }

  const txXPathNode& document = es->getSourceDocument();
  return document.OwnerDoc();
}

static nsresult convertRtfToNode(txIEvalContext* aContext,
                                 txResultTreeFragment* aRtf) {
  uint32_t doc = getSourceDocument(aContext);
  if (!doc) {
    return NS_ERROR_UNEXPECTED;
  }

  uint32_t domFragment = newFragment(doc);

  txOutputFormat format;
  txMozillaXMLOutput mozHandler(&format, domFragment, true);

  nsresult rv = aRtf->flushToHandler(&mozHandler);
  NS_ENSURE_SUCCESS(rv, rv);

  rv = mozHandler.closePrevious(true);
  NS_ENSURE_SUCCESS(rv, rv);

  // The txResultTreeFragment will own this.
  aRtf->setNode(new txXPathNode(xpathNode(domFragment)));

  return NS_OK;
}

static nsresult createTextNode(txIEvalContext* aContext, nsString& aValue,
                               txXPathNode** aResult) {
  uint32_t doc = getSourceDocument(aContext);
  if (!doc) {
    return NS_ERROR_UNEXPECTED;
  }

  uint32_t text = newText(doc, aValue);

  *aResult = new txXPathNode(xpathNode(text));

  return NS_OK;
}

static nsresult createAndAddToResult(nsAtom* aName, const nsAString& aValue,
                                     txNodeSet* aResultSet,
                                     uint32_t aResultHolder) {
  uint32_t doc = mrt_dom_node_document(host(), aResultHolder);
  std::string name = mrt_xpath::ToUTF8(aName->String());
  uint32_t elem = mrt_dom_create_element_qualified(host(), "", 0, "", SIZE_MAX, name.data(), name.size());
  NS_ENSURE_TRUE(elem, NS_ERROR_NULL_POINTER);
  if (doc != 1) mrt_dom_set_node_document(host(), elem, doc);

  uint32_t text = newText(doc, aValue);

  mrt_dom_insert(host(), elem, text, 0);
  mrt_dom_insert(host(), aResultHolder, elem, 0);

  aResultSet->append(xpathNode(elem));

  return NS_OK;
}

// Need to update this array if types are added to the ResultType enum in
// txAExprResult.
static const char* const sTypes[] = {"node-set", "boolean", "number", "string",
                                     "RTF"};

// ------------------------------------------------------------------
// Function implementations
// ------------------------------------------------------------------

enum class txEXSLTType {
  // http://exslt.org/common
  NODE_SET,
  OBJECT_TYPE,

  // http://exslt.org/dates-and-times
  DATE_TIME,

  // http://exslt.org/math
  MAX,
  MIN,
  HIGHEST,
  LOWEST,

  // http://exslt.org/regular-expressions
  MATCH,
  REPLACE,
  TEST,

  // http://exslt.org/sets
  DIFFERENCE_,  // not DIFFERENCE to avoid a conflict with a winuser.h macro
  DISTINCT,
  HAS_SAME_NODE,
  INTERSECTION,
  LEADING,
  TRAILING,

  // http://exslt.org/strings
  CONCAT,
  SPLIT,
  TOKENIZE,

  _LIMIT,
};

struct txEXSLTFunctionDescriptor {
  int8_t mMinParams;
  int8_t mMaxParams;
  Expr::ResultType mReturnType;
  nsStaticAtom* mName;
  bool (*mCreator)(txEXSLTType, FunctionCall**);
  int32_t mNamespaceID;
};

static EnumeratedArray<txEXSLTType, txEXSLTFunctionDescriptor,
                       size_t(txEXSLTType::_LIMIT)>
    descriptTable;

class txEXSLTFunctionCall : public FunctionCall {
 public:
  explicit txEXSLTFunctionCall(txEXSLTType aType) : mType(aType) {}

  static bool Create(txEXSLTType aType, FunctionCall** aFunction) {
    *aFunction = new txEXSLTFunctionCall(aType);
    return true;
  }

  TX_DECL_FUNCTION

 private:
  txEXSLTType mType;
};

class txEXSLTRegExFunctionCall : public FunctionCall {
 public:
  explicit txEXSLTRegExFunctionCall(txEXSLTType aType) : mType(aType) {}

  static bool Create(txEXSLTType aType, FunctionCall** aFunction) {
    *aFunction = new txEXSLTRegExFunctionCall(aType);
    return true;
  }

  TX_DECL_FUNCTION

 private:
  txEXSLTType mType;
};

nsresult txEXSLTFunctionCall::evaluate(txIEvalContext* aContext,
                                       txAExprResult** aResult) {
  *aResult = nullptr;
  if (!requireParams(descriptTable[mType].mMinParams,
                     descriptTable[mType].mMaxParams, aContext)) {
    return NS_ERROR_XPATH_BAD_ARGUMENT_COUNT;
  }

  nsresult rv = NS_OK;
  switch (mType) {
    case txEXSLTType::NODE_SET: {
      RefPtr<txAExprResult> exprResult;
      rv = mParams[0]->evaluate(aContext, getter_AddRefs(exprResult));
      NS_ENSURE_SUCCESS(rv, rv);

      if (exprResult->getResultType() == txAExprResult::NODESET) {
        exprResult.forget(aResult);
      } else {
        RefPtr<txNodeSet> resultSet;
        rv = aContext->recycler()->getNodeSet(getter_AddRefs(resultSet));
        NS_ENSURE_SUCCESS(rv, rv);

        if (exprResult->getResultType() ==
            txAExprResult::RESULT_TREE_FRAGMENT) {
          txResultTreeFragment* rtf =
              static_cast<txResultTreeFragment*>(exprResult.get());

          const txXPathNode* node = rtf->getNode();
          if (!node) {
            rv = convertRtfToNode(aContext, rtf);
            NS_ENSURE_SUCCESS(rv, rv);

            node = rtf->getNode();
          }

          resultSet->append(*node);
        } else {
          nsAutoString value;
          exprResult->stringValue(value);

          UniquePtr<txXPathNode> node;
          rv = createTextNode(aContext, value, getter_Transfers(node));
          NS_ENSURE_SUCCESS(rv, rv);

          resultSet->append(*node);
        }

        NS_ADDREF(*aResult = resultSet);
      }

      return NS_OK;
    }
    case txEXSLTType::OBJECT_TYPE: {
      RefPtr<txAExprResult> exprResult;
      nsresult rv = mParams[0]->evaluate(aContext, getter_AddRefs(exprResult));
      NS_ENSURE_SUCCESS(rv, rv);

      RefPtr<StringResult> strRes;
      rv = aContext->recycler()->getStringResult(getter_AddRefs(strRes));
      NS_ENSURE_SUCCESS(rv, rv);

      AppendASCIItoUTF16(MakeStringSpan(sTypes[exprResult->getResultType()]),
                         strRes->mValue);

      NS_ADDREF(*aResult = strRes);

      return NS_OK;
    }
    case txEXSLTType::DIFFERENCE_:
    case txEXSLTType::INTERSECTION: {
      RefPtr<txNodeSet> nodes1;
      rv = evaluateToNodeSet(mParams[0], aContext, getter_AddRefs(nodes1));
      NS_ENSURE_SUCCESS(rv, rv);

      RefPtr<txNodeSet> nodes2;
      rv = evaluateToNodeSet(mParams[1], aContext, getter_AddRefs(nodes2));
      NS_ENSURE_SUCCESS(rv, rv);

      RefPtr<txNodeSet> resultSet;
      rv = aContext->recycler()->getNodeSet(getter_AddRefs(resultSet));
      NS_ENSURE_SUCCESS(rv, rv);

      bool insertOnFound = mType == txEXSLTType::INTERSECTION;

      int32_t searchPos = 0;
      int32_t i, len = nodes1->size();
      for (i = 0; i < len; ++i) {
        const txXPathNode& node = nodes1->get(i);
        int32_t foundPos = nodes2->indexOf(node, searchPos);
        if (foundPos >= 0) {
          searchPos = foundPos + 1;
        }

        if ((foundPos >= 0) == insertOnFound) {
          rv = resultSet->append(node);
          NS_ENSURE_SUCCESS(rv, rv);
        }
      }

      NS_ADDREF(*aResult = resultSet);

      return NS_OK;
    }
    case txEXSLTType::DISTINCT: {
      RefPtr<txNodeSet> nodes;
      rv = evaluateToNodeSet(mParams[0], aContext, getter_AddRefs(nodes));
      NS_ENSURE_SUCCESS(rv, rv);

      RefPtr<txNodeSet> resultSet;
      rv = aContext->recycler()->getNodeSet(getter_AddRefs(resultSet));
      NS_ENSURE_SUCCESS(rv, rv);

      nsTHashSet<nsString> hash;

      int32_t i, len = nodes->size();
      for (i = 0; i < len; ++i) {
        nsAutoString str;
        const txXPathNode& node = nodes->get(i);
        txXPathNodeUtils::appendNodeValue(node, str);
        if (hash.EnsureInserted(str)) {
          rv = resultSet->append(node);
          NS_ENSURE_SUCCESS(rv, rv);
        }
      }

      NS_ADDREF(*aResult = resultSet);

      return NS_OK;
    }
    case txEXSLTType::HAS_SAME_NODE: {
      RefPtr<txNodeSet> nodes1;
      rv = evaluateToNodeSet(mParams[0], aContext, getter_AddRefs(nodes1));
      NS_ENSURE_SUCCESS(rv, rv);

      RefPtr<txNodeSet> nodes2;
      rv = evaluateToNodeSet(mParams[1], aContext, getter_AddRefs(nodes2));
      NS_ENSURE_SUCCESS(rv, rv);

      bool found = false;
      int32_t i, len = nodes1->size();
      for (i = 0; i < len; ++i) {
        if (nodes2->contains(nodes1->get(i))) {
          found = true;
          break;
        }
      }

      aContext->recycler()->getBoolResult(found, aResult);

      return NS_OK;
    }
    case txEXSLTType::LEADING:
    case txEXSLTType::TRAILING: {
      RefPtr<txNodeSet> nodes1;
      rv = evaluateToNodeSet(mParams[0], aContext, getter_AddRefs(nodes1));
      NS_ENSURE_SUCCESS(rv, rv);

      RefPtr<txNodeSet> nodes2;
      rv = evaluateToNodeSet(mParams[1], aContext, getter_AddRefs(nodes2));
      NS_ENSURE_SUCCESS(rv, rv);

      if (nodes2->isEmpty()) {
        *aResult = nodes1;
        NS_ADDREF(*aResult);

        return NS_OK;
      }

      RefPtr<txNodeSet> resultSet;
      rv = aContext->recycler()->getNodeSet(getter_AddRefs(resultSet));
      NS_ENSURE_SUCCESS(rv, rv);

      int32_t end = nodes1->indexOf(nodes2->get(0));
      if (end >= 0) {
        int32_t i = 0;
        if (mType == txEXSLTType::TRAILING) {
          i = end + 1;
          end = nodes1->size();
        }
        for (; i < end; ++i) {
          rv = resultSet->append(nodes1->get(i));
          NS_ENSURE_SUCCESS(rv, rv);
        }
      }

      NS_ADDREF(*aResult = resultSet);

      return NS_OK;
    }
    case txEXSLTType::CONCAT: {
      RefPtr<txNodeSet> nodes;
      rv = evaluateToNodeSet(mParams[0], aContext, getter_AddRefs(nodes));
      NS_ENSURE_SUCCESS(rv, rv);

      nsAutoString str;
      int32_t i, len = nodes->size();
      for (i = 0; i < len; ++i) {
        txXPathNodeUtils::appendNodeValue(nodes->get(i), str);
      }

      return aContext->recycler()->getStringResult(str, aResult);
    }
    case txEXSLTType::SPLIT:
    case txEXSLTType::TOKENIZE: {
      // Evaluate parameters
      nsAutoString string;
      rv = mParams[0]->evaluateToString(aContext, string);
      NS_ENSURE_SUCCESS(rv, rv);

      nsAutoString pattern;
      if (mParams.Length() == 2) {
        rv = mParams[1]->evaluateToString(aContext, pattern);
        NS_ENSURE_SUCCESS(rv, rv);
      } else if (mType == txEXSLTType::SPLIT) {
        pattern.Assign(' ');
      } else {
        pattern.AssignLiteral("\t\r\n ");
      }

      // Set up holders for the result
      uint32_t sourceDoc = getSourceDocument(aContext);
      NS_ENSURE_STATE(sourceDoc);

      uint32_t docFrag = newFragment(sourceDoc);

      RefPtr<txNodeSet> resultSet;
      rv = aContext->recycler()->getNodeSet(getter_AddRefs(resultSet));
      NS_ENSURE_SUCCESS(rv, rv);

      uint32_t tailIndex;

      // Start splitting
      if (pattern.IsEmpty()) {
        nsString::const_char_iterator start = string.BeginReading();
        nsString::const_char_iterator end = string.EndReading();
        for (; start < end; ++start) {
          rv = createAndAddToResult(nsGkAtoms::token,
                                    Substring(start, start + 1), resultSet,
                                    docFrag);
          NS_ENSURE_SUCCESS(rv, rv);
        }

        tailIndex = string.Length();
      } else if (mType == txEXSLTType::SPLIT) {
        nsAString::const_iterator strStart, strEnd;
        string.BeginReading(strStart);
        string.EndReading(strEnd);
        nsAString::const_iterator start = strStart, end = strEnd;

        while (FindInReadable(pattern, start, end)) {
          if (start != strStart) {
            rv = createAndAddToResult(nsGkAtoms::token,
                                      Substring(strStart, start), resultSet,
                                      docFrag);
            NS_ENSURE_SUCCESS(rv, rv);
          }
          strStart = start = end;
          end = strEnd;
        }

        tailIndex = strStart - string.get();
      } else {
        int32_t found, start = 0;
        while ((found = string.FindCharInSet(pattern, start)) != kNotFound) {
          if (found != start) {
            rv = createAndAddToResult(nsGkAtoms::token,
                                      Substring(string, start, found - start),
                                      resultSet, docFrag);
            NS_ENSURE_SUCCESS(rv, rv);
          }
          start = found + 1;
        }

        tailIndex = start;
      }

      // Add tail if needed
      if (tailIndex != (uint32_t)string.Length()) {
        rv = createAndAddToResult(
            nsGkAtoms::token, Substring(string, tailIndex), resultSet, docFrag);
        NS_ENSURE_SUCCESS(rv, rv);
      }

      NS_ADDREF(*aResult = resultSet);

      return NS_OK;
    }
    case txEXSLTType::MAX:
    case txEXSLTType::MIN: {
      RefPtr<txNodeSet> nodes;
      rv = evaluateToNodeSet(mParams[0], aContext, getter_AddRefs(nodes));
      NS_ENSURE_SUCCESS(rv, rv);

      if (nodes->isEmpty()) {
        return aContext->recycler()->getNumberResult(UnspecifiedNaN<double>(),
                                                     aResult);
      }

      bool findMax = mType == txEXSLTType::MAX;

      double res = findMax ? mozilla::NegativeInfinity<double>()
                           : mozilla::PositiveInfinity<double>();
      int32_t i, len = nodes->size();
      for (i = 0; i < len; ++i) {
        nsAutoString str;
        txXPathNodeUtils::appendNodeValue(nodes->get(i), str);
        double val = txDouble::toDouble(str);
        if (std::isnan(val)) {
          res = UnspecifiedNaN<double>();
          break;
        }

        if (findMax ? (val > res) : (val < res)) {
          res = val;
        }
      }

      return aContext->recycler()->getNumberResult(res, aResult);
    }
    case txEXSLTType::HIGHEST:
    case txEXSLTType::LOWEST: {
      RefPtr<txNodeSet> nodes;
      rv = evaluateToNodeSet(mParams[0], aContext, getter_AddRefs(nodes));
      NS_ENSURE_SUCCESS(rv, rv);

      if (nodes->isEmpty()) {
        NS_ADDREF(*aResult = nodes);

        return NS_OK;
      }

      RefPtr<txNodeSet> resultSet;
      rv = aContext->recycler()->getNodeSet(getter_AddRefs(resultSet));
      NS_ENSURE_SUCCESS(rv, rv);

      bool findMax = mType == txEXSLTType::HIGHEST;
      double res = findMax ? mozilla::NegativeInfinity<double>()
                           : mozilla::PositiveInfinity<double>();
      int32_t i, len = nodes->size();
      for (i = 0; i < len; ++i) {
        nsAutoString str;
        const txXPathNode& node = nodes->get(i);
        txXPathNodeUtils::appendNodeValue(node, str);
        double val = txDouble::toDouble(str);
        if (std::isnan(val)) {
          resultSet->clear();
          break;
        }
        if (findMax ? (val > res) : (val < res)) {
          resultSet->clear();
          res = val;
        }

        if (res == val) {
          rv = resultSet->append(node);
          NS_ENSURE_SUCCESS(rv, rv);
        }
      }

      NS_ADDREF(*aResult = resultSet);

      return NS_OK;
    }
    case txEXSLTType::DATE_TIME: {
      // http://exslt.org/date/functions/date-time/

      // mini-runtime: PR_Now and PR_ExplodeTime with PR_LocalTimeParameters (no fingerprinting
      // resistance), from the C library
      struct timeval now;
      gettimeofday(&now, nullptr);
      time_t secs = now.tv_sec;
      struct tm local;
      localtime_r(&secs, &local);
      struct {
        int32_t tm_year, tm_month, tm_mday, tm_hour, tm_min, tm_sec, tm_usec;
      } prtime = {local.tm_year + 1900, local.tm_mon, local.tm_mday, local.tm_hour,
                  local.tm_min, local.tm_sec, int32_t(now.tv_usec)};

      int32_t offset = int32_t(local.tm_gmtoff / 60);

      bool isneg = offset < 0;
      if (isneg) offset = -offset;

      StringResult* strRes;
      rv = aContext->recycler()->getStringResult(&strRes);
      NS_ENSURE_SUCCESS(rv, rv);

      // format: YYYY-MM-DDTTHH:MM:SS.sss+00:00
      char buf[64];
      snprintf(buf, sizeof(buf),
               "%04hd-%02" PRId32 "-%02" PRId32 "T%02" PRId32
               ":%02" PRId32 ":%02" PRId32 ".%03" PRId32
               "%c%02" PRId32 ":%02" PRId32,
               (short)prtime.tm_year, prtime.tm_month + 1, prtime.tm_mday,
               prtime.tm_hour, prtime.tm_min, prtime.tm_sec,
               prtime.tm_usec / 10000, isneg ? '-' : '+',
               offset / 60, offset % 60);
      CopyASCIItoUTF16(buf, strRes->mValue);

      *aResult = strRes;

      return NS_OK;
    }
    default: {
      aContext->receiveError(u"Internal error"_ns, NS_ERROR_UNEXPECTED);
      return NS_ERROR_UNEXPECTED;
    }
  }

  MOZ_ASSERT_UNREACHABLE("Missing return?");
  return NS_ERROR_UNEXPECTED;
}

Expr::ResultType txEXSLTFunctionCall::getReturnType() {
  return descriptTable[mType].mReturnType;
}

bool txEXSLTFunctionCall::isSensitiveTo(ContextSensitivity aContext) {
  if (mType == txEXSLTType::NODE_SET || mType == txEXSLTType::SPLIT ||
      mType == txEXSLTType::TOKENIZE || mType == txEXSLTType::DATE_TIME) {
    return (aContext & PRIVATE_CONTEXT) || argsSensitiveTo(aContext);
  }
  return argsSensitiveTo(aContext);
}

#ifdef TX_TO_STRING
void txEXSLTFunctionCall::appendName(nsAString& aDest) {
  aDest.Append(descriptTable[mType].mName->GetUTF16String());
}
#endif

nsresult txEXSLTRegExFunctionCall::evaluate(txIEvalContext* aContext,
                                            txAExprResult** aResult) {
  *aResult = nullptr;
  if (!requireParams(descriptTable[mType].mMinParams,
                     descriptTable[mType].mMaxParams, aContext)) {
    return NS_ERROR_XPATH_BAD_ARGUMENT_COUNT;
  }

  nsAutoString string;
  nsresult rv = mParams[0]->evaluateToString(aContext, string);
  NS_ENSURE_SUCCESS(rv, rv);

  nsAutoString regex;
  rv = mParams[1]->evaluateToString(aContext, regex);
  NS_ENSURE_SUCCESS(rv, rv);

  nsAutoString flags;
  if (mParams.Length() >= 3) {
    rv = mParams[2]->evaluateToString(aContext, flags);
    NS_ENSURE_SUCCESS(rv, rv);
  }

  // mini-runtime: txEXSLTRegExFunctions.sys.mjs runs in the runtime's JS (the hook); what it throws
  // (a regular expression that does not compile) is XPConnect's error for a JS exception
  extern const mrt_xslt::Hooks* TX_CurrentHooks();
  const mrt_xslt::Hooks* hooks = TX_CurrentHooks();
  NS_ENSURE_TRUE(hooks && hooks->mRegExp, NS_ERROR_FAILURE);
  const nsresult NS_ERROR_XPC_JAVASCRIPT_ERROR_WITH_DETAILS = nsresult(0x80570021);
  std::vector<std::u16string> out;

  switch (mType) {
    case txEXSLTType::MATCH: {
      uint32_t sourceDoc = getSourceDocument(aContext);
      NS_ENSURE_STATE(sourceDoc);

      if (!hooks->mRegExp(hooks->mClosure, 0, string.mData, regex.mData, flags.mData, u"", out)) {
        return NS_ERROR_XPC_JAVASCRIPT_ERROR_WITH_DETAILS;
      }
      // match(): a fragment of the source document with a <match> per match
      uint32_t docFrag = newFragment(sourceDoc);
      RefPtr<txNodeSet> dummySet;
      rv = aContext->recycler()->getNodeSet(getter_AddRefs(dummySet));
      NS_ENSURE_SUCCESS(rv, rv);
      for (const std::u16string& match : out) {
        rv = createAndAddToResult(nsGkAtoms::match, nsAString(match), dummySet, docFrag);
        NS_ENSURE_SUCCESS(rv, rv);
      }

      RefPtr<txNodeSet> resultSet;
      rv = aContext->recycler()->getNodeSet(getter_AddRefs(resultSet));
      NS_ENSURE_SUCCESS(rv, rv);

      for (uint32_t result = mrt_dom_link(host(), docFrag, 1); result;
           result = mrt_dom_link(host(), result, 3)) {
        rv = resultSet->add(xpathNode(result));
        NS_ENSURE_SUCCESS(rv, rv);
      }

      resultSet.forget(aResult);

      return NS_OK;
    }
    case txEXSLTType::REPLACE: {
      nsAutoString replace;
      rv = mParams[3]->evaluateToString(aContext, replace);
      NS_ENSURE_SUCCESS(rv, rv);

      if (!hooks->mRegExp(hooks->mClosure, 1, string.mData, regex.mData, flags.mData, replace.mData, out) ||
          out.empty()) {
        return NS_ERROR_XPC_JAVASCRIPT_ERROR_WITH_DETAILS;
      }
      nsAutoString result(out[0]);

      rv = aContext->recycler()->getStringResult(result, aResult);
      NS_ENSURE_SUCCESS(rv, rv);

      return NS_OK;
    }
    case txEXSLTType::TEST: {
      if (!hooks->mRegExp(hooks->mClosure, 2, string.mData, regex.mData, flags.mData, u"", out)) {
        return NS_ERROR_XPC_JAVASCRIPT_ERROR_WITH_DETAILS;
      }
      bool result = !out.empty();

      aContext->recycler()->getBoolResult(result, aResult);

      return NS_OK;
    }
    default: {
      aContext->receiveError(u"Internal error"_ns, NS_ERROR_UNEXPECTED);
      return NS_ERROR_UNEXPECTED;
    }
  }

  MOZ_ASSERT_UNREACHABLE("Missing return?");
  return NS_ERROR_UNEXPECTED;
}

Expr::ResultType txEXSLTRegExFunctionCall::getReturnType() {
  return descriptTable[mType].mReturnType;
}

bool txEXSLTRegExFunctionCall::isSensitiveTo(ContextSensitivity aContext) {
  if (mType == txEXSLTType::MATCH) {
    return (aContext & PRIVATE_CONTEXT) || argsSensitiveTo(aContext);
  }
  return argsSensitiveTo(aContext);
}

#ifdef TX_TO_STRING
void txEXSLTRegExFunctionCall::appendName(nsAString& aDest) {
  aDest.Append(descriptTable[mType].mName->GetUTF16String());
}
#endif

extern nsresult TX_ConstructEXSLTFunction(nsAtom* aName, int32_t aNamespaceID,
                                          txStylesheetCompilerState* aState,
                                          FunctionCall** aResult) {
  for (size_t n = 0; n < size_t(txEXSLTType::_LIMIT); ++n) {
    txEXSLTType i = txEXSLTType(n);
    const txEXSLTFunctionDescriptor& desc = descriptTable[i];
    if (aName == desc.mName && aNamespaceID == desc.mNamespaceID) {
      return desc.mCreator(i, aResult) ? NS_OK : NS_ERROR_FAILURE;
    }
  }

  return NS_ERROR_XPATH_UNKNOWN_FUNCTION;
}

extern bool TX_InitEXSLTFunction() {
  // mini-runtime: Gecko's EXSLT_FUNCS and EXSLT_FUNC macros (MOZ_FOR_EACH) written out
#define EXSLT_NS(NS)                                                        \
  nsid = txNamespaceManager::getNamespaceID(nsAString(NS));                 \
  if (nsid == kNameSpaceID_Unknown) {                                       \
    return false;                                                           \
  }
#define EXSLT_FUNC(CLASS, TYPE, MIN, MAX, RET, NAME) \
  descriptTable[txEXSLTType::TYPE] = {MIN, MAX, RET, NAME, CLASS::Create, nsid};
  int32_t nsid;

  EXSLT_NS(u"http://exslt.org/common")
  EXSLT_FUNC(txEXSLTFunctionCall, NODE_SET, 1, 1, Expr::NODESET_RESULT, nsGkAtoms::nodeSet)
  EXSLT_FUNC(txEXSLTFunctionCall, OBJECT_TYPE, 1, 1, Expr::STRING_RESULT, nsGkAtoms::objectType)

  EXSLT_NS(u"http://exslt.org/dates-and-times")
  EXSLT_FUNC(txEXSLTFunctionCall, DATE_TIME, 0, 0, Expr::STRING_RESULT, nsGkAtoms::dateTime)

  EXSLT_NS(u"http://exslt.org/math")
  EXSLT_FUNC(txEXSLTFunctionCall, MAX, 1, 1, Expr::NUMBER_RESULT, nsGkAtoms::max)
  EXSLT_FUNC(txEXSLTFunctionCall, MIN, 1, 1, Expr::NUMBER_RESULT, nsGkAtoms::min)
  EXSLT_FUNC(txEXSLTFunctionCall, HIGHEST, 1, 1, Expr::NODESET_RESULT, nsGkAtoms::highest)
  EXSLT_FUNC(txEXSLTFunctionCall, LOWEST, 1, 1, Expr::NODESET_RESULT, nsGkAtoms::lowest)

  EXSLT_NS(u"http://exslt.org/regular-expressions")
  EXSLT_FUNC(txEXSLTRegExFunctionCall, MATCH, 2, 3, Expr::NODESET_RESULT, nsGkAtoms::match)
  EXSLT_FUNC(txEXSLTRegExFunctionCall, REPLACE, 4, 4, Expr::STRING_RESULT, nsGkAtoms::replace)
  EXSLT_FUNC(txEXSLTRegExFunctionCall, TEST, 2, 3, Expr::BOOLEAN_RESULT, nsGkAtoms::test)

  EXSLT_NS(u"http://exslt.org/sets")
  EXSLT_FUNC(txEXSLTFunctionCall, DIFFERENCE_, 2, 2, Expr::NODESET_RESULT, nsGkAtoms::difference)
  EXSLT_FUNC(txEXSLTFunctionCall, DISTINCT, 1, 1, Expr::NODESET_RESULT, nsGkAtoms::distinct)
  EXSLT_FUNC(txEXSLTFunctionCall, HAS_SAME_NODE, 2, 2, Expr::BOOLEAN_RESULT, nsGkAtoms::hasSameNode)
  EXSLT_FUNC(txEXSLTFunctionCall, INTERSECTION, 2, 2, Expr::NODESET_RESULT, nsGkAtoms::intersection)
  EXSLT_FUNC(txEXSLTFunctionCall, LEADING, 2, 2, Expr::NODESET_RESULT, nsGkAtoms::leading)
  EXSLT_FUNC(txEXSLTFunctionCall, TRAILING, 2, 2, Expr::NODESET_RESULT, nsGkAtoms::trailing)

  EXSLT_NS(u"http://exslt.org/strings")
  EXSLT_FUNC(txEXSLTFunctionCall, CONCAT, 1, 1, Expr::STRING_RESULT, nsGkAtoms::concat)
  EXSLT_FUNC(txEXSLTFunctionCall, SPLIT, 1, 2, Expr::STRING_RESULT, nsGkAtoms::split)
  EXSLT_FUNC(txEXSLTFunctionCall, TOKENIZE, 1, 2, Expr::STRING_RESULT, nsGkAtoms::tokenize)

#undef EXSLT_NS
#undef EXSLT_FUNC

  return true;
}
