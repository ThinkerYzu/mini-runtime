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
#define NS_ERROR_XSLT_PARSE_FAILURE nsresult(0x80600001)
#define NS_ERROR_XSLT_ALREADY_SET nsresult(0x80600003)
#define NS_ERROR_XSLT_EXECUTION_FAILURE nsresult(0x80600004)
#define NS_ERROR_XSLT_BAD_RECURSION nsresult(0x80600006)
#define NS_ERROR_XSLT_BAD_VALUE nsresult(0x80600007)
#define NS_ERROR_XSLT_ABORTED nsresult(0x80600009)
#define NS_ERROR_XSLT_NETWORK_ERROR nsresult(0x8060000a)
#define NS_ERROR_XSLT_WRONG_MIME_TYPE nsresult(0x8060000b)
#define NS_ERROR_XSLT_LOAD_RECURSION nsresult(0x8060000c)
#define NS_ERROR_XSLT_LOAD_BLOCKED_ERROR nsresult(0x8060001b)
#define NS_ERROR_XSLT_BAD_NODE_NAME nsresult(0x8060001e)
#define NS_ERROR_XSLT_VAR_ALREADY_SET nsresult(0x8060001f)
#define NS_ERROR_XSLT_CALL_TO_KEY_NOT_ALLOWED nsresult(0x80600020)
#define NS_XSLT_GET_NEW_HANDLER nsresult(0x00600001)
#define NS_ERROR_ILLEGAL_VALUE NS_ERROR_INVALID_ARG
#define NS_ERROR_NULL_POINTER nsresult(0x80004003)
#define NS_ERROR_ABORT nsresult(0x80004004)
#define NS_ERROR_NOT_AVAILABLE nsresult(0x80040111)
#define NS_ERROR_DOM_SYNTAX_ERR nsresult(0x8053000c)
#define NS_ERROR_DOM_INVALID_CHARACTER_ERR nsresult(0x80530005)
#define NS_ERROR_DOM_NOT_SUPPORTED_ERR nsresult(0x80530009)
#define NS_ERROR_DOM_INVALID_STATE_ERR nsresult(0x8053000b)
#define NS_ERROR_DOM_SECURITY_ERR nsresult(0x80530012)
#define NS_ERROR_DOM_TYPE_ERR nsresult(0x80570009)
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
#define NS_ENSURE_FALSE(x, ret) NS_ENSURE_TRUE(!(x), ret)
#define NS_ENSURE_STATE(x) NS_ENSURE_TRUE(x, NS_ERROR_UNEXPECTED)
#define NS_ENSURE_ARG(x) NS_ENSURE_TRUE(x, NS_ERROR_INVALID_ARG)
#define NS_WARN_IF(x) (x)
#define NS_WARNING(s) \
  do {                \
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
#define MOZ_COUNTED_DTOR(c) ~c() = default;
#define MOZ_COUNTED_DTOR_OVERRIDE(c) ~c() override = default;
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

typedef uintptr_t nsrefcnt;
// NS_INLINE_DECL_REFCOUNTING and its relatives: a plain count, deleting at zero
#define NS_INLINE_DECL_REFCOUNTING(cls, ...)       \
 public:                                           \
  nsrefcnt AddRef() { return ++mRefCnt; }          \
  nsrefcnt Release() {                             \
    nsrefcnt n = --mRefCnt;                        \
    if (n == 0) delete this;                       \
    return n;                                      \
  }                                                \
                                                   \
 protected:                                        \
  nsAutoRefCnt mRefCnt;                            \
                                                   \
 public:
#define NS_INLINE_DECL_THREADSAFE_REFCOUNTING NS_INLINE_DECL_REFCOUNTING
#define NS_INLINE_DECL_PURE_VIRTUAL_REFCOUNTING \
  virtual nsrefcnt AddRef() = 0;                \
  virtual nsrefcnt Release() = 0;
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
using nsCOMPtr = RefPtr<T>;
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
  operator void**() { return reinterpret_cast<void**>(&mRaw); }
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
  explicit nsTArray(size_t aCapacity) { mData.reserve(aCapacity); }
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
    mData.emplace_back(std::forward<T>(v));
    return &mData.back();
  }
  E* AppendElement() {
    mData.emplace_back();
    return &mData.back();
  }
  E* InsertElementAt(index_type i) { return &*mData.emplace(mData.begin() + i); }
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
  index_type IndexOf(const T& v, index_type start = 0) const {
    for (size_t i = start; i < mData.size(); ++i) {
      if (mData[i] == v) return i;
    }
    return NoIndex;
  }
  template <class T, class Comparator>
  index_type IndexOf(const T& v, index_type start, const Comparator& c) const {
    for (size_t i = start; i < mData.size(); ++i) {
      if (c.Equals(mData[i], v)) return i;
    }
    return NoIndex;
  }
  E SafeElementAt(index_type i, const E& def) const { return i < mData.size() ? mData[i] : def; }
  template <class T>
  bool RemoveElement(const T& v) {
    index_type i = IndexOf(v);
    if (i == NoIndex) return false;
    RemoveElementAt(i);
    return true;
  }
  void RemoveLastElement() { mData.pop_back(); }
  const E& LastElement() const { return mData.back(); }
  void TruncateLength(size_t n) { mData.resize(n); }
  void SetLength(size_t n) { mData.resize(n); }
  template <class T>
  E* AppendElement(T&& v, const mozilla::fallible_t&) {
    return AppendElement(std::forward<T>(v));
  }
  template <class Array>
  E* AppendElements(const Array& a) {
    for (const auto& v : a) mData.emplace_back(v);
    return mData.empty() ? nullptr : &mData.back();
  }
  E* AppendElements(size_t n) {
    size_t old = mData.size();
    mData.resize(old + n);
    return mData.data() + old;
  }
  template <class Comparator>
  void Sort(const Comparator& c) {
    std::sort(mData.begin(), mData.end(), [&](const E& a, const E& b) { return c.LessThan(a, b); });
  }
  void Sort() { std::sort(mData.begin(), mData.end()); }
  // a comparison function returning < 0, 0 or > 0
  template <class Compare>
  void StableSort(const Compare& c) {
    std::stable_sort(mData.begin(), mData.end(), [&](const E& a, const E& b) { return c(a, b) < 0; });
  }
  void SetLengthAndRetainStorage(size_t n) { mData.resize(n); }
  void Compact() { mData.shrink_to_fit(); }
  size_t Capacity() const { return mData.capacity(); }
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
// std::vector<bool> has no element addresses: the stack of booleans txExecutionState keeps
template <>
class nsTArray<bool> {
 public:
  uint32_t Length() const { return uint32_t(mData.size()); }
  bool IsEmpty() const { return mData.empty(); }
  void AppendElement(bool v) { mData.push_back(v); }
  bool PopLastElement() {
    bool v = mData.back();
    mData.pop_back();
    return v;
  }

 private:
  std::vector<bool> mData;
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
  // nsDependentSubstring(str, startPos, length)
  nsAString(const nsAString& s, uint32_t aStart, uint32_t aLength)
      : mData(s.mData.substr(std::min<size_t>(aStart, s.mData.size()), aLength)) {}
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
  bool Equals(const nsAString& s, const struct nsCaseInsensitiveStringComparatorT&) const;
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
  bool Contains(char16_t c) const { return mData.find(c) != std::u16string::npos; }
  int32_t FindCharInSet(const nsAString& aSet, int32_t aOffset = 0) const {
    size_t i = mData.find_first_of(aSet.mData, size_t(aOffset));
    return i == std::u16string::npos ? -1 : int32_t(i);
  }
  int32_t RFindChar(char16_t c) const {
    size_t i = mData.rfind(c);
    return i == std::u16string::npos ? -1 : int32_t(i);
  }
  bool SetCharAt(char16_t c, size_t i) {
    if (i >= mData.size()) return false;
    mData[i] = c;
    return true;
  }
  void Insert(char16_t c, size_t i) { mData.insert(mData.begin() + i, c); }
  void Insert(const nsAString& s, size_t i) { mData.insert(i, s.mData); }
  void Cut(size_t start, size_t n) { mData.erase(start, n); }
  void Replace(size_t start, size_t n, const nsAString& s) { mData.replace(start, n, s.mData); }
  void ReplaceChar(char16_t from, char16_t to) { std::replace(mData.begin(), mData.end(), from, to); }
  bool IsVoid() const { return false; }
  void SetIsVoid(bool) {}
  void Trim(const char* chars) {
    auto in = [&](char16_t c) { return c < 0x80 && strchr(chars, char(c)) != nullptr; };
    size_t b = 0, e = mData.size();
    while (b < e && in(mData[b])) ++b;
    while (e > b && in(mData[e - 1])) --e;
    mData = mData.substr(b, e - b);
  }
  void CompressWhitespace() {
    std::u16string out;
    bool ws = false;
    for (char16_t c : mData) {
      if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f') {
        ws = true;
      } else {
        if (ws && !out.empty()) out.push_back(' ');
        ws = false;
        out.push_back(c);
      }
    }
    mData = out;
  }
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
template <size_t N>
using nsAutoStringN = nsAString;
inline nsAString VoidString() { return nsAString(); }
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
inline const nsAString& PromiseFlatString(const nsAString& s) { return s; }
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
inline bool nsAString::Equals(const nsAString& s, const nsCaseInsensitiveStringComparatorT&) const {
  return Length() == s.Length() && txCaseInsensitiveEquals(BeginReading(), s.BeginReading(), Length());
}
inline bool StringBeginsWith(const nsAString& s, const nsAString& prefix) {
  return s.Length() >= prefix.Length() && s.mData.compare(0, prefix.Length(), prefix.mData) == 0;
}
inline bool StringBeginsWith(const nsAString& s, const nsAString& prefix, nsCaseInsensitiveStringComparatorT) {
  if (s.Length() < prefix.Length()) return false;
  return txCaseInsensitiveEquals(s.BeginReading(), prefix.BeginReading(), prefix.Length());
}
// FindInReadable(pattern, start, end): whether `pattern` occurs in [start, end); if so start and end
// become the match's
inline bool FindInReadable(const nsAString& aPattern, const char16_t*& aStart, const char16_t*& aEnd) {
  const char16_t* it = std::search(aStart, aEnd, aPattern.BeginReading(), aPattern.EndReading());
  if (it == aEnd || aPattern.IsEmpty()) return false;
  aStart = it;
  aEnd = it + aPattern.Length();
  return true;
}
// FindInReadable(pattern, string): whether `pattern` occurs in `string`
inline bool FindInReadable(const nsAString& aPattern, const nsAString& aSource) {
  return aSource.mData.find(aPattern.mData) != std::u16string::npos;
}

// A narrow string (nsACString and its relatives), as much as the engine uses.
class nsACString {
 public:
  nsACString() = default;
  nsACString(const char* s) : mData(s) {}
  nsACString(const char* s, size_t n) : mData(s, n) {}
  nsACString(const std::string& s) : mData(s) {}
  void Append(char c) { mData.push_back(c); }
  void Append(const nsACString& s) { mData += s.mData; }
  void Append(const char* s) { mData += s; }
  void Assign(const nsACString& s) { mData = s.mData; }
  void Assign(const char* s) { mData = s; }
  template <size_t N>
  void AssignLiteral(const char (&s)[N]) {
    mData.assign(s, N - 1);
  }
  template <size_t N>
  void AppendLiteral(const char (&s)[N]) {
    mData.append(s, N - 1);
  }
  template <size_t N>
  bool EqualsLiteral(const char (&s)[N]) const {
    return mData.size() == N - 1 && mData.compare(0, N - 1, s) == 0;
  }
  bool Equals(const nsACString& o) const { return mData == o.mData; }
  bool IsEmpty() const { return mData.empty(); }
  void Truncate() { mData.clear(); }
  uint32_t Length() const { return uint32_t(mData.size()); }
  char operator[](size_t i) const { return mData[i]; }
  const char* get() const { return mData.c_str(); }
  const char* BeginReading() const { return mData.data(); }
  bool operator==(const nsACString& o) const { return mData == o.mData; }

  std::string mData;
};
typedef nsACString nsCString;
typedef nsACString nsAutoCString;
template <size_t N>
using nsAutoCStringN = nsACString;
inline nsACString operator""_ns(const char* s, size_t n) { return nsACString(s, n); }
// UTF-16 to UTF-8 and back, and the lossy ASCII of a UTF-16 string (for log lines)
std::string txUTF16toUTF8(const std::u16string& s);
std::u16string txUTF8toUTF16(const std::string& s);
class NS_ConvertUTF16toUTF8 : public nsACString {
 public:
  explicit NS_ConvertUTF16toUTF8(const nsAString& s) : nsACString(txUTF16toUTF8(s.mData)) {}
};
class NS_ConvertUTF8toUTF16 : public nsAString {
 public:
  explicit NS_ConvertUTF8toUTF16(const nsACString& s) : nsAString(txUTF8toUTF16(s.mData)) {}
};
class NS_LossyConvertUTF16toASCII : public nsACString {
 public:
  explicit NS_LossyConvertUTF16toASCII(const nsAString& s) {
    for (char16_t c : s.mData) mData.push_back(char(c));
  }
};
inline void CopyUTF8toUTF16(const nsACString& s, nsAString& out) { out.mData = txUTF8toUTF16(s.mData); }
inline void CopyUTF16toUTF8(const nsAString& s, nsACString& out) { out.mData = txUTF16toUTF8(s.mData); }
inline void AppendASCIItoUTF16(const char* s, nsAString& out) {
  for (; *s; ++s) out.Append(char16_t((unsigned char)*s));
}
inline void CopyASCIItoUTF16(const char* s, nsAString& out) {
  out.Truncate();
  AppendASCIItoUTF16(s, out);
}
namespace mozilla {
inline const char* MakeStringSpan(const char* s) { return s; }
}  // namespace mozilla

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
  static nsresult CheckQName(const nsAString& aQualifiedName, bool aNamespaceAware = true,
                             const char16_t** aColon = nullptr);
  static bool IsValidNodeName(class nsAtom* aLocalName, class nsAtom* aPrefix, int32_t aNamespaceID);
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
inline already_AddRefed<nsAtom> NS_Atomize(const char* s) {
  std::u16string u;
  for (; *s; ++s) u.push_back(char16_t((unsigned char)*s));
  return already_AddRefed<nsAtom>(txAtomize(u));
}
inline already_AddRefed<nsAtom> NS_AtomizeMainThread(const nsAString& s) { return NS_Atomize(s); }
class nsDependentAtomString : public nsAString {
 public:
  explicit nsDependentAtomString(const nsAtom* a) : nsAString(a->String()) {}
};

namespace nsGkAtoms {
#define TX_GK_ATOMS(X)                                                                                    \
  X(NaN, u"NaN") X(_and, u"and") X(_asterisk, u"*") X(_default, u"default") X(_empty, u"") \
  X(_false, u"false") X(_if, u"if") X(_namespace, u"namespace") X(_not, u"not") X(_or, u"or") \
  X(_poundDefault, u"#default") X(_template, u"template") X(_true, u"true") X(ancestor, u"ancestor") \
  X(ancestorOrSelf, u"ancestor-or-self") X(any, u"any") X(applyImports, u"apply-imports") \
  X(applyTemplates, u"apply-templates") X(ascending, u"ascending") X(attribute, u"attribute") \
  X(attributeSet, u"attribute-set") X(boolean, u"boolean") X(callTemplate, u"call-template") \
  X(caseOrder, u"case-order") X(cdataSectionElements, u"cdata-section-elements") X(ceiling, u"ceiling") \
  X(child, u"child") X(choose, u"choose") X(comment, u"comment") X(concat, u"concat") \
  X(contains, u"contains") X(content, u"content") X(copy, u"copy") X(copyOf, u"copy-of") \
  X(count, u"count") X(current, u"current") X(dataType, u"data-type") X(dateTime, u"date-time") \
  X(decimalFormat, u"decimal-format") X(decimalSeparator, u"decimal-separator") \
  X(descendant, u"descendant") X(descendantOrSelf, u"descendant-or-self") X(descending, u"descending") \
  X(difference, u"difference") X(digit, u"digit") X(disableOutputEscaping, u"disable-output-escaping") \
  X(distinct, u"distinct") X(div, u"div") X(doctypePublic, u"doctype-public") \
  X(doctypeSystem, u"doctype-system") X(document, u"document") X(element, u"element") \
  X(elementAvailable, u"element-available") X(elements, u"elements") X(encoding, u"encoding") \
  X(excludeResultPrefixes, u"exclude-result-prefixes") \
  X(extensionElementPrefixes, u"extension-element-prefixes") X(fallback, u"fallback") \
  X(floor, u"floor") X(following, u"following") X(followingSibling, u"following-sibling") \
  X(forEach, u"for-each") X(format, u"format") X(formatNumber, u"format-number") X(from, u"from") \
  X(functionAvailable, u"function-available") X(generateId, u"generate-id") \
  X(groupingSeparator, u"grouping-separator") X(groupingSize, u"grouping-size") \
  X(hasSameNode, u"has-same-node") X(head, u"head") X(highest, u"highest") X(href, u"href") \
  X(html, u"html") X(httpEquiv, u"http-equiv") X(id, u"id") X(import, u"import") X(include, u"include") \
  X(indent, u"indent") X(infinity, u"infinity") X(intersection, u"intersection") X(key, u"key") \
  X(lang, u"lang") X(last, u"last") X(leading, u"leading") X(letterValue, u"letter-value") \
  X(level, u"level") X(localName, u"local-name") X(lowerFirst, u"lower-first") X(lowest, u"lowest") \
  X(match, u"match") X(max, u"max") X(mediaType, u"media-type") X(message, u"message") X(meta, u"meta") \
  X(method, u"method") X(min, u"min") X(minusSign, u"minus-sign") X(mod, u"mod") X(mode, u"mode") \
  X(multiple, u"multiple") X(name, u"name") X(namespaceAlias, u"namespace-alias") \
  X(namespaceUri, u"namespace-uri") X(no, u"no") X(nodeSet, u"node-set") \
  X(normalizeSpace, u"normalize-space") X(number, u"number") X(objectType, u"object-type") \
  X(omitXmlDeclaration, u"omit-xml-declaration") X(order, u"order") X(otherwise, u"otherwise") \
  X(output, u"output") X(param, u"param") X(parent, u"parent") \
  X(patternSeparator, u"pattern-separator") X(perMille, u"per-mille") X(percent, u"percent") \
  X(position, u"position") X(preceding, u"preceding") X(precedingSibling, u"preceding-sibling") \
  X(preserve, u"preserve") X(preserveSpace, u"preserve-space") X(priority, u"priority") \
  X(processingInstruction, u"processing-instruction") X(replace, u"replace") X(result, u"result") \
  X(resultPrefix, u"result-prefix") X(round, u"round") X(select, u"select") X(self, u"self") \
  X(single, u"single") X(sort, u"sort") X(space, u"space") X(split, u"split") \
  X(standalone, u"standalone") X(startsWith, u"starts-with") X(string, u"string") \
  X(stringLength, u"string-length") X(stripSpace, u"strip-space") X(stylesheet, u"stylesheet") \
  X(stylesheetPrefix, u"stylesheet-prefix") X(substring, u"substring") \
  X(substringAfter, u"substring-after") X(substringBefore, u"substring-before") X(sum, u"sum") \
  X(systemProperty, u"system-property") X(table, u"table") X(tbody, u"tbody") \
  X(terminate, u"terminate") X(test, u"test") X(text, u"text") X(token, u"token") \
  X(tokenize, u"tokenize") X(tr, u"tr") X(trailing, u"trailing") X(transform, u"transform") \
  X(transformiix, u"transformiix") X(translate, u"translate") \
  X(unparsedEntityUri, u"unparsed-entity-uri") X(upperFirst, u"upper-first") X(use, u"use") \
  X(useAttributeSets, u"use-attribute-sets") X(value, u"value") X(valueOf, u"value-of") \
  X(variable, u"variable") X(vendor, u"vendor") X(vendorUrl, u"vendor-url") X(version, u"version") \
  X(when, u"when") X(withParam, u"with-param") X(xml, u"xml") X(xmlns, u"xmlns") X(yes, u"yes") \
  X(zeroDigit, u"zero-digit")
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
  auto r = std::to_chars(tmp, tmp + sizeof(tmp) - 1, d, std::chars_format::scientific);
  *r.ptr = 0;  // (atoi below reads the exponent up to the end)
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

// ======== What dom/xslt/xslt and dom/xslt/base add (XSLTProcessor) ========

#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <variant>

#define NS_INT32_TO_PTR(x) ((void*)(intptr_t)(x))
#define NS_IF_RELEASE(p) \
  do {                   \
    if (p) (p)->Release(); \
    (p) = nullptr;       \
  } while (0)
#define MOZ_COUNT_CTOR_INHERITED(c, b) \
  do {                                 \
  } while (0)
#define MOZ_COUNT_DTOR_INHERITED(c, b) \
  do {                                 \
  } while (0)
#define NS_ERROR_NOT_INITIALIZED nsresult(0xc1f30001)
#define NS_ERROR_GET_CODE(err) ((err) & 0xffff)
#define NS_ERROR_GET_MODULE(err) ((((err) >> 16) - 0x45) & 0x1fff)
#define MOZ_RELEASE_ASSERT(...) \
  do {                          \
  } while (0)
#define MOZ_DIAGNOSTIC_ASSERT(...) \
  do {                             \
  } while (0)
#define MOZ_FALLTHROUGH [[fallthrough]]
#define MOZ_CAN_RUN_SCRIPT
#define MOZ_CAN_RUN_SCRIPT_BOUNDARY
#define MOZ_KNOWN_LIVE
#define MOZ_NON_OWNING_REF
#define MOZ_RAII

// ---- mozilla/Logging.h: the engine's log lines are dropped ----
namespace mozilla {
enum class LogLevel { Disabled = 0, Error, Warning, Info, Debug, Verbose };
}  // namespace mozilla
#define MOZ_LOG(module, level, args) \
  do {                               \
  } while (0)
#define MOZ_LOG_TEST(module, level) false

// ---- mozilla/CheckedInt.h ----
namespace mozilla {
template <class T>
class CheckedInt {
 public:
  CheckedInt() : mValue(0), mValid(true) {}
  CheckedInt(uint64_t v) : mValue(T(v)), mValid(v <= std::numeric_limits<T>::max()) {}
  bool isValid() const { return mValid; }
  T value() const { return mValue; }
  CheckedInt operator*(uint64_t o) const { return combine(uint64_t(mValue) * o, o != 0 && uint64_t(mValue) * o / o != mValue); }
  CheckedInt operator*(const CheckedInt& o) const { CheckedInt r = *this * uint64_t(o.mValue); r.mValid &= o.mValid; return r; }
  CheckedInt operator+(uint64_t o) const { return combine(uint64_t(mValue) + o, false); }
  CheckedInt operator-(uint64_t o) const { return combine(uint64_t(mValue) - o, o > mValue); }
  CheckedInt& operator-=(uint64_t o) { return *this = *this - o; }
  CheckedInt& operator+=(uint64_t o) { return *this = *this + o; }
  CheckedInt& operator--() { return *this = *this - 1; }
  CheckedInt& operator++() { return *this = *this + 1; }
  CheckedInt operator--(int) { CheckedInt r = *this; --*this; return r; }

 private:
  CheckedInt combine(uint64_t v, bool overflow) const {
    CheckedInt r(v);
    r.mValid = r.mValid && mValid && !overflow;
    return r;
  }
  T mValue;
  bool mValid;
};
typedef CheckedInt<uint32_t> CheckedUint32;
template <class T>
UniquePtr<T> MakeUniqueFallible(size_t n) {
  return UniquePtr<T>(new std::remove_extent_t<T>[n]());
}
}  // namespace mozilla

// ---- mozilla/Variant.h, mozilla/Result.h ----
namespace mozilla {
template <class... Ts>
class Variant {
 public:
  template <class T>
  Variant(T&& v) : mV(std::forward<T>(v)) {}
  template <class T>
  bool is() const { return std::holds_alternative<T>(mV); }
  template <class T>
  T& as() { return std::get<T>(mV); }
  template <class T>
  const T& as() const { return std::get<T>(mV); }

 private:
  std::variant<Ts...> mV;
};
template <class E>
struct GenericErrorResult {
  E mErr;
};
template <class E>
GenericErrorResult<E> Err(E e) {
  return GenericErrorResult<E>{e};
}
struct Ok {};
template <class V, class E>
class Result {
 public:
  Result(const V& v) : mV(v), mOk(true) {}
  Result(V&& v) : mV(std::move(v)), mOk(true) {}
  template <class E2>
  Result(GenericErrorResult<E2> e) : mE(e.mErr), mOk(false) {}
  bool isOk() const { return mOk; }
  bool isErr() const { return !mOk; }
  V unwrap() { return std::move(*mV); }
  V& inspect() { return *mV; }
  E unwrapErr() const { return mE; }
  E inspectErr() const { return mE; }

 private:
  std::optional<V> mV;
  E mE{};
  bool mOk;
};
template <class E>
class Result<Ok, E> {
 public:
  Result(Ok) : mOk(true) {}
  template <class E2>
  Result(GenericErrorResult<E2> e) : mE(e.mErr), mOk(false) {}
  bool isOk() const { return mOk; }
  bool isErr() const { return !mOk; }
  E unwrapErr() const { return mE; }

 private:
  E mE{};
  bool mOk;
};
}  // namespace mozilla
#define MOZ_TRY(expr)                 \
  do {                                \
    nsresult tx_rv_ = (expr);         \
    if (NS_FAILED(tx_rv_)) return tx_rv_; \
  } while (0)

// ---- mozilla/HashFunctions.h, PLDHashTable, nsTHashtable, nsTHashMap, nsTHashSet ----
typedef uint32_t PLDHashNumber;
namespace mozilla {
inline PLDHashNumber txHashMix(PLDHashNumber h, uint64_t v) {
  return PLDHashNumber((h ^ (v + 0x9e3779b9 + (h << 6) + (h >> 2))) * 0x9E3779B9u);
}
template <class T>
uint64_t txHashValue(T v) {
  if constexpr (std::is_pointer_v<T>) {
    return uint64_t(uintptr_t(v));
  } else {
    return uint64_t(v);
  }
}
template <class... Ts>
PLDHashNumber AddToHash(PLDHashNumber h, Ts... v) {
  ((h = txHashMix(h, txHashValue(v))), ...);
  return h;
}
template <class... Ts>
PLDHashNumber HashGeneric(Ts... v) {
  return AddToHash(PLDHashNumber(0), v...);
}
inline PLDHashNumber HashString(const nsAString& s) {
  return PLDHashNumber(std::hash<std::u16string>()(s.mData));
}
inline PLDHashNumber HashString(const char16_t* s, size_t n) {
  return PLDHashNumber(std::hash<std::u16string>()(std::u16string(s, n)));
}
}  // namespace mozilla
struct PLDHashEntryHdr {};
// nsTHashtable<Entry>: entries keyed by Entry::KeyType, made with Entry(KeyTypePointer). Entries
// are owned by the table and keep their address until removed.
template <class Entry>
class nsTHashtable {
 public:
  typedef typename Entry::KeyType KeyType;
  nsTHashtable() = default;
  explicit nsTHashtable(uint32_t) {}
  Entry* GetEntry(KeyType aKey) const {
    auto range = mMap.equal_range(Entry::HashKey(Entry::KeyToPointer(aKey)));
    for (auto it = range.first; it != range.second; ++it) {
      if (it->second->KeyEquals(Entry::KeyToPointer(aKey))) return it->second.get();
    }
    return nullptr;
  }
  Entry* PutEntry(KeyType aKey) {
    if (Entry* e = GetEntry(aKey)) return e;
    auto p = std::make_unique<Entry>(Entry::KeyToPointer(aKey));
    Entry* e = p.get();
    mMap.emplace(Entry::HashKey(Entry::KeyToPointer(aKey)), std::move(p));
    return e;
  }
  Entry* PutEntry(KeyType aKey, const mozilla::fallible_t&) { return PutEntry(aKey); }
  void Clear() { mMap.clear(); }
  uint32_t Count() const { return uint32_t(mMap.size()); }

 private:
  std::unordered_multimap<PLDHashNumber, std::unique_ptr<Entry>> mMap;
};
struct txU16Hash {
  size_t operator()(const nsAString& s) const { return std::hash<std::u16string>()(s.mData); }
};
template <class K>
struct txHashOf {
  typedef std::hash<K> type;
};
template <>
struct txHashOf<nsAString> {
  typedef txU16Hash type;
};
// nsTHashMap<K, V>: what txExecutionState's loaded-documents table uses
template <class K, class V>
class nsTHashMap {
 public:
  nsTHashMap() = default;
  explicit nsTHashMap(uint32_t) {}
  class EntryHandle {
   public:
    EntryHandle(nsTHashMap& aMap, const K& aKey) : mMap(aMap), mKey(aKey) {}
    bool HasEntry() const { return mMap.mMap.count(mKey) != 0; }
    V& Insert(V&& v) { return mMap.mMap.insert_or_assign(mKey, std::move(v)).first->second; }
    V& Data() { return mMap.mMap.at(mKey); }

   private:
    nsTHashMap& mMap;
    K mKey;
  };
  template <class F>
  auto WithEntryHandle(const K& aKey, F&& f) {
    EntryHandle h(*this, aKey);
    return f(h);
  }
  template <class F>
  V& LookupOrInsertWith(const K& aKey, F&& f) {
    auto it = mMap.find(aKey);
    if (it != mMap.end()) return it->second;
    return mMap.emplace(aKey, f()).first->second;
  }
  V* Lookup(const K& aKey) {
    auto it = mMap.find(aKey);
    return it == mMap.end() ? nullptr : &it->second;
  }
  bool Get(const K& aKey, V* aOut) const {
    auto it = mMap.find(aKey);
    if (it == mMap.end()) return false;
    if (aOut) *aOut = it->second;
    return true;
  }
  void InsertOrUpdate(const K& aKey, V v) { mMap.insert_or_assign(aKey, std::move(v)); }
  bool Contains(const K& aKey) const { return mMap.count(aKey) != 0; }
  void Remove(const K& aKey) { mMap.erase(aKey); }
  void Clear() { mMap.clear(); }
  uint32_t Count() const { return uint32_t(mMap.size()); }

 private:
  std::unordered_map<K, V, typename txHashOf<K>::type> mMap;
};
template <class K>
class nsTHashSet {
 public:
  bool EnsureInserted(const K& k) { return mSet.insert(k).second; }
  bool Contains(const K& k) const { return mSet.count(k) != 0; }

 private:
  std::unordered_set<K, typename txHashOf<K>::type> mSet;
};

// ---- mozilla/EnumeratedArray.h ----
namespace mozilla {
template <class Enum, class T, size_t N = size_t(Enum::Count)>
class EnumeratedArray {
 public:
  T& operator[](Enum e) { return mArray[size_t(e)]; }
  const T& operator[](Enum e) const { return mArray[size_t(e)]; }

 private:
  T mArray[N];
};
}  // namespace mozilla

// ---- mozilla/dom/ReferrerPolicyBinding.h: only passed through (the loads are the runtime's) ----
namespace mozilla::dom {
enum class ReferrerPolicy : uint8_t { _empty, No_referrer, No_referrer_when_downgrade, Origin, Origin_when_cross_origin, Unsafe_url, Same_origin, Strict_origin, Strict_origin_when_cross_origin };
}  // namespace mozilla::dom

// ---- nsNameSpaceManager.h's built-in ids after XHTML ----
static const int32_t kNameSpaceID_XLink = 4;
static const int32_t kNameSpaceID_XSLT = 5;
static const int32_t kNameSpaceID_MathML = 6;
static const int32_t kNameSpaceID_RDF = 7;
static const int32_t kNameSpaceID_XUL = 8;
static const int32_t kNameSpaceID_SVG = 9;

// ---- nsRFPService.h, mozilla/intl/LocaleService.h, mozilla/intl/Collator.h ----
// Sorting text (xsl:sort) collates as Firefox's ICU collator does, with the runtime's Intl.Collator
// (the call's mrt_xslt::Hooks, txMrtXSLTProcessor.cpp): a locale it refuses makes TryCreate fail.
namespace mozilla {
enum class RFPTarget { JSLocale };
class nsRFPService {
 public:
  static nsACString GetSpoofedJSLocale() { return nsACString("en-US"); }
};
namespace dom {
// What the engine asks of a node's owner document: only whether it resists fingerprinting.
class Document {
 public:
  bool ShouldResistFingerprinting(RFPTarget) const { return false; }
};
}  // namespace dom
}  // namespace mozilla
// The runtime's collation: whether `locale` makes a collator, and the comparison of a and b with
// base sensitivity in it.
bool txCollatorValid(const std::string& aLocale);
int32_t txCollatorCompare(const std::string& aLocale, const std::u16string& a, const std::u16string& b);
namespace mozilla::intl {
enum class CollatorSensitivity { Base, Accent, Case, Variant };
struct CollatorOptions {
  CollatorSensitivity sensitivity = CollatorSensitivity::Variant;
};
class Collator {
 public:
  static Result<UniquePtr<Collator>, nsresult> TryCreate(const nsACString& aLocale, const CollatorOptions&) {
    if (aLocale.IsEmpty() || !txCollatorValid(aLocale.mData)) return Err(NS_ERROR_FAILURE);
    auto c = MakeUnique<Collator>();
    c->mLocale = aLocale.mData;
    return Result<UniquePtr<Collator>, nsresult>(std::move(c));
  }
  int32_t CompareUTF16(const nsAString& a, const nsAString& b) const { return txCollatorCompare(mLocale, a.mData, b.mData); }

  std::string mLocale;
};
class LocaleService {
 public:
  static LocaleService* GetInstance() {
    static LocaleService s;
    return &s;
  }
  void GetAppLocaleAsBCP47(nsACString& aOut) { aOut.Assign("en-US"); }
};
}  // namespace mozilla::intl

// ---- nsIConsoleService.h: xsl:message goes to Firefox's browser console, which a page does not
// see; here there is no such service ----
class nsIConsoleService {
 public:
  void AddRef() {}
  void Release() {}
  void LogStringMessage(const char16_t*) {}
};
inline std::nullptr_t do_GetService(const char*) { return nullptr; }

// ---- nsIContent: what txIdPattern asks of an element (txMrtXPathTreeWalker.cpp) ----
class nsIContent {
 public:
  nsAtom* GetID() const;
  uint32_t mNode = 0;
};
