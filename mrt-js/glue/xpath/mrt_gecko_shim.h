// The part of Gecko's XPCOM and MFBT that dom/xslt/xpath uses, for building Gecko's XPath engine
// unchanged outside Gecko (PROVENANCE.md). Each name keeps Gecko's meaning for what the engine
// does with it; nothing more is provided. Strings are UTF-16 as nsString; an atom is an interned
// string in a table of the process and is never freed (Gecko's dynamic atoms live while
// referenced; the engine only compares them).
#pragma once
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// ---- nscore.h, nsError.h ----
typedef uint32_t nsresult;
#define NS_OK nsresult(0)
#define NS_ERROR_BASE nsresult(0xC1F30000)
#define NS_ERROR_NOT_IMPLEMENTED nsresult(0x80004001)
#define NS_ERROR_FAILURE nsresult(0x80004005)
#define NS_ERROR_UNEXPECTED nsresult(0x8000ffff)
#define NS_ERROR_OUT_OF_MEMORY nsresult(0x8007000e)
#define NS_ERROR_INVALID_ARG nsresult(0x80070057)
#define NS_ERROR_DOM_NAMESPACE_ERR nsresult(0x8053000e)
// MODULE_XSLT (FAILURE(n) = 0x80600000 + n)
#define NS_ERROR_XPATH_INVALID_ARG NS_ERROR_INVALID_ARG
#define NS_ERROR_XPATH_PARSE_FAILURE nsresult(0x80600002)
#define NS_ERROR_XPATH_UNKNOWN_FUNCTION nsresult(0x80600005)
#define NS_ERROR_XSLT_NODESET_EXPECTED nsresult(0x80600008)
#define NS_ERROR_XPATH_BAD_ARGUMENT_COUNT nsresult(0x8060000d)
#define NS_ERROR_XPATH_BAD_EXTENSION_FUNCTION nsresult(0x8060000e)
#define NS_ERROR_XPATH_PAREN_EXPECTED nsresult(0x8060000f)
#define NS_ERROR_XPATH_INVALID_AXIS nsresult(0x80600010)
#define NS_ERROR_XPATH_NO_NODE_TYPE_TEST nsresult(0x80600011)
#define NS_ERROR_XPATH_BRACKET_EXPECTED nsresult(0x80600012)
#define NS_ERROR_XPATH_INVALID_VAR_NAME nsresult(0x80600013)
#define NS_ERROR_XPATH_UNEXPECTED_END nsresult(0x80600014)
#define NS_ERROR_XPATH_OPERATOR_EXPECTED nsresult(0x80600015)
#define NS_ERROR_XPATH_UNCLOSED_LITERAL nsresult(0x80600016)
#define NS_ERROR_XPATH_BAD_COLON nsresult(0x80600017)
#define NS_ERROR_XPATH_BAD_BANG nsresult(0x80600018)
#define NS_ERROR_XPATH_ILLEGAL_CHAR nsresult(0x80600019)
#define NS_ERROR_XPATH_BINARY_EXPECTED nsresult(0x8060001a)
#define NS_ERROR_XPATH_INVALID_EXPRESSION_EVALUATED nsresult(0x8060001c)
#define NS_ERROR_XPATH_UNBALANCED_CURLY_BRACE nsresult(0x8060001d)
#define NS_FAILED(rv) (((rv) & 0x80000000) != 0)
#define NS_SUCCEEDED(rv) (!NS_FAILED(rv))
#define NS_ENSURE_SUCCESS(rv, ret) \
  do {                             \
    if (NS_FAILED(rv)) return ret; \
  } while (0)
#define NS_ENSURE_TRUE(x, ret) \
  do {                         \
    if (!(x)) return ret;      \
  } while (0)
#define NS_ENSURE_ARG_POINTER(arg) NS_ENSURE_TRUE(arg, NS_ERROR_INVALID_ARG)

static const int32_t kNotFound = -1;
// mozalloc.h: an allocation that does not fail (it aborts)
inline void* moz_xmalloc(size_t n) {
  void* p = malloc(n);
  if (!p) abort();
  return p;
}

// ---- nsDebug.h, mozilla/Assertions.h, nsISupportsImpl.h (no-ops in a release build) ----
#define NS_ASSERTION(expr, str) \
  do {                          \
  } while (0)
#define NS_ERROR(str) \
  do {                \
  } while (0)
#define MOZ_ASSERT(...) \
  do {                  \
  } while (0)
#define MOZ_ASSERT_UNREACHABLE(str) \
  do {                              \
  } while (0)
#define MOZ_CRASH(...) abort()
#define MOZ_COUNT_CTOR(c) \
  do {                    \
  } while (0)
#define MOZ_COUNT_DTOR(c) \
  do {                    \
  } while (0)
#define MOZ_COUNTED_DEFAULT_CTOR(c) c() = default;
#define MOZ_COUNTED_DTOR_VIRTUAL(c) \
  virtual ~c() = default;
#define NS_LOG_ADDREF(p, n, c, s) \
  do {                            \
  } while (0)
#define NS_LOG_RELEASE(p, n, c) \
  do {                          \
  } while (0)
#define MOZ_STACK_CLASS
#define MOZ_LIKELY(x) (x)
#define MOZ_UNLIKELY(x) (x)
#define NS_PTR_TO_INT32(x) ((int32_t)(intptr_t)(x))

class nsAutoRefCnt {
 public:
  operator uintptr_t() const { return mValue; }
  uintptr_t operator++() { return ++mValue; }
  uintptr_t operator--() { return --mValue; }
  nsAutoRefCnt& operator=(uintptr_t v) {
    mValue = v;
    return *this;
  }

 private:
  uintptr_t mValue = 0;
};

// ---- nsCOMPtr.h, mozilla/RefPtr.h ----
template <class T>
class already_AddRefed {
 public:
  already_AddRefed() : mRawPtr(nullptr) {}
  explicit already_AddRefed(T* p) : mRawPtr(p) {}
  already_AddRefed(already_AddRefed&& o) : mRawPtr(o.take()) {}
  template <class U>
  already_AddRefed(already_AddRefed<U>&& o) : mRawPtr(o.take()) {}
  ~already_AddRefed() {}
  T* take() {
    T* p = mRawPtr;
    mRawPtr = nullptr;
    return p;
  }

 private:
  T* mRawPtr;
};

template <class T>
class RefPtr {
 public:
  RefPtr() : mRawPtr(nullptr) {}
  RefPtr(std::nullptr_t) : mRawPtr(nullptr) {}
  RefPtr(T* p) : mRawPtr(p) {
    if (p) p->AddRef();
  }
  RefPtr(const RefPtr& o) : RefPtr(o.mRawPtr) {}
  RefPtr(RefPtr&& o) : mRawPtr(o.mRawPtr) { o.mRawPtr = nullptr; }
  template <class U>
  RefPtr(already_AddRefed<U>&& o) : mRawPtr(o.take()) {}
  template <class U>
  RefPtr(const RefPtr<U>& o) : RefPtr(o.get()) {}
  ~RefPtr() {
    if (mRawPtr) mRawPtr->Release();
  }
  RefPtr& operator=(T* p) {
    assign(p ? (p->AddRef(), p) : nullptr);
    return *this;
  }
  RefPtr& operator=(std::nullptr_t) {
    assign(nullptr);
    return *this;
  }
  RefPtr& operator=(const RefPtr& o) { return *this = o.mRawPtr; }
  RefPtr& operator=(RefPtr&& o) {
    T* p = o.mRawPtr;
    o.mRawPtr = nullptr;
    assign(p);
    return *this;
  }
  template <class U>
  RefPtr& operator=(already_AddRefed<U>&& o) {
    assign(o.take());
    return *this;
  }
  void swap(RefPtr& o) { std::swap(mRawPtr, o.mRawPtr); }
  already_AddRefed<T> forget() {
    T* p = mRawPtr;
    mRawPtr = nullptr;
    return already_AddRefed<T>(p);
  }
  template <class U>
  void forget(U** aOut) {
    *aOut = mRawPtr;
    mRawPtr = nullptr;
  }
  T* get() const { return mRawPtr; }
  operator T*() const { return mRawPtr; }
  T* operator->() const { return mRawPtr; }
  T& operator*() const { return *mRawPtr; }
  T** StartAssignment() {
    assign(nullptr);
    return &mRawPtr;
  }

 private:
  void assign(T* p) {
    T* old = mRawPtr;
    mRawPtr = p;
    if (old) old->Release();
  }
  T* mRawPtr;
};

template <class T>
inline T** getter_AddRefs(RefPtr<T>& p) {
  return p.StartAssignment();
}
template <class T>
inline already_AddRefed<T> do_AddRef(T* p) {
  RefPtr<T> r(p);
  return r.forget();
}
#define NS_ADDREF(p) (p)->AddRef()
#define NS_IF_ADDREF(p) \
  do {                  \
    if (p) (p)->AddRef(); \
  } while (0)
#define NS_RELEASE(p) \
  do {                \
    (p)->Release();   \
    (p) = nullptr;    \
  } while (0)

// ---- mozilla/UniquePtr.h, mozilla/Maybe.h, mozilla/FloatingPoint.h ----
namespace mozilla {
template <class T>
using UniquePtr = std::unique_ptr<T>;
template <class T, class... Args>
UniquePtr<T> MakeUnique(Args&&... args) {
  return std::make_unique<T>(std::forward<Args>(args)...);
}
template <class T>
UniquePtr<T> WrapUnique(T* p) {
  return UniquePtr<T>(p);
}
// getter_Transfers: an out-parameter T** that fills a UniquePtr when it goes out of scope
template <class T>
class UniquePtrGetterTransfers {
 public:
  explicit UniquePtrGetterTransfers(UniquePtr<T>& p) : mPtr(p), mRaw(nullptr) {}
  ~UniquePtrGetterTransfers() { mPtr.reset(mRaw); }
  operator T**() { return &mRaw; }
  T*& operator*() { return mRaw; }

 private:
  UniquePtr<T>& mPtr;
  T* mRaw;
};
template <class T>
UniquePtrGetterTransfers<T> getter_Transfers(UniquePtr<T>& p) {
  return UniquePtrGetterTransfers<T>(p);
}
template <class T>
using Maybe = std::optional<T>;
inline constexpr std::nullopt_t Nothing() { return std::nullopt; }
template <class T>
std::optional<std::decay_t<T>> Some(T&& v) {
  return std::optional<std::decay_t<T>>(std::forward<T>(v));
}
template <class T>
T UnspecifiedNaN() {
  return std::numeric_limits<T>::quiet_NaN();
}
template <class T>
T PositiveInfinity() {
  return std::numeric_limits<T>::infinity();
}
template <class T>
T NegativeInfinity() {
  return -std::numeric_limits<T>::infinity();
}
inline bool IsNegative(double d) { return std::signbit(d) && !std::isnan(d); }
inline bool IsNegativeZero(double d) { return d == 0 && std::signbit(d); }
struct fallible_t {};
inline constexpr fallible_t fallible{};
}  // namespace mozilla
using mozilla::MakeUnique;
using mozilla::UniquePtr;

// ---- nsTArray.h ----
template <class E>
class nsTArray {
 public:
  typedef E value_type;
  typedef size_t index_type;
  static const index_type NoIndex = index_type(-1);
  nsTArray() = default;
  nsTArray(nsTArray&&) = default;
  nsTArray& operator=(nsTArray&&) = default;
  nsTArray Clone() const {
    nsTArray c;
    c.mData = mData;
    return c;
  }
  uint32_t Length() const { return uint32_t(mData.size()); }
  bool IsEmpty() const { return mData.empty(); }
  E* Elements() { return mData.data(); }
  const E* Elements() const { return mData.data(); }
  E& ElementAt(index_type i) { return mData[i]; }
  const E& ElementAt(index_type i) const { return mData[i]; }
  E& operator[](index_type i) { return mData[i]; }
  const E& operator[](index_type i) const { return mData[i]; }
  E& LastElement() { return mData.back(); }
  E SafeElementAt(index_type i) const { return i < mData.size() ? mData[i] : E(); }
  template <class T>
  E* AppendElement(T&& v) {
    mData.push_back(std::forward<T>(v));
    return &mData.back();
  }
  E* AppendElement() {
    mData.emplace_back();
    return &mData.back();
  }
  template <class T>
  E* InsertElementAt(index_type i, T&& v) {
    return &*mData.insert(mData.begin() + i, std::forward<T>(v));
  }
  void RemoveElementAt(index_type i) { mData.erase(mData.begin() + i); }
  void RemoveElementsAt(index_type i, size_t n) { mData.erase(mData.begin() + i, mData.begin() + i + n); }
  E PopLastElement() {
    E v = std::move(mData.back());
    mData.pop_back();
    return v;
  }
  void Clear() { mData.clear(); }
  void SetCapacity(size_t n) { mData.reserve(n); }
  template <class T>
  bool Contains(const T& v) const {
    return std::find(mData.begin(), mData.end(), v) != mData.end();
  }
  typename std::vector<E>::iterator begin() { return mData.begin(); }
  typename std::vector<E>::iterator end() { return mData.end(); }
  typename std::vector<E>::const_iterator begin() const { return mData.begin(); }
  typename std::vector<E>::const_iterator end() const { return mData.end(); }

 private:
  std::vector<E> mData;
};
template <class E, size_t N>
class AutoTArray : public nsTArray<E> {};

// ---- nsString.h and its relatives ----
class nsAString {
 public:
  typedef char16_t char_type;
  typedef uint32_t size_type;
  typedef const char16_t* const_iterator;
  typedef const char16_t* const_char_iterator;
  typedef char16_t* iterator;

  nsAString() = default;
  nsAString(const char16_t* s) : mData(s) {}
  nsAString(const char16_t* s, size_t n) : mData(s, n) {}
  nsAString(const char16_t* b, const char16_t* e) : mData(b, e) {}
  nsAString(const std::u16string& s) : mData(s) {}
  nsAString(std::u16string&& s) : mData(std::move(s)) {}

  uint32_t Length() const { return uint32_t(mData.size()); }
  bool IsEmpty() const { return mData.empty(); }
  void Truncate(size_t n = 0) { mData.resize(n); }
  bool SetLength(size_t n, const mozilla::fallible_t&) {
    mData.resize(n);
    return true;
  }
  void SetLength(size_t n) { mData.resize(n); }
  void SetCapacity(size_t n) { mData.reserve(n); }
  const char16_t* get() const { return mData.c_str(); }
  const char16_t* BeginReading() const { return mData.data(); }
  const char16_t* EndReading() const { return mData.data() + mData.size(); }
  void BeginReading(const_iterator& it) const { it = BeginReading(); }
  void EndReading(const_iterator& it) const { it = EndReading(); }
  char16_t* BeginWriting() { return mData.data(); }
  char16_t CharAt(size_t i) const { return mData[i]; }
  char16_t operator[](size_t i) const { return mData[i]; }
  char16_t& operator[](size_t i) { return mData[i]; }
  char16_t First() const { return mData.front(); }
  char16_t Last() const { return mData.back(); }

  void Append(char16_t c) { mData.push_back(c); }
  void Append(const nsAString& s) { mData.append(s.mData); }
  void Append(const char16_t* s) { mData.append(s); }
  void Append(const char16_t* s, size_t n) { mData.append(s, n); }
  template <size_t N>
  void AppendLiteral(const char (&s)[N]) {
    for (size_t i = 0; i + 1 < N; ++i) mData.push_back(char16_t((unsigned char)s[i]));
  }
  template <size_t N>
  void AppendLiteral(const char16_t (&s)[N]) {
    mData.append(s, N - 1);
  }
  void AppendInt(int64_t n) {
    for (char c : std::to_string(n)) mData.push_back(char16_t(c));
  }
  void Assign(const nsAString& s) { mData = s.mData; }
  void Assign(char16_t c) { mData.assign(1, c); }
  template <size_t N>
  void AssignLiteral(const char (&s)[N]) {
    mData.clear();
    AppendLiteral(s);
  }
  bool Equals(const nsAString& s) const { return mData == s.mData; }
  bool Equals(const char16_t* s) const { return mData == s; }
  template <size_t N>
  bool EqualsLiteral(const char (&s)[N]) const {
    if (mData.size() != N - 1) return false;
    for (size_t i = 0; i + 1 < N; ++i) {
      if (mData[i] != char16_t((unsigned char)s[i])) return false;
    }
    return true;
  }
  int32_t FindChar(char16_t c, int32_t offset = 0) const {
    size_t i = mData.find(c, size_t(offset));
    return i == std::u16string::npos ? -1 : int32_t(i);
  }
  int32_t Find(const nsAString& s, int32_t offset = 0) const {
    size_t i = mData.find(s.mData, size_t(offset));
    return i == std::u16string::npos ? -1 : int32_t(i);
  }
  bool operator==(const nsAString& o) const { return mData == o.mData; }
  bool operator!=(const nsAString& o) const { return mData != o.mData; }
  nsAString& operator+=(const nsAString& s) {
    mData += s.mData;
    return *this;
  }
  nsAString& operator+=(char16_t c) {
    mData += c;
    return *this;
  }

  std::u16string mData;
};
typedef nsAString nsString;
typedef nsAString nsAutoString;
typedef nsAString nsDependentSubstring;
typedef nsAString nsDependentString;
inline nsAString operator+(const nsAString& a, const nsAString& b) { return nsAString(a.mData + b.mData); }
inline nsAString operator""_ns(const char16_t* s, size_t n) { return nsAString(s, n); }
inline const nsAString& EmptyString() {
  static const nsAString empty;
  return empty;
}

inline nsDependentSubstring Substring(const nsAString& s, uint32_t start, uint32_t len = UINT32_MAX) {
  start = std::min<uint32_t>(start, s.Length());
  return nsAString(s.mData.substr(start, len));
}
inline nsDependentSubstring Substring(const char16_t* b, const char16_t* e) { return nsAString(b, e); }
inline nsDependentSubstring StringHead(const nsAString& s, uint32_t n) { return Substring(s, 0, n); }

struct nsCaseInsensitiveStringComparatorT {};
inline constexpr nsCaseInsensitiveStringComparatorT nsCaseInsensitiveStringComparator{};
// nsUnicharUtils' ToLowerCase of one character (Unicode's simple mapping; src/host.rs)
extern "C" uint32_t mrt_to_lower_case(uint32_t c);
inline uint32_t txToLowerCase(uint32_t c) {
  if (c < 0x80) return (c >= 'A' && c <= 'Z') ? c + 32 : c;
  return mrt_to_lower_case(c);
}
// nsUnicharUtils' CaseInsensitiveCompare over aLen units: equal when each character, a surrogate
// pair as one, is equal or lowercases to the same
inline bool txCaseInsensitiveEquals(const char16_t* a, const char16_t* b, size_t aLen) {
  for (size_t i = 0; i < aLen; ++i) {
    uint32_t c1 = a[i], c2 = b[i];
    if (i + 1 < aLen && c1 >= 0xD800 && c1 < 0xDC00 && a[i + 1] >= 0xDC00 && a[i + 1] < 0xE000) {
      c1 = 0x10000 + ((c1 - 0xD800) << 10) + (a[i + 1] - 0xDC00);
      if (c2 >= 0xD800 && c2 < 0xDC00 && b[i + 1] >= 0xDC00 && b[i + 1] < 0xE000) c2 = 0x10000 + ((c2 - 0xD800) << 10) + (b[i + 1] - 0xDC00);
      ++i;
    }
    if (c1 != c2 && txToLowerCase(c1) != txToLowerCase(c2)) return false;
  }
  return true;
}
inline bool StringBeginsWith(const nsAString& s, const nsAString& prefix) {
  return s.Length() >= prefix.Length() && s.mData.compare(0, prefix.Length(), prefix.mData) == 0;
}
inline bool StringBeginsWith(const nsAString& s, const nsAString& prefix, nsCaseInsensitiveStringComparatorT) {
  if (s.Length() < prefix.Length()) return false;
  return txCaseInsensitiveEquals(s.BeginReading(), prefix.BeginReading(), prefix.Length());
}
// FindInReadable(pattern, string): whether `pattern` occurs in `string`
inline bool FindInReadable(const nsAString& aPattern, const nsAString& aSource) {
  return aSource.mData.find(aPattern.mData) != std::u16string::npos;
}

// A narrow string, as much of nsAutoCString as txDouble uses.
class nsAutoCString {
 public:
  void Append(char c) { mData.push_back(c); }
  bool IsEmpty() const { return mData.empty(); }
  uint32_t Length() const { return uint32_t(mData.size()); }
  char operator[](size_t i) const { return mData[i]; }
  const char* get() const { return mData.c_str(); }

 private:
  std::string mData;
};

// nsWhitespaceTokenizer: tokens separated by XML whitespace (space, tab, CR, LF)
class nsWhitespaceTokenizer {
 public:
  explicit nsWhitespaceTokenizer(const nsAString& aSource) : mSource(aSource.mData), mPos(0) { skip(); }
  bool hasMoreTokens() const { return mPos < mSource.size(); }
  nsDependentSubstring nextToken() {
    size_t start = mPos;
    while (mPos < mSource.size() && !isWS(mSource[mPos])) ++mPos;
    nsAString token(mSource.substr(start, mPos - start));
    skip();
    return token;
  }

 private:
  static bool isWS(char16_t c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
  void skip() {
    while (mPos < mSource.size() && isWS(mSource[mPos])) ++mPos;
  }
  std::u16string mSource;
  size_t mPos;
};

// nsContentUtils' ASCII case changes
struct nsContentUtils {
  static void ASCIIToLower(nsAString& s) {
    for (char16_t& c : s.mData) {
      if (c >= 'A' && c <= 'Z') c += 32;
    }
  }
  static void ASCIIToLower(const nsAString& s, nsAString& out) {
    out = s;
    ASCIIToLower(out);
  }
  static void ASCIIToUpper(nsAString& s) {
    for (char16_t& c : s.mData) {
      if (c >= 'a' && c <= 'z') c -= 32;
    }
  }
};

// ---- nsAtom.h, nsGkAtoms.h ----
class nsAtom {
 public:
  void AddRef() {}
  void Release() {}
  bool Equals(const nsAString& s) const { return mString == s.mData; }
  void ToString(nsAString& out) const { out.mData = mString; }
  const std::u16string& String() const { return mString; }
  explicit nsAtom(const char16_t* s) : mString(s) {}
  explicit nsAtom(const std::u16string& s) : mString(s) {}

 private:
  std::u16string mString;
};
typedef nsAtom nsStaticAtom;
// The atom of a string: the process's table, which holds nsGkAtoms' atoms too (atoms are never
// freed).
nsAtom* txAtomize(const std::u16string& s);
inline already_AddRefed<nsAtom> NS_Atomize(const nsAString& s) { return already_AddRefed<nsAtom>(txAtomize(s.mData)); }
inline already_AddRefed<nsAtom> NS_AtomizeMainThread(const nsAString& s) { return NS_Atomize(s); }
class nsDependentAtomString : public nsAString {
 public:
  explicit nsDependentAtomString(const nsAtom* a) : nsAString(a->String()) {}
};

namespace nsGkAtoms {
#define TX_GK_ATOMS(X)                                                                                    \
  X(_empty, u"") X(_asterisk, u"*") X(_and, u"and") X(_or, u"or") X(div, u"div") X(mod, u"mod")           \
  X(ancestor, u"ancestor") X(ancestorOrSelf, u"ancestor-or-self") X(attribute, u"attribute")             \
  X(child, u"child") X(descendant, u"descendant") X(descendantOrSelf, u"descendant-or-self")             \
  X(following, u"following") X(followingSibling, u"following-sibling") X(_namespace, u"namespace")      \
  X(parent, u"parent") X(preceding, u"preceding") X(precedingSibling, u"preceding-sibling")             \
  X(self, u"self") X(boolean, u"boolean") X(ceiling, u"ceiling") X(concat, u"concat")                     \
  X(contains, u"contains") X(count, u"count") X(_false, u"false") X(floor, u"floor") X(id, u"id")        \
  X(lang, u"lang") X(last, u"last") X(localName, u"local-name") X(name, u"name")                         \
  X(namespaceUri, u"namespace-uri") X(normalizeSpace, u"normalize-space") X(_not, u"not")                \
  X(number, u"number") X(position, u"position") X(round, u"round") X(startsWith, u"starts-with")         \
  X(string, u"string") X(stringLength, u"string-length") X(substring, u"substring")                      \
  X(substringAfter, u"substring-after") X(substringBefore, u"substring-before") X(sum, u"sum")           \
  X(translate, u"translate") X(_true, u"true") X(xml, u"xml")
// Each a static object, so that a pointer to it is a constant other files' static tables can hold
// whatever the order of static initialization.
#define TX_DECLARE_ATOM(name, str) \
  extern nsStaticAtom name##_atom; \
  inline constexpr nsStaticAtom* name = &name##_atom;
TX_GK_ATOMS(TX_DECLARE_ATOM)
#undef TX_DECLARE_ATOM
}  // namespace nsGkAtoms

// ---- nsNameSpaceManager.h ----
static const int32_t kNameSpaceID_Unknown = -1;
static const int32_t kNameSpaceID_None = 0;
static const int32_t kNameSpaceID_XMLNS = 1;
static const int32_t kNameSpaceID_XML = 2;
static const int32_t kNameSpaceID_XHTML = 3;
class nsNameSpaceManager {
 public:
  static nsNameSpaceManager* GetInstance();
  nsresult RegisterNameSpace(const nsAString& aURI, int32_t& aNameSpaceID);
  nsresult GetNameSpaceURI(int32_t aNameSpaceID, nsAString& aURI);
  // the id of a URI, registering it (the adapter's lookups from UTF-8 names)
  int32_t IdOf(const std::u16string& aURI);

 private:
  std::vector<std::u16string> mURIs;
};

// ---- prdtoa.h (NSPR): PR_dtoa mode 0 (the shortest digits that round-trip) and PR_strtod ----
inline void PR_dtoa(double d, int mode, int ndigits, int* decpt, int* sign, char** rve, char* buf, size_t bufsize) {
  *sign = std::signbit(d) ? 1 : 0;
  d = std::fabs(d);
  char tmp[40];
  auto r = std::to_chars(tmp, tmp + sizeof(tmp), d, std::chars_format::scientific);
  // "d[.ddd]e[+-]xx": the significant digits and the decimal exponent
  char* e = std::find(tmp, r.ptr, 'e');
  size_t n = 0;
  for (char* p = tmp; p < e && n + 1 < bufsize; ++p) {
    if (*p != '.') buf[n++] = *p;
  }
  while (n > 1 && buf[n - 1] == '0') --n;  // PR_dtoa leaves no trailing zeros
  buf[n] = 0;
  *decpt = atoi(e + 1) + 1;
  if (n == 1 && buf[0] == '0') *decpt = 1;
  *rve = buf + n;
}
inline double PR_strtod(const char* s, char** end) { return strtod(s, end); }

// ---- mozilla/Logging.h ----
namespace mozilla {
class LazyLogModule {
 public:
  explicit LazyLogModule(const char*) {}
};
}  // namespace mozilla
