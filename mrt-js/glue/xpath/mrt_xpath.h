// What glue/mrt_js.cpp asks of Gecko's XPath engine (glue/xpath, PROVENANCE.md): Gecko's
// XPathEvaluator::CreateExpression and XPathExpression::EvaluateWithContext, without their
// bindings, which are in mrt_js.cpp and bridge.js. Plain C++ types only, so mrt_js.cpp needs none
// of the engine's Gecko shim.
#pragma once
#include <stdint.h>

#include <string>
#include <vector>

namespace mrt_xpath {

// The runtime's page state that the engine reads the DOM through (mrt_dom_*), per thread.
void* Host();
void SetHost(void* aHost);
std::string ToUTF8(const std::u16string& s);
// The base URI of the nodes of the current call (txXPathNodeUtils::getBaseURI): the document's URL
void SetBaseURI(const std::u16string& aURI);

struct Expression;  // a parsed expression (Gecko's XPathExpression's Expr), owned by the caller

// XPathNSResolver.lookupNamespaceURI, called while parsing: false for null (or a lookup that
// threw), else true with the URI in aURI. aPrefix null is a null prefix.
typedef bool (*ResolveNamespace)(void* aClosure, const std::u16string* aPrefix, std::u16string& aURI);

enum CompileError { COMPILE_OK = 0, COMPILE_SYNTAX = 1, COMPILE_NAMESPACE = 2 };
// XPathEvaluator::CreateExpression with an XPathNSResolver (aResolver null: none). aCaseSensitive
// is false for an HTML document.
Expression* Compile(const std::u16string& aExpression, ResolveNamespace aResolver, void* aClosure, bool aCaseSensitive,
                    CompileError* aError);
void Free(Expression* aExpression);

// txXPathNode: a node id, and for an attribute its index in the element's attribute list
struct Node {
  uint32_t mNode;
  uint32_t mIndex;
};
static const uint32_t kDocument = UINT32_MAX, kContent = UINT32_MAX - 1;

// XPathResult's result types (XPathResult.webidl)
enum ResultType {
  ANY_TYPE = 0,
  NUMBER_TYPE = 1,
  STRING_TYPE = 2,
  BOOLEAN_TYPE = 3,
  UNORDERED_NODE_ITERATOR_TYPE = 4,
  ORDERED_NODE_ITERATOR_TYPE = 5,
  UNORDERED_NODE_SNAPSHOT_TYPE = 6,
  ORDERED_NODE_SNAPSHOT_TYPE = 7,
  ANY_UNORDERED_NODE_TYPE = 8,
  FIRST_ORDERED_NODE_TYPE = 9
};

// XPathResult::SetExprResult's values: the result type, then the value for that type, or the nodes
// of a node-set in document order
struct Result {
  uint16_t mResultType = ANY_TYPE;
  bool mBooleanResult = false;
  double mNumberResult = 0;
  std::u16string mStringResult;
  std::vector<Node> mResultNodes;
};

// The error EvaluateWithContext throws: none, an nsresult of the engine (an XPCOM Exception), or
// TypeError "Result type mismatch".
struct EvaluateError {
  uint32_t mResult = 0;
  bool mTypeMismatch = false;
};
// XPathExpression::EvaluateWithContext from the type checks on: evaluates on aContext (a node the
// caller checked) as aType (at most FIRST_ORDERED_NODE_TYPE).
bool Evaluate(Expression* aExpression, Node aContext, uint16_t aType, Result& aResult, EvaluateError& aError);

}  // namespace mrt_xpath
