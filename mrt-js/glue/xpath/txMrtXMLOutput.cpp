/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

// mini-runtime: Gecko's dom/xslt/xslt/txMozillaXMLOutput.cpp and txMozillaTextOutput.cpp
// (2839629039f3) over the arena DOM: function by function in Gecko's order, a node is a node id,
// what Gecko asks of Document, Element and nsINode is in the "DOM" section first (mrt_dom_*,
// glue/mrt_js.h). Left out with txTransformNotifier (no transform observer here): the script
// loader's deferring and the style sheets' updates, which only a displayed result document has.
// The result document's XML declaration is not kept (the arena has none).

#include "txMrtXMLOutput.h"

#include <algorithm>

#include "../mrt_js.h"
#include "mrt_xpath.h"
#include "txLog.h"
#include "txStringUtils.h"
#include "txXMLUtils.h"

using namespace mozilla;

// ---- DOM: Document, Element and nsINode over mrt_dom ----

namespace {

enum { KIND_DOCUMENT, KIND_ELEMENT };
enum { DOC_XML = 1, DOC_XML_INTERFACE = 16 };
enum { CT_HTML = 0, CT_XML = 2, CT_XHTML = 4, CT_SVG = 6 };
enum { LINK_PARENT = 0, LINK_FIRST = 1, LINK_NEXT = 3 };
// nsIFrame.h's MAX_REFLOW_DEPTH (txMozillaXMLOutput's limit on the tree depth): smaller on Android
#if defined(__ANDROID__)
const uint32_t MAX_REFLOW_DEPTH = 585;
#else
const uint32_t MAX_REFLOW_DEPTH = 1026;
#endif

void* Host() { return mrt_xpath::Host(); }
std::string U8(const nsAString& s) { return mrt_xpath::ToUTF8(s.mData); }
std::string U8(nsAtom* a) { return a ? mrt_xpath::ToUTF8(a->String()) : std::string(); }
std::string NamespaceURI(int32_t aNsID) {
  nsAutoString uri;
  nsNameSpaceManager::GetInstance()->GetNameSpaceURI(aNsID, uri);
  return U8(uri);
}

// The node belongs to document aDocument (its node document; a new node's is the page's).
uint32_t OwnedBy(uint32_t aDocument, uint32_t aNode) {
  if (aNode && aDocument && aDocument != 1) mrt_dom_set_node_document(Host(), aNode, aDocument);
  return aNode;
}
uint32_t OwnerDoc(uint32_t aNode) {
  return mrt_dom_kind(Host(), aNode) == KIND_DOCUMENT ? aNode : mrt_dom_node_document(Host(), aNode);
}
bool IsHTMLDocument(uint32_t aDocument) { return !(mrt_dom_node_flags(Host(), aDocument) & DOC_XML); }
uint32_t GetParentNode(uint32_t aNode) { return mrt_dom_link(Host(), aNode, LINK_PARENT); }
uint32_t GetFirstChild(uint32_t aNode) { return mrt_dom_link(Host(), aNode, LINK_FIRST); }
uint32_t GetNextSibling(uint32_t aNode) { return mrt_dom_link(Host(), aNode, LINK_NEXT); }
bool IsElement(uint32_t aNode) { return mrt_dom_kind(Host(), aNode) == KIND_ELEMENT; }
bool IsDoctype(uint32_t aNode) { return mrt_dom_kind(Host(), aNode) == 4; }

// NS_NewElement: an element of document aDocument with this name; an HTML element as the parser
// makes it
uint32_t NewElement(uint32_t aDocument, nsAtom* aPrefix, nsAtom* aLocalName, int32_t aNsID) {
  std::string local = U8(aLocalName), prefix = U8(aPrefix);
  uint32_t id;
  if (aNsID == kNameSpaceID_XHTML) {
    id = mrt_dom_create_element(Host(), local.data(), local.size());
    if (aPrefix) mrt_dom_set_element_prefix(Host(), id, prefix.data(), prefix.size());
  } else {
    std::string ns = NamespaceURI(aNsID);
    id = mrt_dom_create_element_qualified(Host(), ns.data(), ns.size(), prefix.data(), aPrefix ? prefix.size() : SIZE_MAX,
                                          local.data(), local.size());
  }
  return OwnedBy(aDocument, id);
}
bool IsHTMLElement(uint32_t aNode, nsAtom* aName = nullptr) {
  if (!IsElement(aNode)) return false;
  const char* s;
  size_t len;
  if (!mrt_dom_element_part(Host(), aNode, 0, &s, &len) || std::string(s, len) != "http://www.w3.org/1999/xhtml") return false;
  if (!aName) return true;
  mrt_dom_name(Host(), aNode, &s, &len);
  return std::string(s, len) == U8(aName);
}
// Element::SetAttr
nsresult SetAttr(uint32_t aElement, int32_t aNsID, nsAtom* aLocalName, nsAtom* aPrefix, const nsAString& aValue) {
  std::string ns = NamespaceURI(aNsID), local = U8(aLocalName), prefix = U8(aPrefix), value = U8(aValue);
  mrt_dom_set_attr_ns(Host(), aElement, ns.data(), ns.size(), aPrefix != nullptr, prefix.data(), prefix.size(), local.data(),
                      local.size(), value.data(), value.size());
  return NS_OK;
}
// nsINode::AppendChildTo
nsresult AppendChildTo(uint32_t aParent, uint32_t aChild) {
  return mrt_dom_insert(Host(), aParent, aChild, 0) == 0 ? NS_OK : nsresult(0x80530003);  // HierarchyRequestError
}
uint32_t NewText(uint32_t aDocument, const nsAString& aData) {
  std::string s = U8(aData);
  return OwnedBy(aDocument, mrt_dom_create_text(Host(), s.data(), s.size()));
}

}  // namespace

#define TX_ENSURE_CURRENTNODE                            \
  NS_ASSERTION(mCurrentNode, "mCurrentNode is nullptr"); \
  if (!mCurrentNode) return NS_ERROR_UNEXPECTED

txMozillaXMLOutput::txMozillaXMLOutput(uint32_t aSourceDocument,
                                       txOutputFormat* aFormat)
    : mTreeDepth(0),
      mBadChildLevel(0),
      mTableState(NORMAL),
      mCreatingNewDocument(true),
      mOpenedElementIsHTML(false),
      mRootContentCreated(false),
      mNoFixup(false) {
  mOutputFormat.merge(*aFormat);
  mOutputFormat.setFromDefaults();
}

txMozillaXMLOutput::txMozillaXMLOutput(txOutputFormat* aFormat,
                                       uint32_t aFragment,
                                       bool aNoFixup)
    : mTreeDepth(0),
      mBadChildLevel(0),
      mTableState(NORMAL),
      mCreatingNewDocument(false),
      mOpenedElementIsHTML(false),
      mRootContentCreated(false),
      mNoFixup(aNoFixup) {
  mOutputFormat.merge(*aFormat);
  mOutputFormat.setFromDefaults();

  mCurrentNode = aFragment;
  mDocument = OwnerDoc(mCurrentNode);
}

txMozillaXMLOutput::~txMozillaXMLOutput() = default;

nsresult txMozillaXMLOutput::attribute(nsAtom* aPrefix, nsAtom* aLocalName,
                                       nsAtom* aLowercaseLocalName,
                                       const int32_t aNsID,
                                       const nsString& aValue) {
  RefPtr<nsAtom> owner;
  if (mOpenedElementIsHTML && aNsID == kNameSpaceID_None) {
    if (aLowercaseLocalName) {
      aLocalName = aLowercaseLocalName;
    } else {
      owner = TX_ToLowerCaseAtom(aLocalName);
      NS_ENSURE_TRUE(owner, NS_ERROR_OUT_OF_MEMORY);

      aLocalName = owner;
    }
  }

  return attributeInternal(aPrefix, aLocalName, aNsID, aValue);
}

nsresult txMozillaXMLOutput::attribute(nsAtom* aPrefix,
                                       const nsAString& aLocalName,
                                       const int32_t aNsID,
                                       const nsString& aValue) {
  RefPtr<nsAtom> lname;

  if (mOpenedElementIsHTML && aNsID == kNameSpaceID_None) {
    nsAutoString lnameStr;
    nsContentUtils::ASCIIToLower(aLocalName, lnameStr);
    lname = NS_Atomize(lnameStr);
  } else {
    lname = NS_Atomize(aLocalName);
  }

  NS_ENSURE_TRUE(lname, NS_ERROR_OUT_OF_MEMORY);

  // Check that it's a valid name
  if (!nsContentUtils::IsValidNodeName(lname, aPrefix, aNsID)) {
    // Try without prefix
    aPrefix = nullptr;
    if (!nsContentUtils::IsValidNodeName(lname, aPrefix, aNsID)) {
      // Don't return error here since the callers don't deal
      return NS_OK;
    }
  }

  return attributeInternal(aPrefix, lname, aNsID, aValue);
}

nsresult txMozillaXMLOutput::attributeInternal(nsAtom* aPrefix,
                                               nsAtom* aLocalName,
                                               int32_t aNsID,
                                               const nsString& aValue) {
  if (!mOpenedElement) {
    // XXX Signal this? (can't add attributes after element closed)
    return NS_OK;
  }

  NS_ASSERTION(!mBadChildLevel, "mBadChildLevel set when element is opened");

  return SetAttr(mOpenedElement, aNsID, aLocalName, aPrefix, aValue);
}

nsresult txMozillaXMLOutput::characters(const nsAString& aData, bool aDOE) {
  nsresult rv = closePrevious(false);
  NS_ENSURE_SUCCESS(rv, rv);

  if (!mBadChildLevel) {
    mText.Append(aData);
  }

  return NS_OK;
}

nsresult txMozillaXMLOutput::comment(const nsString& aData) {
  nsresult rv = closePrevious(true);
  NS_ENSURE_SUCCESS(rv, rv);

  if (mBadChildLevel) {
    return NS_OK;
  }

  TX_ENSURE_CURRENTNODE;

  std::string data = U8(aData);
  uint32_t comment = OwnedBy(mDocument, mrt_dom_create_node(Host(), 3, data.data(), data.size()));

  return AppendChildTo(mCurrentNode, comment);
}

nsresult txMozillaXMLOutput::endDocument(nsresult aResult) {
  TX_ENSURE_CURRENTNODE;

  if (NS_FAILED(aResult)) {
    return NS_OK;
  }

  nsresult rv = closePrevious(true);
  if (NS_FAILED(rv)) {
    return rv;
  }

  return NS_OK;
}

nsresult txMozillaXMLOutput::endElement() {
  TX_ENSURE_CURRENTNODE;

  if (mBadChildLevel) {
    --mBadChildLevel;
    return NS_OK;
  }

  --mTreeDepth;

  nsresult rv = closePrevious(true);
  NS_ENSURE_SUCCESS(rv, rv);

  NS_ENSURE_TRUE(IsElement(mCurrentNode), NS_ERROR_UNEXPECTED);

  uint32_t element = mCurrentNode;

  // Handle html-elements
  if (!mNoFixup) {
    if (IsHTMLElement(element)) {
      endHTMLElement(element);
    }
    // mini-runtime: Gecko's DoneCreatingElement, DoneAddingChildren and the script element's
    // AttemptToExecute have nothing to do for an element out of a displayed document here.
  }

  // Add the element to the tree if it wasn't added before and take one step
  // up the tree
  uint32_t parent = 0;
  if (!mCurrentNodeStack.IsEmpty()) {
    parent = mCurrentNodeStack.PopLastElement();
  }

  if (mCurrentNode == mNonAddedNode) {
    if (parent == mDocument) {
      NS_ASSERTION(!mRootContentCreated,
                   "Parent to add to shouldn't be a document if we "
                   "have a root content");
      mRootContentCreated = true;
    }

    // Check to make sure that script hasn't inserted the node somewhere
    // else in the tree
    if (!GetParentNode(mCurrentNode)) {
      AppendChildTo(parent, mNonAddedNode);
    }
    mNonAddedNode = 0;
  }

  mCurrentNode = parent;

  mTableState =
      static_cast<TableState>(NS_PTR_TO_INT32(mTableStateStack.pop()));

  return NS_OK;
}

nsresult txMozillaXMLOutput::processingInstruction(const nsString& aTarget,
                                                   const nsString& aData) {
  nsresult rv = closePrevious(true);
  NS_ENSURE_SUCCESS(rv, rv);

  if (mOutputFormat.mMethod == eHTMLOutput) return NS_OK;

  TX_ENSURE_CURRENTNODE;

  rv = nsContentUtils::CheckQName(aTarget, false);
  NS_ENSURE_SUCCESS(rv, rv);

  std::string target = U8(aTarget), data = U8(aData);
  uint32_t pi = OwnedBy(mDocument, mrt_dom_create_pi(Host(), target.data(), target.size(), data.data(), data.size()));

  return AppendChildTo(mCurrentNode, pi);
}

nsresult txMozillaXMLOutput::startDocument() { return NS_OK; }

nsresult txMozillaXMLOutput::startElement(nsAtom* aPrefix, nsAtom* aLocalName,
                                          nsAtom* aLowercaseLocalName,
                                          const int32_t aNsID) {
  MOZ_ASSERT(aNsID != kNameSpaceID_None || !aPrefix,
             "Can't have prefix without namespace");

  if (mOutputFormat.mMethod == eHTMLOutput && aNsID == kNameSpaceID_None) {
    RefPtr<nsAtom> owner;
    if (!aLowercaseLocalName) {
      owner = TX_ToLowerCaseAtom(aLocalName);
      NS_ENSURE_TRUE(owner, NS_ERROR_OUT_OF_MEMORY);

      aLowercaseLocalName = owner;
    }
    return startElementInternal(nullptr, aLowercaseLocalName,
                                kNameSpaceID_XHTML);
  }

  return startElementInternal(aPrefix, aLocalName, aNsID);
}

nsresult txMozillaXMLOutput::startElement(nsAtom* aPrefix,
                                          const nsAString& aLocalName,
                                          const int32_t aNsID) {
  int32_t nsId = aNsID;
  RefPtr<nsAtom> lname;

  if (mOutputFormat.mMethod == eHTMLOutput && aNsID == kNameSpaceID_None) {
    nsId = kNameSpaceID_XHTML;

    nsAutoString lnameStr;
    nsContentUtils::ASCIIToLower(aLocalName, lnameStr);
    lname = NS_Atomize(lnameStr);
  } else {
    lname = NS_Atomize(aLocalName);
  }

  // No biggie if we lose the prefix due to OOM
  NS_ENSURE_TRUE(lname, NS_ERROR_OUT_OF_MEMORY);

  // Check that it's a valid name
  if (!nsContentUtils::IsValidNodeName(lname, aPrefix, nsId)) {
    // Try without prefix
    aPrefix = nullptr;
    if (!nsContentUtils::IsValidNodeName(lname, aPrefix, nsId)) {
      return NS_ERROR_XSLT_BAD_NODE_NAME;
    }
  }

  return startElementInternal(aPrefix, lname, nsId);
}

nsresult txMozillaXMLOutput::startElementInternal(nsAtom* aPrefix,
                                                  nsAtom* aLocalName,
                                                  int32_t aNsID) {
  TX_ENSURE_CURRENTNODE;

  if (mBadChildLevel) {
    ++mBadChildLevel;
    return NS_OK;
  }

  MOZ_TRY(closePrevious(true));

  // Push and init state
  if (mTreeDepth == MAX_REFLOW_DEPTH) {
    // eCloseElement couldn't add the parent so we fail as well or we've
    // reached the limit of the depth of the tree that we allow.
    ++mBadChildLevel;
    return NS_OK;
  }

  ++mTreeDepth;

  mTableStateStack.push(NS_INT32_TO_PTR(mTableState));

  mCurrentNodeStack.AppendElement(mCurrentNode);

  mTableState = NORMAL;
  mOpenedElementIsHTML = false;

  // Create the element
  mOpenedElement = NewElement(mDocument, aPrefix, aLocalName, aNsID);

  // Set up the element and adjust state
  if (!mNoFixup && aNsID == kNameSpaceID_XHTML) {
    mOpenedElementIsHTML = (mOutputFormat.mMethod == eHTMLOutput);
    MOZ_TRY(startHTMLElement(mOpenedElement, mOpenedElementIsHTML));
  }

  return NS_OK;
}

nsresult txMozillaXMLOutput::closePrevious(bool aFlushText) {
  TX_ENSURE_CURRENTNODE;

  if (mOpenedElement) {
    bool currentIsDoc = mCurrentNode == mDocument;
    if (currentIsDoc && mRootContentCreated) {
      // We already have a document element, but the XSLT spec allows this.
      // As a workaround, create a wrapper object and use that as the
      // document element.

      MOZ_TRY(createTxWrapper());
    }

    MOZ_TRY(AppendChildTo(mCurrentNode, mOpenedElement));

    if (currentIsDoc) {
      mRootContentCreated = true;
    }

    mCurrentNode = mOpenedElement;
    mOpenedElement = 0;
  } else if (aFlushText && !mText.IsEmpty()) {
    // Text can't appear in the root of a document
    if (mDocument == mCurrentNode) {
      if (XMLUtils::isWhitespace(mText)) {
        mText.Truncate();

        return NS_OK;
      }

      MOZ_TRY(createTxWrapper());
    }
    uint32_t text = NewText(mDocument, mText);

    MOZ_TRY(AppendChildTo(mCurrentNode, text));

    mText.Truncate();
  }

  return NS_OK;
}

nsresult txMozillaXMLOutput::createTxWrapper() {
  NS_ASSERTION(mDocument == mCurrentNode,
               "creating wrapper when document isn't parent");

  int32_t namespaceID;
  MOZ_TRY(nsNameSpaceManager::GetInstance()->RegisterNameSpace(
      nsAString(kTXNameSpaceURI), namespaceID));

  uint32_t wrapper = NewElement(mDocument, nsGkAtoms::transformiix, nsGkAtoms::result, namespaceID);

  for (uint32_t childContent = GetFirstChild(mDocument); childContent;
       childContent = GetNextSibling(childContent)) {
    if (IsDoctype(childContent)) {
      // The new documentElement should go after the document type.
    } else {
      mrt_dom_remove(Host(), mDocument, childContent);

      MOZ_TRY(AppendChildTo(wrapper, childContent));
      break;
    }
  }

  mCurrentNodeStack.AppendElement(wrapper);
  mCurrentNode = wrapper;
  mRootContentCreated = true;
  return AppendChildTo(mDocument, wrapper);
}

nsresult txMozillaXMLOutput::startHTMLElement(uint32_t aElement,
                                              bool aIsHTML) {
  if ((!IsHTMLElement(aElement, nsGkAtoms::tr) || !aIsHTML) &&
      NS_PTR_TO_INT32(mTableStateStack.peek()) == ADDED_TBODY) {
    MOZ_ASSERT(!mCurrentNodeStack.IsEmpty(), "empty stack");
    if (mCurrentNodeStack.IsEmpty()) {
      mCurrentNode = 0;
    } else {
      mCurrentNode = mCurrentNodeStack.PopLastElement();
    }
    mTableStateStack.pop();
  }

  if (IsHTMLElement(aElement, nsGkAtoms::table) && aIsHTML) {
    mTableState = TABLE;
  } else if (IsHTMLElement(aElement, nsGkAtoms::tr) && aIsHTML &&
             NS_PTR_TO_INT32(mTableStateStack.peek()) == TABLE) {
    uint32_t tbody;
    MOZ_TRY(createHTMLElement(nsGkAtoms::tbody, &tbody));

    MOZ_TRY(AppendChildTo(mCurrentNode, tbody));

    mTableStateStack.push(NS_INT32_TO_PTR(ADDED_TBODY));

    mCurrentNodeStack.AppendElement(tbody);
    mCurrentNode = tbody;
  } else if (IsHTMLElement(aElement, nsGkAtoms::head) &&
             mOutputFormat.mMethod == eHTMLOutput) {
    // Insert META tag, according to spec, 16.2, like
    // <META http-equiv="Content-Type" content="text/html; charset=EUC-JP">
    uint32_t meta;
    MOZ_TRY(createHTMLElement(nsGkAtoms::meta, &meta));

    MOZ_TRY(SetAttr(meta, kNameSpaceID_None, nsGkAtoms::httpEquiv, nullptr,
                    u"Content-Type"_ns));

    nsAutoString metacontent;
    CopyUTF8toUTF16(mOutputFormat.mMediaType, metacontent);
    metacontent.AppendLiteral("; charset=");
    metacontent.Append(mOutputFormat.mEncoding);
    MOZ_TRY(SetAttr(meta, kNameSpaceID_None, nsGkAtoms::content, nullptr, metacontent));

    // No need to notify since aElement hasn't been inserted yet
    MOZ_TRY(AppendChildTo(aElement, meta));
  }

  return NS_OK;
}

void txMozillaXMLOutput::endHTMLElement(uint32_t aElement) {
  if (mTableState == ADDED_TBODY) {
    NS_ASSERTION(IsHTMLElement(aElement, nsGkAtoms::tbody),
                 "Element flagged as added tbody isn't a tbody");
    MOZ_ASSERT(!mCurrentNodeStack.IsEmpty(), "empty stack");
    if (mCurrentNodeStack.IsEmpty()) {
      mCurrentNode = 0;
    } else {
      mCurrentNode = mCurrentNodeStack.PopLastElement();
    }
    mTableState =
        static_cast<TableState>(NS_PTR_TO_INT32(mTableStateStack.pop()));
  }
}

nsresult txMozillaXMLOutput::createResultDocument(const nsAString& aName,
                                                  int32_t aNsID,
                                                  uint32_t aSourceDocument) {
  // Create the document: NS_NewHTMLDocument, or NS_NewXMLDocument (an XMLDocument)
  // mini-runtime: its URL is the page's as the source document's (URIUtils::ResetWithSource).
  if (mOutputFormat.mMethod == eHTMLOutput) {
    mDocument = mrt_dom_create_document(Host(), CT_HTML);
  } else {
    // We should check the root name/namespace here and create the
    // appropriate document
    mDocument = mrt_dom_create_document(Host(), DOC_XML | DOC_XML_INTERFACE | CT_XML);
  }

  mCurrentNode = mDocument;

  // Set the charset, and the mime-type
  nsAutoCString contentType;
  if (!mOutputFormat.mMediaType.IsEmpty()) {
    contentType = mOutputFormat.mMediaType;
  } else if (mOutputFormat.mMethod == eHTMLOutput) {
    contentType.AssignLiteral("text/html");
  } else {
    contentType.AssignLiteral("application/xml");
  }
  std::string charset = U8(mOutputFormat.mEncoding);
  mrt_dom_set_document_info(Host(), mDocument, contentType.get(), contentType.Length(), charset.data(), charset.size());

  // Do this after calling OnDocumentCreated to ensure that the
  // PresShell/PresContext has been hooked up and get notified.
  mrt_dom_set_document_mode(Host(), mDocument, 0);  // eCompatibility_FullStandards

  // Add a doc-type if requested
  if (!mOutputFormat.mSystemId.IsEmpty()) {
    nsAutoString qName;
    if (mOutputFormat.mMethod == eHTMLOutput) {
      qName.AssignLiteral("html");
    } else {
      qName.Assign(aName);
    }

    nsresult rv = nsContentUtils::CheckQName(qName);
    if (NS_SUCCEEDED(rv)) {
      std::string name = U8(qName), publicId = U8(mOutputFormat.mPublicId), systemId = U8(mOutputFormat.mSystemId);
      uint32_t documentType = OwnedBy(mDocument, mrt_dom_create_doctype(Host(), name.data(), name.size(), publicId.data(),
                                                                       publicId.size(), systemId.data(), systemId.size()));

      MOZ_TRY(AppendChildTo(mDocument, documentType));
    }
  }

  return NS_OK;
}

nsresult txMozillaXMLOutput::createHTMLElement(nsAtom* aName,
                                               uint32_t* aResult) {
  NS_ASSERTION(mOutputFormat.mMethod == eHTMLOutput,
               "need to adjust createHTMLElement");

  *aResult = NewElement(mDocument, nullptr, aName, kNameSpaceID_XHTML);
  return NS_OK;
}

// ---- txMozillaTextOutput.cpp ----

txMozillaTextOutput::txMozillaTextOutput(uint32_t aSourceDocument)
    : mSourceDocument(aSourceDocument), mCreatedDocument(false) {}

txMozillaTextOutput::txMozillaTextOutput(uint32_t aDest, bool aFragment)
    : mTextParent(aDest), mDocument(OwnerDoc(aDest)), mCreatedDocument(false) {}

txMozillaTextOutput::~txMozillaTextOutput() = default;

nsresult txMozillaTextOutput::attribute(nsAtom* aPrefix, nsAtom* aLocalName,
                                        nsAtom* aLowercaseLocalName,
                                        int32_t aNsID, const nsString& aValue) {
  return NS_OK;
}

nsresult txMozillaTextOutput::attribute(nsAtom* aPrefix, const nsAString& aName,
                                        const int32_t aNsID,
                                        const nsString& aValue) {
  return NS_OK;
}

nsresult txMozillaTextOutput::characters(const nsAString& aData, bool aDOE) {
  mText.Append(aData);

  return NS_OK;
}

nsresult txMozillaTextOutput::comment(const nsString& aData) { return NS_OK; }

nsresult txMozillaTextOutput::endDocument(nsresult aResult) {
  NS_ENSURE_TRUE(mDocument && mTextParent, NS_ERROR_FAILURE);

  uint32_t text = NewText(mDocument, mText);

  return AppendChildTo(mTextParent, text);
}

nsresult txMozillaTextOutput::endElement() { return NS_OK; }

nsresult txMozillaTextOutput::processingInstruction(const nsString& aTarget,
                                                    const nsString& aData) {
  return NS_OK;
}

nsresult txMozillaTextOutput::startDocument() { return NS_OK; }

nsresult txMozillaTextOutput::createResultDocument() {
  /*
   * Create an XHTML document to hold the text.
   *
   * Except if we are transforming into a non-displayed document we create
   * the following DOM
   *
   * <transformiix:result> * The text comes here * </transformiix:result>
   *
   * mini-runtime: there is never an observer here, so always the latter.
   */

  // Create the document
  mDocument = mrt_dom_create_document(Host(), DOC_XML | DOC_XML_INTERFACE | CT_XML);
  mCreatedDocument = true;

  // Set the charset
  std::string charset = U8(mOutputFormat.mEncoding);
  mrt_dom_set_document_info(Host(), mDocument, "", 0, charset.data(), charset.size());

  // Create the content: only a transformiix:result root element.
  int32_t namespaceID;
  nsresult rv = nsNameSpaceManager::GetInstance()->RegisterNameSpace(
      nsAString(kTXNameSpaceURI), namespaceID);
  NS_ENSURE_SUCCESS(rv, rv);

  mTextParent = NewElement(mDocument, nsGkAtoms::transformiix, nsGkAtoms::result, namespaceID);

  return AppendChildTo(mDocument, mTextParent);
}

nsresult txMozillaTextOutput::startElement(nsAtom* aPrefix, nsAtom* aLocalName,
                                           nsAtom* aLowercaseLocalName,
                                           int32_t aNsID) {
  return NS_OK;
}

nsresult txMozillaTextOutput::startElement(nsAtom* aPrefix,
                                           const nsAString& aName,
                                           const int32_t aNsID) {
  return NS_OK;
}
