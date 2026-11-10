/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

// mini-runtime: Gecko's txXPathNode.h with the node as an arena node id (mrt_dom) instead of an
// nsCOMPtr<nsINode> (PROVENANCE.md). 0 is no node.

#ifndef txXPathNode_h_
#define txXPathNode_h_

#include "mrt_gecko_shim.h"

// mini-runtime: nsINode's node type constants (Gecko: using txXPathNodeType = nsINode)
struct txXPathNodeType {
  enum : uint16_t {
    ELEMENT_NODE = 1,
    ATTRIBUTE_NODE = 2,
    TEXT_NODE = 3,
    CDATA_SECTION_NODE = 4,
    PROCESSING_INSTRUCTION_NODE = 7,
    COMMENT_NODE = 8,
    DOCUMENT_NODE = 9,
    DOCUMENT_TYPE_NODE = 10,
    DOCUMENT_FRAGMENT_NODE = 11
  };
};

/**
 * txXPathNode represents a node in XPath's data model (which is a bit different
 * from the DOM's). While XPath 1.0 has 7 node types, we essentially deal with 3
 * kinds: a document node, any other node type that is backed by an
 * implementation of nsIContent in Gecko, and attribute nodes. Attribute nodes
 * are stored as their owner element and an index into that element's
 * attribute list.
 */
class txXPathNode {
 public:
  txXPathNode(const txXPathNode& aNode)
      : mNode(aNode.mNode), mIndex(aNode.mIndex) {}
  txXPathNode(txXPathNode&& aNode) : mNode(aNode.mNode), mIndex(aNode.mIndex) {}
  txXPathNode& operator=(txXPathNode&& aOther) = default;
  txXPathNode& operator=(const txXPathNode& aOther) = default;
  bool operator==(const txXPathNode& aNode) const;
  bool operator!=(const txXPathNode& aNode) const { return !(*this == aNode); }
  ~txXPathNode() = default;

  // the node's document (nsINode::OwnerDoc): its id, and through -> what XSLT asks of the
  // Document (mrt_gecko_shim.h)
  struct OwnerDocument {
    uint32_t mId;
    operator uint32_t() const { return mId; }
    const mozilla::dom::Document* operator->() const {
      static const mozilla::dom::Document sDocument;
      return &sDocument;
    }
  };
  OwnerDocument OwnerDoc() const;

  enum PositionType : uint32_t {
    eDocument = UINT32_MAX,
    eContent = eDocument - 1
  };

  // mini-runtime: the node as the runtime's id and attribute index, for the glue
  uint32_t NodeId() const { return mNode; }
  uint32_t Index() const { return mIndex; }
  txXPathNode(uint32_t aNode, uint32_t aIndex) : mNode(aNode), mIndex(aIndex) {}
  // nsINode::SubtreeRoot (txMrtXPathTreeWalker.cpp)
  static uint32_t RootOf(uint32_t aNode);

 private:
  friend class txXPathNativeNode;
  friend class txXPathNodeUtils;
  friend class txXPathTreeWalker;

  uint32_t Root() const { return RootOf(mNode); }

  bool isDocument() const { return mIndex == eDocument; }
  bool isContent() const { return mIndex == eContent; }
  bool isAttribute() const { return mIndex != eDocument && mIndex != eContent; }

  uint32_t mNode;
  uint32_t mIndex;
};

class txNamespaceManager {
 public:
  static int32_t getNamespaceID(const nsAString& aNamespaceURI);
  static nsresult getNamespaceURI(const int32_t aID, nsAString& aResult);
};

/* static */
inline int32_t txNamespaceManager::getNamespaceID(
    const nsAString& aNamespaceURI) {
  int32_t namespaceID = kNameSpaceID_Unknown;
  nsNameSpaceManager::GetInstance()->RegisterNameSpace(aNamespaceURI,
                                                       namespaceID);
  return namespaceID;
}

/* static */
inline nsresult txNamespaceManager::getNamespaceURI(const int32_t aID,
                                                    nsAString& aResult) {
  return nsNameSpaceManager::GetInstance()->GetNameSpaceURI(aID, aResult);
}

inline bool txXPathNode::operator==(const txXPathNode& aNode) const {
  return mIndex == aNode.mIndex && mNode == aNode.mNode;
}

#endif /* txXPathNode_h_ */
