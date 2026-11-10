/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

// mini-runtime: Gecko's dom/xslt/xpath/txMozillaXPathTreeWalker.cpp (2839629039f3) over the arena
// DOM: an nsINode is a node id, its members are the mrt_dom_* accessors (src/host.rs). Function by
// function in Gecko's order; what Gecko asks of nsINode, Element and nsAttrName is in the "nsINode"
// section first. getBaseURI reads the base URI the glue set for the call (mrt_xpath::SetBaseURI):
// a node's base URI is its document's URL, which bridge.js holds.

#include <inttypes.h>
#include <stdio.h>

#include <string>

#include "../mrt_js.h"
#include "mrt_xpath.h"
#include "txXMLUtils.h"
#include "txXPathTreeWalker.h"

// ---- nsINode, Element and nsAttrName over mrt_dom ----

// mrt_dom's node kinds and flags (glue/mrt_js.cpp NodeKind, NodeFlag)
enum { KIND_DOCUMENT, KIND_ELEMENT, KIND_TEXT, KIND_COMMENT, KIND_DOCTYPE, KIND_FRAGMENT, KIND_SHADOW_ROOT };
enum { TEXT_CDATA = 1, COMMENT_PI = 1, DOC_XML = 1 };
enum { LINK_PARENT, LINK_FIRST, LINK_LAST, LINK_NEXT, LINK_PREV };
static const uint16_t ELEMENT_NODE = 1, ATTRIBUTE_NODE = 2, TEXT_NODE = 3, CDATA_SECTION_NODE = 4,
                      PROCESSING_INSTRUCTION_NODE = 7, COMMENT_NODE = 8, DOCUMENT_NODE = 9;

static thread_local void* sHost;
void* mrt_xpath::Host() { return sHost; }
void mrt_xpath::SetHost(void* aHost) { sHost = aHost; }

static std::u16string FromUTF8(const char* s, size_t len) {
  std::u16string out;
  out.reserve(len);
  for (size_t i = 0; i < len;) {
    uint32_t c = (unsigned char)s[i];
    size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    if (n > 1) {
      c &= 0x7F >> n;
      for (size_t k = 1; k < n && i + k < len; ++k) c = (c << 6) | ((unsigned char)s[i + k] & 0x3F);
    }
    i += n;
    if (c >= 0x10000) {
      c -= 0x10000;
      out.push_back(char16_t(0xD800 + (c >> 10)));
      out.push_back(char16_t(0xDC00 + (c & 0x3FF)));
    } else {
      out.push_back(char16_t(c));
    }
  }
  return out;
}
std::u16string txUTF8toUTF16(const std::string& s) { return FromUTF8(s.data(), s.size()); }
std::string txUTF16toUTF8(const std::u16string& s) { return mrt_xpath::ToUTF8(s); }
static thread_local std::u16string sBaseURI;
void mrt_xpath::SetBaseURI(const std::u16string& aURI) { sBaseURI = aURI; }
std::string mrt_xpath::ToUTF8(const std::u16string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    uint32_t c = s[i];
    if (c >= 0xD800 && c < 0xDC00 && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000) {
      c = 0x10000 + ((c - 0xD800) << 10) + (s[++i] - 0xDC00);
    } else if (c >= 0xD800 && c < 0xE000) {
      c = 0xFFFD;
    }
    if (c < 0x80) {
      out.push_back(char(c));
    } else if (c < 0x800) {
      out.push_back(char(0xC0 | (c >> 6)));
      out.push_back(char(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
      out.push_back(char(0xE0 | (c >> 12)));
      out.push_back(char(0x80 | ((c >> 6) & 0x3F)));
      out.push_back(char(0x80 | (c & 0x3F)));
    } else {
      out.push_back(char(0xF0 | (c >> 18)));
      out.push_back(char(0x80 | ((c >> 12) & 0x3F)));
      out.push_back(char(0x80 | ((c >> 6) & 0x3F)));
      out.push_back(char(0x80 | (c & 0x3F)));
    }
  }
  return out;
}

static int32_t Kind(uint32_t aNode) { return mrt_dom_kind(sHost, aNode); }
static uint32_t Link(uint32_t aNode, int32_t aWhich) { return mrt_dom_link(sHost, aNode, aWhich); }
// nsINode::GetParentNode, GetFirstChild, GetLastChild, GetNextSibling, GetPreviousSibling
static uint32_t GetParentNode(uint32_t aNode) { return Link(aNode, LINK_PARENT); }
static bool IsElement(uint32_t aNode) { return Kind(aNode) == KIND_ELEMENT; }
static bool IsDocument(uint32_t aNode) { return Kind(aNode) == KIND_DOCUMENT; }
// nsINode::NodeType (glue/mrt_js.cpp NodeTypeOf)
static uint16_t NodeType(uint32_t aNode) {
  static const uint16_t kTypes[] = {9, 1, 3, 8, 10, 11, 11};
  int32_t kind = Kind(aNode);
  if ((kind == KIND_TEXT || kind == KIND_COMMENT) &&
      (mrt_dom_node_flags(sHost, aNode) & (kind == KIND_TEXT ? TEXT_CDATA : COMMENT_PI))) {
    return kind == KIND_TEXT ? CDATA_SECTION_NODE : PROCESSING_INSTRUCTION_NODE;
  }
  return kind >= 0 && kind <= KIND_SHADOW_ROOT ? kTypes[kind] : 0;
}
// nsINode::SubtreeRoot: the document, the shadow root, or the root of a detached tree
uint32_t txXPathNode::RootOf(uint32_t aNode) {
  while (uint32_t parent = GetParentNode(aNode)) aNode = parent;
  return aNode;
}
// nsINode::GetUncomposedDoc: the document whose tree the node is in (not a shadow tree), or 0
static uint32_t GetUncomposedDoc(uint32_t aNode) {
  uint32_t root = txXPathNode::RootOf(aNode);
  return IsDocument(root) ? root : 0;
}
txXPathNode::OwnerDocument txXPathNode::OwnerDoc() const { return {mrt_dom_node_document(sHost, mNode)}; }
// Element::GetNameSpaceID, through the URI (the arena numbers namespaces its own way)
static int32_t ElementNameSpaceID(uint32_t aElement) {
  const char* s;
  size_t len;
  if (!mrt_dom_element_part(sHost, aElement, 0, &s, &len)) return kNameSpaceID_None;
  return nsNameSpaceManager::GetInstance()->IdOf(FromUTF8(s, len));
}
// nsINode::GetNameSpaceID: an element's; kNameSpaceID_None for other nodes
static int32_t GetNameSpaceID(uint32_t aNode) { return IsElement(aNode) ? ElementNameSpaceID(aNode) : kNameSpaceID_None; }
static bool IsHTMLElement(uint32_t aNode) { return IsElement(aNode) && GetNameSpaceID(aNode) == kNameSpaceID_XHTML; }
static bool IsInHTMLDocument(uint32_t aNode) {
  return !(mrt_dom_node_flags(sHost, mrt_dom_node_document(sHost, aNode)) & DOC_XML);
}
// an element's local name, or a ProcessingInstruction's target or a doctype's name
static std::u16string LocalName(uint32_t aNode) {
  const char* s;
  size_t len;
  mrt_dom_name(sHost, aNode, &s, &len);
  return FromUTF8(s, len);
}
// an element's prefix (null: nullptr)
static nsAtom* ElementPrefix(uint32_t aElement) {
  const char* s;
  size_t len;
  if (!mrt_dom_element_part(sHost, aElement, 1, &s, &len)) return nullptr;
  return txAtomize(FromUTF8(s, len));
}
// nsINode::NodeName for an element or a ProcessingInstruction (Element::NodeName: the qualified
// name, uppercased for an HTML element in an HTML document)
static std::u16string NodeName(uint32_t aNode) {
  if (!IsElement(aNode)) return LocalName(aNode);
  const char* s;
  size_t len;
  std::u16string name = mrt_dom_element_part(sHost, aNode, 2, &s, &len) ? FromUTF8(s, len) : LocalName(aNode);
  if (IsHTMLElement(aNode) && IsInHTMLDocument(aNode)) {
    for (char16_t& c : name) {
      if (c >= 'a' && c <= 'z') c -= 32;
    }
  }
  return name;
}

// nsAttrName at an index of an element: its namespace id, prefix, local name and value
struct txAttrName {
  int32_t mNamespaceID;
  nsAtom* mPrefix;
  nsAtom* mLocalName;
};
// Element::GetAttrNameAt: false past the last attribute
static bool GetAttrNameAt(uint32_t aElement, uint32_t aIndex, txAttrName& aName) {
  const char* s;
  size_t len;
  if (!mrt_dom_attr_part(sHost, aElement, aIndex, 2, &s, &len)) return false;
  aName.mLocalName = txAtomize(FromUTF8(s, len));
  aName.mPrefix = mrt_dom_attr_part(sHost, aElement, aIndex, 1, &s, &len) ? txAtomize(FromUTF8(s, len)) : nullptr;
  aName.mNamespaceID = mrt_dom_attr_part(sHost, aElement, aIndex, 0, &s, &len)
                           ? nsNameSpaceManager::GetInstance()->IdOf(FromUTF8(s, len))
                           : kNameSpaceID_None;
  return true;
}
static void GetAttrValueAt(uint32_t aElement, uint32_t aIndex, nsAString& aValue) {
  const char* s;
  size_t len;
  if (mrt_dom_attr_part(sHost, aElement, aIndex, 3, &s, &len)) aValue.mData = FromUTF8(s, len);
}
// Element::GetAttr(aNameSpaceID, aName, aResult)
static bool GetAttr(uint32_t aElement, int32_t aNSID, nsAtom* aLocalName, nsAString& aValue) {
  txAttrName name;
  for (uint32_t i = 0; GetAttrNameAt(aElement, i, name); ++i) {
    if (name.mLocalName == aLocalName && name.mNamespaceID == aNSID) {
      aValue.Truncate();
      GetAttrValueAt(aElement, i, aValue);
      return true;
    }
  }
  return false;
}
// CharacterData::AppendTextTo
static void AppendTextTo(uint32_t aNode, nsAString& aResult) {
  const char* s;
  size_t len;
  mrt_dom_text_content(sHost, aNode, &s, &len);
  aResult.mData += FromUTF8(s, len);
}
// nsContentUtils::AppendNodeTextContent(aNode, aDeep = true): the data of every Text descendant
static void AppendNodeTextContent(uint32_t aNode, nsAString& aResult) {
  if (Kind(aNode) == KIND_TEXT) {
    AppendTextTo(aNode, aResult);
    return;
  }
  for (uint32_t child = Link(aNode, LINK_FIRST); child; child = Link(child, LINK_NEXT)) {
    int32_t kind = Kind(child);
    if (kind == KIND_TEXT || kind == KIND_ELEMENT || kind == KIND_FRAGMENT) AppendNodeTextContent(child, aResult);
  }
}
// nsINode::ComputeIndexOf
static mozilla::Maybe<uint32_t> ComputeIndexOf(uint32_t aParent, uint32_t aChild) {
  if (GetParentNode(aChild) != aParent) return mozilla::Nothing();
  uint32_t i = 0;
  for (uint32_t n = Link(aChild, LINK_PREV); n; n = Link(n, LINK_PREV)) ++i;
  return mozilla::Some(i);
}

// ---- txMozillaXPathTreeWalker.cpp ----

txXPathTreeWalker::txXPathTreeWalker(const txXPathTreeWalker& aOther) = default;

txXPathTreeWalker::txXPathTreeWalker(const txXPathNode& aNode)
    : mPosition(aNode) {}

void txXPathTreeWalker::moveToRoot() {
  if (mPosition.isDocument()) {
    return;
  }

  uint32_t root = GetUncomposedDoc(mPosition.mNode);
  if (root) {
    mPosition.mIndex = txXPathNode::eDocument;
    mPosition.mNode = root;
  } else {
    uint32_t rootNode = mPosition.Root();

    mPosition.mIndex = txXPathNode::eContent;
    mPosition.mNode = rootNode;
  }
}

bool txXPathTreeWalker::moveToElementById(const nsAString& aID) {
  if (aID.IsEmpty()) {
    return false;
  }

  // Document::GetElementById, or nsContentUtils::MatchElementId on a disconnected subtree: the
  // first element in tree order below the root with this id
  uint32_t doc = GetUncomposedDoc(mPosition.mNode);
  uint32_t root = doc ? doc : mPosition.Root();
  std::string id = mrt_xpath::ToUTF8(aID.mData);
  uint32_t content = mrt_dom_get_element_by_id(sHost, root, id.data(), id.size());
  if (!content) {
    return false;
  }

  mPosition.mIndex = txXPathNode::eContent;
  mPosition.mNode = content;

  return true;
}

bool txXPathTreeWalker::moveToFirstAttribute() {
  if (!mPosition.isContent()) {
    return false;
  }

  return moveToValidAttribute(0);
}

bool txXPathTreeWalker::moveToNextAttribute() {
  // XXX an assertion should be enough here with the current code
  if (!mPosition.isAttribute()) {
    return false;
  }

  return moveToValidAttribute(mPosition.mIndex + 1);
}

bool txXPathTreeWalker::moveToValidAttribute(uint32_t aStartIndex) {
  if (!IsElement(mPosition.mNode)) {
    return false;
  }

  uint32_t element = mPosition.mNode;
  txAttrName name;
  for (uint32_t index = aStartIndex; GetAttrNameAt(element, index, name); ++index) {
    // We need to ignore XMLNS attributes.
    if (name.mNamespaceID != kNameSpaceID_XMLNS) {
      mPosition.mIndex = index;

      return true;
    }
  }
  return false;
}

bool txXPathTreeWalker::moveToNamedAttribute(nsAtom* aLocalName,
                                             int32_t aNSID) {
  if (!mPosition.isContent() || !IsElement(mPosition.mNode)) {
    return false;
  }

  uint32_t element = mPosition.mNode;
  txAttrName name;
  uint32_t i;
  for (i = 0; GetAttrNameAt(element, i, name); ++i) {
    if (name.mLocalName == aLocalName && name.mNamespaceID == aNSID) {
      mPosition.mIndex = i;

      return true;
    }
  }
  return false;
}

bool txXPathTreeWalker::moveToFirstChild() {
  if (mPosition.isAttribute()) {
    return false;
  }

  uint32_t child = Link(mPosition.mNode, LINK_FIRST);
  if (!child) {
    return false;
  }
  mPosition.mIndex = txXPathNode::eContent;
  mPosition.mNode = child;

  return true;
}

bool txXPathTreeWalker::moveToLastChild() {
  if (mPosition.isAttribute()) {
    return false;
  }

  uint32_t child = Link(mPosition.mNode, LINK_LAST);
  if (!child) {
    return false;
  }

  mPosition.mIndex = txXPathNode::eContent;
  mPosition.mNode = child;

  return true;
}

bool txXPathTreeWalker::moveToNextSibling() {
  if (!mPosition.isContent()) {
    return false;
  }

  uint32_t sibling = Link(mPosition.mNode, LINK_NEXT);
  if (!sibling) {
    return false;
  }

  mPosition.mNode = sibling;

  return true;
}

bool txXPathTreeWalker::moveToPreviousSibling() {
  if (!mPosition.isContent()) {
    return false;
  }

  uint32_t sibling = Link(mPosition.mNode, LINK_PREV);
  if (!sibling) {
    return false;
  }

  mPosition.mNode = sibling;

  return true;
}

bool txXPathTreeWalker::moveToParent() {
  if (mPosition.isDocument()) {
    return false;
  }

  if (mPosition.isAttribute()) {
    mPosition.mIndex = txXPathNode::eContent;

    return true;
  }

  uint32_t parent = GetParentNode(mPosition.mNode);
  if (!parent) {
    return false;
  }

  // nsINode::GetParent is the parent when it is content (not a document)
  mPosition.mIndex = !IsDocument(parent) ? txXPathNode::eContent
                                         : txXPathNode::eDocument;
  mPosition.mNode = parent;

  return true;
}

/* static */
bool txXPathNodeUtils::getAttr(const txXPathNode& aNode, nsAtom* aLocalName,
                               int32_t aNSID, nsAString& aValue) {
  if (aNode.isDocument() || aNode.isAttribute() ||
      !IsElement(aNode.mNode)) {
    return false;
  }

  return GetAttr(aNode.mNode, aNSID, aLocalName, aValue);
}

/* static */
already_AddRefed<nsAtom> txXPathNodeUtils::getLocalName(
    const txXPathNode& aNode) {
  if (aNode.isDocument()) {
    return already_AddRefed<nsAtom>();
  }

  if (aNode.isContent()) {
    if (IsElement(aNode.mNode)) {
      return already_AddRefed<nsAtom>(txAtomize(LocalName(aNode.mNode)));
    }

    if (NodeType(aNode.mNode) == PROCESSING_INSTRUCTION_NODE) {
      return already_AddRefed<nsAtom>(txAtomize(NodeName(aNode.mNode)));
    }

    return already_AddRefed<nsAtom>();
  }

  // This is an attribute node, so we necessarily come from an element.
  txAttrName name;
  GetAttrNameAt(aNode.mNode, aNode.mIndex, name);
  return already_AddRefed<nsAtom>(name.mLocalName);
}

nsAtom* txXPathNodeUtils::getPrefix(const txXPathNode& aNode) {
  if (aNode.isDocument()) {
    return nullptr;
  }

  if (aNode.isContent()) {
    // All other nsIContent node types but elements have a null prefix
    // which is what we want here.
    return IsElement(aNode.mNode) ? ElementPrefix(aNode.mNode) : nullptr;
  }

  txAttrName name;
  GetAttrNameAt(aNode.mNode, aNode.mIndex, name);
  return name.mPrefix;
}

/* static */
void txXPathNodeUtils::getLocalName(const txXPathNode& aNode,
                                    nsAString& aLocalName) {
  if (aNode.isDocument()) {
    aLocalName.Truncate();

    return;
  }

  if (aNode.isContent()) {
    if (IsElement(aNode.mNode)) {
      aLocalName.mData = LocalName(aNode.mNode);

      return;
    }

    if (NodeType(aNode.mNode) == PROCESSING_INSTRUCTION_NODE) {
      // PIs don't have a nodeinfo but do have a name
      aLocalName.mData = NodeName(aNode.mNode);

      return;
    }

    aLocalName.Truncate();

    return;
  }

  txAttrName name;
  GetAttrNameAt(aNode.mNode, aNode.mIndex, name);
  name.mLocalName->ToString(aLocalName);

  // Check for html (Gecko: an element in no namespace that is an HTML element, which no element
  // is; kept as Gecko has it)
  if (GetNameSpaceID(aNode.mNode) == kNameSpaceID_None &&
      IsHTMLElement(aNode.mNode)) {
    nsContentUtils::ASCIIToUpper(aLocalName);
  }
}

/* static */
void txXPathNodeUtils::getNodeName(const txXPathNode& aNode, nsAString& aName) {
  if (aNode.isDocument()) {
    aName.Truncate();

    return;
  }

  if (aNode.isContent()) {
    // Elements and PIs have a name
    if (IsElement(aNode.mNode) ||
        NodeType(aNode.mNode) == PROCESSING_INSTRUCTION_NODE) {
      aName.mData = NodeName(aNode.mNode);

      return;
    }

    aName.Truncate();

    return;
  }

  // nsAttrName::GetQualifiedName
  txAttrName name;
  GetAttrNameAt(aNode.mNode, aNode.mIndex, name);
  aName.Truncate();
  if (name.mPrefix) {
    aName.mData = name.mPrefix->String();
    aName.Append(char16_t(':'));
  }
  aName.mData += name.mLocalName->String();
}

/* static */
int32_t txXPathNodeUtils::getNamespaceID(const txXPathNode& aNode) {
  if (aNode.isDocument()) {
    return kNameSpaceID_None;
  }

  if (aNode.isContent()) {
    return GetNameSpaceID(aNode.mNode);
  }

  txAttrName name;
  GetAttrNameAt(aNode.mNode, aNode.mIndex, name);
  return name.mNamespaceID;
}

/* static */
void txXPathNodeUtils::getNamespaceURI(const txXPathNode& aNode,
                                       nsAString& aURI) {
  nsNameSpaceManager::GetInstance()->GetNameSpaceURI(getNamespaceID(aNode),
                                                     aURI);
}

/* static */
uint16_t txXPathNodeUtils::getNodeType(const txXPathNode& aNode) {
  if (aNode.isDocument()) {
    return DOCUMENT_NODE;
  }

  if (aNode.isContent()) {
    return NodeType(aNode.mNode);
  }

  return ATTRIBUTE_NODE;
}

/* static */
void txXPathNodeUtils::appendNodeValue(const txXPathNode& aNode,
                                       nsAString& aResult) {
  if (aNode.isAttribute()) {
    nsAutoString result;
    GetAttrValueAt(aNode.mNode, aNode.mIndex, result);
    aResult.Append(result);

    return;
  }

  int32_t kind = Kind(aNode.mNode);
  if (aNode.isDocument() || kind == KIND_ELEMENT || kind == KIND_FRAGMENT || kind == KIND_SHADOW_ROOT) {
    AppendNodeTextContent(aNode.mNode, aResult);

    return;
  }

  AppendTextTo(aNode.mNode, aResult);
}

/* static */
bool txXPathNodeUtils::isWhitespace(const txXPathNode& aNode) {
  // nsIContent::TextIsOnlyWhitespace
  nsAutoString text;
  AppendTextTo(aNode.mNode, text);
  for (char16_t c : text.mData) {
    if (!XMLUtils::isWhitespace(c)) return false;
  }
  return true;
}

/* static */
txXPathNode txXPathNodeUtils::getOwnerDocument(const txXPathNode& aNode) {
  return txXPathNode(aNode.OwnerDoc(), txXPathNode::eDocument);
}

const char gPrintfFmt[] = "id0x%" PRIxPTR;
const char gPrintfFmtAttr[] = "id0x%" PRIxPTR "-%010i";

/* static */
nsresult txXPathNodeUtils::getXSLTId(const txXPathNode& aNode,
                                     const txXPathNode& aBase,
                                     nsAString& aResult) {
  // mini-runtime: the difference of node ids, where Gecko has that of nsINode pointers
  uintptr_t nodeid = ((uintptr_t)aNode.mNode) - ((uintptr_t)aBase.mNode);
  char buf[64];
  if (!aNode.isAttribute()) {
    snprintf(buf, sizeof(buf), gPrintfFmt, nodeid);
  } else {
    snprintf(buf, sizeof(buf), gPrintfFmtAttr, nodeid, int(aNode.mIndex));
  }
  CopyASCIItoUTF16(buf, aResult);

  return NS_OK;
}

/* static */
nsresult txXPathNodeUtils::getBaseURI(const txXPathNode& aNode,
                                      nsAString& aURI) {
  aURI.mData = sBaseURI;
  return NS_OK;
}

/* static */
int txXPathNodeUtils::comparePosition(const txXPathNode& aNode,
                                      const txXPathNode& aOtherNode) {
  // First check for equal nodes or attribute-nodes on the same element.
  if (aNode.mNode == aOtherNode.mNode) {
    if (aNode.mIndex == aOtherNode.mIndex) {
      return 0;
    }

    if (aNode.isContent() ||
        (!aOtherNode.isContent() && aNode.mIndex < aOtherNode.mIndex)) {
      return -1;
    }

    return 1;
  }

  // Get document for both nodes.
  uint32_t document = GetUncomposedDoc(aNode.mNode);
  uint32_t otherDocument = GetUncomposedDoc(aOtherNode.mNode);

  // If the nodes have different current documents, compare the document
  // pointers (here the ids).
  if (document != otherDocument) {
    return document < otherDocument ? -1 : 1;
  }

  // Now either both nodes are in orphan trees, or they are both in the
  // same tree.

  // Get parents up the tree.
  std::vector<uint32_t> parents, otherParents;
  uint32_t node = aNode.mNode;
  uint32_t otherNode = aOtherNode.mNode;
  uint32_t parent;
  uint32_t otherParent;
  while (node && otherNode) {
    parent = GetParentNode(node);
    otherParent = GetParentNode(otherNode);

    // Hopefully this is a common case.
    if (parent == otherParent) {
      if (!parent) {
        // Both node and otherNode are root nodes in respective orphan
        // tree.
        return node < otherNode ? -1 : 1;
      }

      const mozilla::Maybe<uint32_t> indexOfNode = ComputeIndexOf(parent, node);
      const mozilla::Maybe<uint32_t> indexOfOtherNode = ComputeIndexOf(parent, otherNode);
      if (MOZ_LIKELY(indexOfNode.has_value() && indexOfOtherNode.has_value())) {
        return *indexOfNode < *indexOfOtherNode ? -1 : 1;
      }
      // XXX Keep the odd traditional behavior for now.
      return !indexOfNode.has_value() && indexOfOtherNode.has_value() ? -1 : 1;
    }

    parents.push_back(node);
    otherParents.push_back(otherNode);
    node = parent;
    otherNode = otherParent;
  }

  while (node) {
    parents.push_back(node);
    node = GetParentNode(node);
  }
  while (otherNode) {
    otherParents.push_back(otherNode);
    otherNode = GetParentNode(otherNode);
  }

  // Walk back down along the parent-chains until we find where they split.
  int32_t total = int32_t(parents.size()) - 1;
  int32_t otherTotal = int32_t(otherParents.size()) - 1;

  int32_t lastIndex = std::min(total, otherTotal);
  int32_t i;
  parent = 0;
  for (i = 0; i <= lastIndex; ++i) {
    node = parents[total - i];
    otherNode = otherParents[otherTotal - i];
    if (node != otherNode) {
      if (!parent) {
        // The two nodes are in different orphan subtrees.
        return node < otherNode ? -1 : 1;
      }

      const mozilla::Maybe<uint32_t> index = ComputeIndexOf(parent, node);
      const mozilla::Maybe<uint32_t> otherIndex = ComputeIndexOf(parent, otherNode);
      if (MOZ_LIKELY(index.has_value() && otherIndex.has_value())) {
        return *index < *otherIndex ? -1 : 1;
      }
      // XXX Keep the odd traditional behavior for now.
      return !index.has_value() && otherIndex.has_value() ? -1 : 1;
    }

    parent = node;
  }

  // One node is a descendant of the other. The one with the shortest
  // parent-chain is first in the document.
  return total < otherTotal ? -1 : 1;
}

/* static */
// mini-runtime: Element::GetID, the element's id attribute as an atom (null when it is absent
// or empty)
nsAtom* nsIContent::GetID() const {
  nsAutoString id;
  if (!GetAttr(mNode, kNameSpaceID_None, txAtomize(u"id"), id) || id.IsEmpty()) return nullptr;
  return txAtomize(id.mData);
}

/* static */
nsIContent* txXPathNativeNode::getContent(const txXPathNode& aNode) {
  static thread_local nsIContent sContent;
  sContent.mNode = aNode.mNode;
  return &sContent;
}

mozilla::Maybe<txXPathNode> txXPathNativeNode::createXPathNode(uint32_t aNode) {
  // (an Attr is made by the glue: txXPathNode(element, index), mrt_xpath::Evaluate)
  uint32_t index;
  if (NodeType(aNode) == DOCUMENT_NODE) {
    index = txXPathNode::eDocument;
  } else {
    index = txXPathNode::eContent;
  }

  return mozilla::Some(txXPathNode(aNode, index));
}

// ---- txXPathTreeWalker.h's inline functions that read nsIContent ----

/* static */
int32_t txXPathNodeUtils::getUniqueIdentifier(const txXPathNode& aNode) {
  return int32_t(aNode.mNode);
}

/* static */
bool txXPathNodeUtils::localNameEquals(const txXPathNode& aNode,
                                       nsAtom* aLocalName) {
  RefPtr<nsAtom> localName = txXPathNodeUtils::getLocalName(aNode);

  return localName == aLocalName;
}

/* static */
bool txXPathNodeUtils::isRoot(const txXPathNode& aNode) {
  return !aNode.isAttribute() && !GetParentNode(aNode.mNode);
}

/* static */
bool txXPathNodeUtils::isElement(const txXPathNode& aNode) {
  return aNode.isContent() && IsElement(aNode.mNode);
}

/* static */
bool txXPathNodeUtils::isProcessingInstruction(const txXPathNode& aNode) {
  return aNode.isContent() && NodeType(aNode.mNode) == PROCESSING_INSTRUCTION_NODE;
}

/* static */
bool txXPathNodeUtils::isComment(const txXPathNode& aNode) {
  return aNode.isContent() && NodeType(aNode.mNode) == COMMENT_NODE;
}

/* static */
bool txXPathNodeUtils::isText(const txXPathNode& aNode) {
  return aNode.isContent() && Kind(aNode.mNode) == KIND_TEXT;
}

/* static */
bool txXPathNodeUtils::isHTMLElementInHTMLDocument(const txXPathNode& aNode) {
  if (!aNode.isContent()) {
    return false;
  }
  return IsHTMLElement(aNode.mNode) && IsInHTMLDocument(aNode.mNode);
}
