//! A document loaded from a response (a frame's navigation, the page's own document): the kind of
//! document its MIME type makes, as Gecko's `nsContentDLF::CreateInstance` chooses it, decoded by
//! the rules of `encoding.rs` (B282).
//!
//! | Response type | Document | Gecko |
//! |---------------|----------|-------|
//! | text/html (and an unknown or missing type) | HTML, parsed | `nsHTMLDocument` |
//! | an XML MIME type | XML, parsed | `XMLDocument` |
//! | text/* (not the non-plain ones), JSON, JavaScript | HTML, the text in a `<pre>` | `nsHtml5StreamParser` `PLAIN_TEXT` |
//! | an image type | HTML, an `<img>` of the URL | `ImageDocument` |
//! | an audio or video type | HTML, a `<video>` | `VideoDocument` |
//!
//! Gecko downloads a response of any other type instead of showing it; the runtime parses it as
//! HTML, as it did before (GAPS B313).

use crate::encoding::{self, is_javascript_type, is_json_type};
use crate::{empty_node, Dom, Kind, NodeId, DOC_XML_INTERFACE, NONE};
use encoding_rs::{Encoding, UTF_8};

/// `nsContentUtils::IsNonPlainTextType`: text/* types Gecko does not show as plain text.
const NON_PLAIN_TEXT_TYPES: [&str; 6] = ["text/html", "text/xml", "text/xsl", "text/calendar", "text/x-calendar", "text/x-vcalendar"];

/// Image types Gecko decodes (`imgLoader::SupportImageWithMimeType` with the release prefs: no JPEG XL).
const IMAGE_TYPES: [&str; 12] = [
    "image/png", "image/x-png", "image/apng", "image/gif", "image/jpeg", "image/pjpeg", "image/jpg", "image/bmp",
    "image/x-ms-bmp", "image/x-icon", "image/vnd.microsoft.icon", "image/webp",
];

/// Media types Gecko plays (`DecoderTraits::ShouldHandleMediaType`), by essence.
const MEDIA_TYPES: [&str; 17] = [
    "video/mp4", "video/webm", "video/ogg", "video/quicktime", "audio/mp4", "audio/x-m4a", "audio/mpeg", "audio/mp3",
    "audio/ogg", "audio/webm", "audio/wav", "audio/wave", "audio/x-wav", "audio/x-pn-wav", "audio/flac", "audio/x-flac",
    "application/ogg",
];

/// The kind of document a response makes.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum DocumentKind {
    Html,
    Xml(u8),
    Text,
    Image,
    Media,
}

/// The MIME type essence of a Content-Type value, lowercased.
pub fn essence(content_type: &str) -> String {
    content_type.split(';').next().unwrap_or("").trim().to_ascii_lowercase()
}

/// `GetCreateDocumentKind` for a response's Content-Type.
pub fn document_kind(content_type: &str) -> DocumentKind {
    let e = essence(content_type);
    if let Some(flags) = crate::xml_document_flags(&e) {
        return DocumentKind::Xml(flags);
    }
    if e == "text/html" || e.is_empty() {
        return DocumentKind::Html;
    }
    if (e.starts_with("text/") && !NON_PLAIN_TEXT_TYPES.contains(&e.as_str())) || is_json_type(&e) || is_javascript_type(&e) {
        return DocumentKind::Text;
    }
    if IMAGE_TYPES.contains(&e.as_str()) || e == "image/avif" {
        return DocumentKind::Image;
    }
    if MEDIA_TYPES.contains(&e.as_str()) {
        return DocumentKind::Media;
    }
    DocumentKind::Html
}

/// The file name a media document's title shows (`MediaDocument::GetFileName`): the URL's last path
/// segment, without query or fragment, percent-decoded where that gives UTF-8.
pub fn file_name(url: &str) -> String {
    let path = url.split(['?', '#']).next().unwrap_or("");
    let path = path.split_once("://").map_or(path, |(_, rest)| rest.find('/').map_or("", |i| &rest[i..]));
    let last = path.rsplit('/').next().unwrap_or("");
    let bytes = last.as_bytes();
    let mut out = Vec::with_capacity(bytes.len());
    let mut i = 0;
    while i < bytes.len() {
        let hex = |b: u8| (b as char).to_digit(16);
        if bytes[i] == b'%' && i + 2 < bytes.len() {
            if let (Some(h), Some(l)) = (hex(bytes[i + 1]), hex(bytes[i + 2])) {
                out.push((h * 16 + l) as u8);
                i += 3;
                continue;
            }
        }
        out.push(bytes[i]);
        i += 1;
    }
    String::from_utf8(out).unwrap_or_else(|_| last.to_string())
}

/// The type an image document's title names (`ImageDocument::UpdateTitleAndCharset`): the subtype
/// uppercased, without an "X-" prefix.
pub fn image_type_name(content_type: &str) -> String {
    let upper = essence(content_type).to_ascii_uppercase();
    match upper.strip_prefix("IMAGE/") {
        Some(sub) if !sub.is_empty() => match sub.strip_prefix("X-") {
            Some(rest) if !rest.is_empty() => rest.to_string(),
            _ => sub.to_string(),
        },
        _ => upper,
    }
}

impl Dom {
    /// The character encoding of document `doc` (`Document.characterSet`): UTF-8 unless it was
    /// decoded from another.
    pub fn encoding(&self, doc: NodeId) -> &'static Encoding {
        self.document_encodings.get(&doc).copied().unwrap_or(UTF_8)
    }

    /// Record `doc`'s encoding.
    pub fn set_encoding(&mut self, doc: NodeId, encoding: &'static Encoding) {
        if encoding == UTF_8 {
            self.document_encodings.remove(&doc);
        } else {
            self.document_encodings.insert(doc, encoding);
        }
    }

    /// Record `doc`'s encoding by its label; false (nothing recorded) for a label no encoding has.
    pub fn set_encoding_label(&mut self, doc: NodeId, label: &str) -> bool {
        match Encoding::for_label(label.as_bytes()) {
            Some(encoding) => {
                self.set_encoding(doc, encoding);
                true
            }
            None => false,
        }
    }

    /// Record `doc`'s content type when it is not one the `CT_*` bits name (an image, text or media
    /// document's).
    pub fn set_content_type(&mut self, doc: NodeId, content_type: &str) {
        self.document_content_types.insert(doc, content_type.into());
    }

    /// A document loaded from a response's bytes, of the kind its Content-Type `content_type` makes,
    /// at `url`: decoded, parsed (scripting on: a frame's document) and given its encoding and
    /// content type. `parent`: the encoding of the frame's parent document when it is same-origin
    /// with this one (`TryParentCharset`). Returns the document and whether an XML one parsed
    /// without an error.
    pub fn load_document(&mut self, bytes: &[u8], content_type: &str, url: &str, parent: Option<&'static Encoding>) -> (NodeId, bool) {
        let kind = document_kind(content_type);
        let e = essence(content_type);
        match kind {
            DocumentKind::Html => {
                let (text, used) = encoding::decode(bytes, encoding::html_encoding(bytes, content_type, url, parent));
                let doc = self.parse_frame_document(&text);
                self.set_encoding(doc, used);
                (doc, true)
            }
            DocumentKind::Xml(flags) => {
                let (text, used) = encoding::decode(bytes, encoding::xml_encoding(bytes, content_type));
                let (doc, ok) = self.parse_xml_document(&text, flags | DOC_XML_INTERFACE, url);
                self.set_encoding(doc, used);
                // a +xml type the CT_* bits record as application/xml keeps its own name
                if self.content_type(doc) != e {
                    self.set_content_type(doc, &e);
                }
                (doc, ok)
            }
            DocumentKind::Text => {
                let (text, used) = encoding::decode(bytes, encoding::text_encoding(bytes, content_type, &e, url, parent));
                let doc = self.create_text_document(&text);
                self.set_encoding(doc, used);
                self.set_content_type(doc, &e);
                (doc, true)
            }
            DocumentKind::Image | DocumentKind::Media => {
                let doc = self.create_media_document(kind == DocumentKind::Image, &e, url);
                self.set_content_type(doc, &e);
                (doc, true)
            }
        }
    }

    /// The document of an `XMLHttpRequest` response (XHR #document-response), not a frame's: from its
    /// bytes, decoded by XHR's rules, scripts off. `html`: a text/html response (`responseType`
    /// "document"), else an XML one of type `content_type`. Returns the document and whether an XML
    /// one parsed without an error.
    pub fn load_response_document(&mut self, bytes: &[u8], content_type: &str, url: &str, html: bool) -> (NodeId, bool) {
        if html {
            let (text, used) = encoding::decode(bytes, encoding::xhr_html_encoding(bytes, content_type));
            let doc = self.parse_document(&text);
            self.set_encoding(doc, used);
            return (doc, true);
        }
        let e = essence(content_type);
        let flags = crate::xml_document_flags(&e).unwrap_or(crate::DOC_XML | crate::CT_XML);
        let (text, used) = encoding::decode(bytes, encoding::xml_encoding(bytes, content_type));
        let (doc, ok) = self.parse_xml_document(&text, flags | DOC_XML_INTERFACE, url);
        self.set_encoding(doc, used);
        if self.content_type(doc) != e {
            self.set_content_type(doc, &e);
        }
        (doc, ok)
    }

    /// A plain text document (`nsHtml5TreeBuilder::StartPlainText`): no-quirks,
    /// `<html><head><link rel="stylesheet" href="resource://content-accessible/plaintext.css"></head><body><pre>`
    /// and the text, its newlines normalized and NULs replaced as the tokenizer's PLAINTEXT state
    /// does. (The body gets no `nowrap` class: plain_text.wrap_long_lines is on in release.)
    fn create_text_document(&mut self, text: &str) -> NodeId {
        let doc = self.add_node(empty_node(Kind::Document));
        self.document_modes.insert(doc, 0);
        let html = self.owned_element(doc, "html");
        self.insert_child(doc, html, NONE);
        let head = self.owned_element(doc, "head");
        self.insert_child(html, head, NONE);
        let link = self.owned_element(doc, "link");
        self.set_attribute(link, "rel", "stylesheet");
        self.set_attribute(link, "href", "resource://content-accessible/plaintext.css");
        self.insert_child(head, link, NONE);
        let body = self.owned_element(doc, "body");
        self.insert_child(html, body, NONE);
        let pre = self.owned_element(doc, "pre");
        self.insert_child(body, pre, NONE);
        let normalized = text.replace("\r\n", "\n").replace('\r', "\n").replace('\0', "\u{FFFD}");
        if !normalized.is_empty() {
            let t = self.create_text(&normalized);
            self.set_node_document(t, doc);
            self.insert_child(pre, t, NONE);
        }
        doc
    }

    /// An image or video document in a frame (`MediaDocument::CreateSyntheticDocument` with
    /// `ImageDocument`'s or `VideoDocument`'s element): no-quirks, a head with the viewport `<meta>`,
    /// an image document's stylesheet link and the title, a body with the element. An image
    /// document's title gets the image's size when it loads (prelude.js); a video document's title
    /// is the file name.
    fn create_media_document(&mut self, image: bool, essence: &str, url: &str) -> NodeId {
        let doc = self.add_node(empty_node(Kind::Document));
        self.document_modes.insert(doc, 0);
        let html = self.owned_element(doc, "html");
        self.insert_child(doc, html, NONE);
        let head = self.owned_element(doc, "head");
        let meta = self.owned_element(doc, "meta");
        self.set_attribute(meta, "name", "viewport");
        self.set_attribute(meta, "content", "width=device-width; height=device-height;");
        self.insert_child(head, meta, NONE);
        self.insert_child(html, head, NONE);
        let body = self.owned_element(doc, "body");
        self.insert_child(html, body, NONE);
        let file = file_name(url);
        let title = if image {
            let ty = image_type_name(essence);
            if file.is_empty() { format!("({ty} Image)") } else { format!("{file} ({ty} Image)") }
        } else {
            file
        };
        if image {
            let img = self.owned_element(doc, "img");
            self.set_attribute(img, "src", url);
            self.set_attribute(img, "alt", url);
            self.insert_child(body, img, NONE);
            let link = self.owned_element(doc, "link");
            self.set_attribute(link, "rel", "stylesheet");
            self.set_attribute(link, "href", "resource://content-accessible/ImageDocument.css");
            self.insert_child(head, link, NONE);
        } else {
            let video = self.owned_element(doc, "video");
            self.set_attribute(video, "autoplay", "");
            self.set_attribute(video, "controls", "");
            self.set_attribute(video, "style", "position:absolute; top:0; left:0; width:100%; height:100%");
            self.insert_child(body, video, NONE);
        }
        if !title.is_empty() {
            let t = self.owned_element(doc, "title");
            let text = self.create_text(&title);
            self.set_node_document(text, doc);
            self.insert_child(t, text, NONE);
            self.insert_child(head, t, NONE);
        }
        doc
    }

    /// An HTML element made by document `doc`.
    fn owned_element(&mut self, doc: NodeId, tag: &str) -> NodeId {
        let el = self.create_element(tag);
        self.set_node_document(el, doc);
        el
    }
}

/// The text of a page's document, decoded (for a caller that has no `Dom` yet), and its encoding.
pub fn decode_page_bytes(bytes: &[u8], content_type: &str, url: &str) -> (String, &'static Encoding) {
    let chosen = match document_kind(content_type) {
        DocumentKind::Xml(_) => encoding::xml_encoding(bytes, content_type),
        _ => encoding::html_encoding(bytes, content_type, url, None),
    };
    encoding::decode(bytes, chosen)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn kinds() {
        assert_eq!(document_kind("text/css"), DocumentKind::Text);
        assert_eq!(document_kind("text/plain; charset=gbk"), DocumentKind::Text);
        assert_eq!(document_kind("application/json"), DocumentKind::Text);
        assert_eq!(document_kind("image/png"), DocumentKind::Image);
        assert_eq!(document_kind("video/webm"), DocumentKind::Media);
        assert_eq!(document_kind("TEXT/HTML"), DocumentKind::Html);
        assert!(matches!(document_kind("image/svg+xml"), DocumentKind::Xml(_)));
        assert_eq!(image_type_name("image/x-icon"), "ICON");
        assert_eq!(image_type_name("image/jpeg"), "JPEG");
        assert_eq!(file_name("http://a.test/x/t%20b.png?q#f"), "t b.png");
    }

    #[test]
    fn documents() {
        let mut d = Dom::new();
        let (doc, _) = d.load_document(b"a\r\nb", "text/css", "http://a.test/s.css", None);
        assert_eq!(d.content_type(doc), "text/css");
        assert_eq!(d.encoding(doc).name(), "windows-1252");
        let (doc, _) = d.load_document(b"\x89PNG", "image/png", "http://a.test/t.png", None);
        assert_eq!(d.content_type(doc), "image/png");
        assert_eq!(d.encoding(doc).name(), "UTF-8");
        let (doc, _) = d.load_document(b"<meta charset=latin2><p>\xe9", "text/html", "http://a.test/", None);
        assert_eq!((d.content_type(doc), d.encoding(doc).name()), ("text/html", "ISO-8859-2"));
        // saved and read back
        let back = Dom::from_bytes(&d.to_bytes()).unwrap();
        assert_eq!((back.content_type(doc), back.encoding(doc).name()), ("text/html", "ISO-8859-2"));
    }
}
