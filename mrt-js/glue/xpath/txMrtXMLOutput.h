/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

// mini-runtime: Gecko's dom/xslt/xslt/txMozillaXMLOutput.h and txMozillaTextOutput.h
// (2839629039f3) over the arena DOM: a node is a node id (mrt_dom), 0 for none (PROVENANCE.md).
// Without txTransformNotifier: the runtime has no transform observer (an XML document's
// <?xml-stylesheet?> is not transformed), so neither does any output here.

#ifndef TRANSFRMX_MRT_XML_OUTPUT_H
#define TRANSFRMX_MRT_XML_OUTPUT_H

#include "nsTArray.h"
#include "txOutputFormat.h"
#include "txStack.h"
#include "txXMLEventHandler.h"

// mini-runtime: what TransformToDoc asks of either output for its result: the document (Gecko's
// getOutputDocument with a node id).
class txMrtOutput : public txAOutputXMLEventHandler {
 public:
  void getOutputDocument(mozilla::dom::Document** aDocument) override { *aDocument = nullptr; }
  virtual uint32_t outputDocument() = 0;
};

class txMozillaXMLOutput : public txMrtOutput {
 public:
  /**
   * Construct a txMozillaXMLOutput for a new document (createResultDocument makes it): aSourceDocument
   * is the source's document.
   */
  txMozillaXMLOutput(uint32_t aSourceDocument, txOutputFormat* aFormat);

  /**
   * Construct a txMozillaXMLOutput that outputs into fragment aFragment.
   */
  txMozillaXMLOutput(txOutputFormat* aFormat, uint32_t aFragment, bool aNoFixup);

  ~txMozillaXMLOutput();

  TX_DECL_TXAXMLEVENTHANDLER

  uint32_t outputDocument() override { return mDocument; }

  nsresult closePrevious(bool aFlushText);

  nsresult createResultDocument(const nsAString& aName, int32_t aNsID, uint32_t aSourceDocument);

 private:
  nsresult createTxWrapper();
  nsresult startHTMLElement(uint32_t aElement, bool aXHTML);
  void endHTMLElement(uint32_t aElement);
  nsresult createHTMLElement(nsAtom* aName, uint32_t* aResult);

  nsresult attributeInternal(nsAtom* aPrefix, nsAtom* aLocalName, int32_t aNsID, const nsString& aValue);
  nsresult startElementInternal(nsAtom* aPrefix, nsAtom* aLocalName, int32_t aNsID);

  uint32_t mDocument = 0;
  uint32_t mCurrentNode = 0;  // This is updated once an element is
                              // 'closed' (i.e. once we're done
                              // adding attributes to it).
                              // until then the opened element is
                              // kept in mOpenedElement
  uint32_t mOpenedElement = 0;

  nsTArray<uint32_t> mCurrentNodeStack;

  uint32_t mNonAddedNode = 0;

  uint32_t mTreeDepth, mBadChildLevel;

  txStack mTableStateStack;
  enum TableState {
    NORMAL,      // An element needing no special treatment
    TABLE,       // A HTML table element
    ADDED_TBODY  // An inserted tbody not coming from the stylesheet
  };
  TableState mTableState;

  nsAutoString mText;

  txOutputFormat mOutputFormat;

  bool mCreatingNewDocument;

  bool mOpenedElementIsHTML;

  // Set to true when we know there's a root content in our document.
  bool mRootContentCreated;

  bool mNoFixup;

  enum txAction { eCloseElement = 1, eFlushText = 2 };
};

class txMozillaTextOutput : public txMrtOutput {
 public:
  explicit txMozillaTextOutput(uint32_t aSourceDocument);
  explicit txMozillaTextOutput(uint32_t aDest, bool aFragment);
  virtual ~txMozillaTextOutput();

  TX_DECL_TXAXMLEVENTHANDLER

  uint32_t outputDocument() override { return mDocument; }

  nsresult createResultDocument();

 private:
  uint32_t mSourceDocument = 0;
  uint32_t mTextParent = 0;
  uint32_t mDocument = 0;
  txOutputFormat mOutputFormat;
  nsString mText;
  bool mCreatedDocument;
};

#endif
