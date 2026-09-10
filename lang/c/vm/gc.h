/**
 * Copyright 2025 Zhang Qinghua
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef __GC_GC_H__
#define __GC_GC_H__

#include <array>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#ifdef __linux__
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace lang {
namespace vm {

class GcCollector;
class VM;  // Forward declaration (defined in vm.h)

// ========== Forward declarations of types that embed GcHeader ==========

struct Slot;  // Forward declaration (defined in vm.h)
struct Object;
struct List;
struct Dict;
struct Set;
struct GcString;
struct GcBytes;

// ========== GcType enum (generated from gc_type.list) ==========

#define GCTYPE(t) GcType_##t,
enum GcType {
#include "vm/gc_type.list"
  GcType_Count
};
#undef GCTYPE

// ========== GcHeader embedded as first field in all GC-managed types ==========

struct GcHeader {
  int refcount;
  GcType type;
  bool marked;
  GcHeader *prev;
  GcHeader *next;
};

static constexpr int kInternedFlag = 0x40000000;

inline bool IsInterned(const GcHeader *h) { return h != nullptr && (h->refcount & kInternedFlag); }

inline void SetInterned(GcHeader *h) {
  if (h != nullptr) {
    h->refcount |= kInternedFlag;
  }
}

// ========== GcRef / GcUnref ==========

inline void GcRef(GcHeader *h) {
  if (h != nullptr) {
    ++h->refcount;
  }
}

inline void GcUnref(GcHeader *h);

// ========== SlabAllocator ==========
//
// Size-classed slab allocator for GC objects. Each size class has a bucket
// with an intrusive freelist and a linked list of slab pages (64 KB chunks
// carved into same-sized slots). Alloc pops from the freelist (or carves a
// new page); Free pushes back to the freelist. No malloc/free/trim on the
// hot path - memory is reused indefinitely within the slab. Slab pages are
// reclaimed by the OS at process exit (see ~GcCollector).
//
// Size classes (determined at compile time from sizeof(T)):
//   0:  64 B  - GcString (64)
//   1:  96 B  - List (88), Dict (72), Set (72)
//   2: 128 B  - HeapFrame (128), ExceptionInfo (112)
//   3: 176 B  - Object (168)
// Larger sizes fall back to malloc/free.

class SlabAllocator {
 public:
  void *Alloc(size_t size) {
    int idx = BucketIndex(size);
    if (idx < 0) {
#ifdef ALANG_GC_DEBUG
      mallocAllocBytes_ += size;
      ++mallocAllocs_;
#endif
      auto *p = std::malloc(size);
      if (p == nullptr) {
        throw std::bad_alloc();
      }
      return p;
    }
    Bucket &b = buckets_[idx];
    if (b.freelist != nullptr) {
      void *mem = b.freelist;
      b.freelist = b.freelist->next;
      return mem;
    }
    return CarveNewSlot(b);
  }

  void Free(void *ptr, size_t size) {
    int idx = BucketIndex(size);
    if (idx < 0) {
#ifdef ALANG_GC_DEBUG
      mallocFreeBytes_ += size;
      ++mallocFrees_;
#endif
      std::free(ptr);
      return;
    }
    Bucket &b = buckets_[idx];
    auto *node = reinterpret_cast<FreeNode *>(ptr);
    node->next = b.freelist;
    b.freelist = node;
  }

  size_t PageCount() const {
    size_t total = 0;
    for (const auto &b : buckets_) {
      total += b.pageCount;
    }
    return total;
  }

#ifdef ALANG_GC_DEBUG
  size_t MallocAllocBytes() const { return mallocAllocBytes_; }
  size_t MallocFreeBytes() const { return mallocFreeBytes_; }
  size_t MallocAllocs() const { return mallocAllocs_; }
  size_t MallocFrees() const { return mallocFrees_; }
#endif

 private:
#ifdef ALANG_GC_DEBUG
  size_t mallocAllocBytes_{0};
  size_t mallocFreeBytes_{0};
  size_t mallocAllocs_{0};
  size_t mallocFrees_{0};
#endif
  struct FreeNode {
    FreeNode *next;
  };

  struct SlabPage {
    SlabPage *next;
    // slots carved immediately after this header
    char *Slots() { return reinterpret_cast<char *>(this) + sizeof(SlabPage); }
  };

  struct Bucket {
    FreeNode *freelist{nullptr};
    SlabPage *pages{nullptr};
    size_t slotSize{0};
    size_t slotsPerPage{0};
    size_t pageCount{0};
  };

  static constexpr size_t kSlabPageSize = 64 * 1024;  // 64 KB

  // Bucket 3 covers the largest GC header (Object); buckets 4+ cover the
  // small/medium internal buffers of GC objects (flat hash map bucket arrays,
  // flatAttrs/elements vectors, including list-concat capacity doubling) so
  // they are pooled and reused instead of churning the global allocator.
  // Larger sizes fall back to malloc/free.
  std::array<Bucket, 12> buckets_;

  static int BucketIndex(size_t size) {
    if (size <= 64) {
      return 0;
    }
    if (size <= 96) {
      return 1;
    }
    if (size <= 128) {
      return 2;
    }
    if (size <= 176) {
      return 3;
    }
    if (size <= 256) {
      return 4;
    }
    if (size <= 384) {
      return 5;
    }
    if (size <= 512) {
      return 6;
    }
    if (size <= 768) {
      return 7;
    }
    if (size <= 1024) {
      return 8;
    }
    if (size <= 2048) {
      return 9;
    }
    if (size <= 4096) {
      return 10;
    }
    if (size <= 8192) {
      return 11;
    }
    return -1;  // fallback to malloc
  }

  static void *AllocPage() {
#ifdef __linux__
    void *p = ::mmap(nullptr, kSlabPageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
      throw std::bad_alloc();
    }
    return p;
#else
    auto *p = std::malloc(kSlabPageSize);
    if (p == nullptr) {
      throw std::bad_alloc();
    }
    return p;
#endif
  }

  void InitBucket(Bucket &b, size_t slotSize) {
    b.slotSize = slotSize;
    b.slotsPerPage = (kSlabPageSize - sizeof(SlabPage)) / slotSize;
    if (b.slotsPerPage == 0) {
      b.slotsPerPage = 1;
    }
  }

  void *CarveNewSlot(Bucket &b) {
    if (b.slotSize == 0) {
      size_t sizes[] = {64, 96, 128, 176, 256, 384, 512, 768, 1024, 2048, 4096, 8192};
      for (size_t i = 0; i < buckets_.size(); ++i) {
        if (&b == &buckets_[i]) {
          InitBucket(b, sizes[i]);
          break;
        }
      }
    }
    auto *raw = AllocPage();
    auto *page = reinterpret_cast<SlabPage *>(raw);
    page->next = b.pages;
    b.pages = page;
    ++b.pageCount;
    char *base = page->Slots();
    for (size_t i = 1; i < b.slotsPerPage; ++i) {
      auto *node = reinterpret_cast<FreeNode *>(base + i * b.slotSize);
      node->next = b.freelist;
      b.freelist = node;
    }
    return base;
  }
};

// ========== GcCollector ==========

class GcCollector {
 public:
  static GcCollector &instance() {
    static GcCollector gc;
    return gc;
  }

  void RegisterObject(GcHeader *obj) {
    obj->next = sentinel_.next;
    obj->prev = &sentinel_;
    sentinel_.next->prev = obj;
    sentinel_.next = obj;
  }

  // Visit every live GC heap object. Used by VM cleanup (e.g., to free native
  // coroutine contexts held in HeapFrames before ReleaseAll frees the heap).
  template <typename Fn>
  void ForEachObject(Fn &&fn) {
    GcHeader *cur = sentinel_.next;
    while (cur != &sentinel_) {
      GcHeader *next = cur->next;
      fn(cur);
      cur = next;
    }
  }

  // Reset every object's mark bit to false at the start of the mark phase so
  // objects marked=true by GcNew don't bypass tracing.
  void ClearAllMarks() {
    for (GcHeader *c = sentinel_.next; c != &sentinel_; c = c->next) {
      c->marked = false;
    }
  }

  // Declared here, defined in gc.cc (needs full type definitions)
  void FreeObject(GcHeader *obj);
  void Collect();
  void SweepPhase();
  void TraceSlot(const Slot &slot);
  void TraceObject(GcHeader *obj);
  void UnrefChildSlots(GcHeader *obj);
  void ClearChildSlots(GcHeader *obj);
  void DecRefChildStrings(GcHeader *obj);
  void CallFinalizer(GcHeader *obj);

  // Release every GC object on the heap. Called by ~VM() after all roots
  // are cleared so that objects' malloc-backed internal buffers (FlatHashMap
  // buckets, std::vector elements, std::string data) are freed, which ASAN
  // tracks. Slab pages themselves are reclaimed by the OS at process exit.
  // Must be called before SetVM(nullptr) — CallFinalizer needs vm_.
  void ReleaseAll();

  void OnAlloc();  // Defined in gc.cc (needs full VM type)

  // GC re-entrancy guard: defer sweep when C++ code holds GC references
  // in local variables invisible to GcMarkRoots.
  void DisableGC() { ++gcDisableCount_; }
  void EnableGC();  // Defined in gc.cc (needs full VM type)
  int gcDisableCount() const { return gcDisableCount_; }

  // Temporary GC roots: an object created in C++ but not yet reachable from
  // VM roots (stack/frames/modules) can be registered here so GcMarkRoots
  // traces it during a sweep that fires while the C++ code is mid-operation.
  // This replaces a full GcGuard for the list/set/dict intrinsics: the object
  // is rooted the moment it exists, so GC may run freely (and collect orphaned
  // containers) instead of being deferred for the whole intrinsic body.
  void AddTempRoot(GcHeader *h) { tempRoots_.push_back(h); }
  const std::vector<GcHeader *> &TempRoots() const { return tempRoots_; }
  void RemoveTempRoot(GcHeader *h) {
    for (size_t i = tempRoots_.size(); i > 0; --i) {
      if (tempRoots_[i - 1] == h) {
        tempRoots_.erase(tempRoots_.begin() + (i - 1));
        return;
      }
    }
  }

  // RAII guard for AddTempRoot/RemoveTempRoot. Ensures the temp root is always
  // removed, even if an exception is thrown between Add and Remove.
  class TempRootGuard {
   public:
    explicit TempRootGuard(GcHeader *h) : h_(h) { GcCollector::instance().AddTempRoot(h_); }
    ~TempRootGuard() { GcCollector::instance().RemoveTempRoot(h_); }
    TempRootGuard(const TempRootGuard &) = delete;
    TempRootGuard &operator=(const TempRootGuard &) = delete;

   private:
    GcHeader *h_;
  };

  void SetVM(VM *vm) { vm_ = vm; }
  VM *vm() { return vm_; }
  void SetThreshold(int threshold) {
    gcThreshold_ = threshold;
    fixedMode_ = true;  // SetThreshold forces fixed-threshold mode
  }
  int threshold() const { return gcThreshold_; }
  int allocCount() const { return allocCount_; }

  SlabAllocator &slab() { return slab_; }
  size_t PageCount() const { return slab_.PageCount(); }

#ifdef ALANG_GC_DEBUG
  void DumpDiagnostics() const;  // defined in gc.cc
#endif

 private:
  ~GcCollector() {
    // Deliberately do NOT free slab pages here. The GcCollector is a
    // function-local static whose destructor runs during __cxa_atexit /
    // library teardown, which may precede destruction of still-alive VMs
    // (e.g., Python bindings destroy VMs in __run_exit_handlers). Freeing
    // pages here would leave VM destructors writing into released memory.
    // Pages are reclaimed by the OS at process exit.
  }
  GcCollector() {
    sentinel_.next = &sentinel_;
    sentinel_.prev = &sentinel_;
    InitThreshold();
  }

  void InitThreshold() {
    // Default: adaptive mode with growth factor 2.0
    growthFactor_ = 2.0;
    gcThreshold_ = 100000;  // Initial threshold (same as the fixed default)
    fixedMode_ = false;
    // If ALANG_GC_THRESHOLD is set, use fixed-threshold mode
    const char *env = std::getenv("ALANG_GC_THRESHOLD");
    if (env != nullptr) {
      gcThreshold_ = std::stoi(env);
      fixedMode_ = true;
    }
    // If ALANG_GC_GROWTH is set, override growth factor (adaptive mode)
    const char *growthEnv = std::getenv("ALANG_GC_GROWTH");
    if (growthEnv != nullptr) {
      growthFactor_ = std::stod(growthEnv);
    }
  }

  void AdjustThreshold();

  GcHeader sentinel_;
  SlabAllocator slab_;
  VM *vm_{nullptr};
  int allocCount_{0};
  int gcThreshold_;
  double growthFactor_;
  bool fixedMode_;
  int gcDisableCount_{0};
  bool gcDeferred_{false};
  std::vector<GcHeader *> tempRoots_;
  // Reusable buffer for SweepPhase to avoid malloc/free churn on every sweep
  // (under ASan, freed buffers go to quarantine, inflating RSS). Cleared
  // (not freed) at the start of each sweep; capacity is reused.
  std::vector<GcHeader *> sweepBuffer_;
};

// ========== GcGuard: RAII re-entrancy guard ==========
//
// Prevents GC sweep while C++ code holds GC-referenced Slots in
// local variables not visible to GcMarkRoots. Deferred GC runs
// when the guard goes out of scope.
class GcGuard {
 public:
  GcGuard() { gc_.DisableGC(); }
  ~GcGuard() { gc_.EnableGC(); }
  GcGuard(const GcGuard &) = delete;
  GcGuard &operator=(const GcGuard &) = delete;

 private:
  GcCollector &gc_ = GcCollector::instance();
};

// ========== SlabAlloc: allocator routed through the GC slab ==========
//
// GC-managed objects (Object/Dict/Set) own internal heap buffers (flat hash
// map bucket arrays, flatAttrs vectors). Using this allocator for those
// buffers pools them through the slab so a freed object's buffers are reused
// by the next object instead of being returned to the global allocator. This
// bounds memory to the peak live set and avoids churning the global allocator
// (which, under ASan, keeps every freed buffer in its quarantine, inflating
// RSS). Sizes beyond the slab's largest bucket fall back to malloc/free.
template <typename T>
struct SlabAlloc {
  using value_type = T;

  SlabAlloc() = default;
  template <typename U>
  SlabAlloc(const SlabAlloc<U> &) noexcept {}

  T *allocate(std::size_t n) {
    void *p = GcCollector::instance().slab().Alloc(n * sizeof(T));
    return static_cast<T *>(p);
  }

  void deallocate(T *p, std::size_t n) noexcept { GcCollector::instance().slab().Free(p, n * sizeof(T)); }

  template <typename U>
  bool operator==(const SlabAlloc<U> &) const noexcept {
    return true;
  }
  template <typename U>
  bool operator!=(const SlabAlloc<U> &) const noexcept {
    return false;
  }
};

// ========== GcStrData: slab-routed string buffer ==========
//
// GcString's char buffer uses SlabAlloc<char> instead of std::allocator<char>,
// so large (non-SSO) strings are pooled through the slab and reused when freed
// instead of being returned to the global allocator. Under ASan the global
// allocator keeps every freed buffer in its quarantine, inflating RSS linearly
// (the mem_suite rc_string FAIL_LEAK). Sizes beyond the slab's largest bucket
// fall back to malloc/free via SlabAlloc. SlabAlloc is stateless, so libc++'s
// EBO keeps sizeof(GcStrData) == sizeof(std::string) == 24.
using SlabCharAlloc = SlabAlloc<char>;
using GcStrData = std::basic_string<char, std::char_traits<char>, SlabCharAlloc>;

// ========== GcString ==========

// UTF-8 codepoint utilities (free functions, operate on any byte string).
// A "codepoint" here means one Unicode scalar value, encoded as 1-4 UTF-8
// bytes. Continuation bytes (0x80-0xBF) do NOT start a new codepoint.
//
// ALang strings are sequences of
// codepoints, not bytes. s.len returns the codepoint count; s[i] returns
// the i-th codepoint as a complete character. Byte-level access is via
// s.byteLen / s.byte(i) / s.bytes(). These helpers convert between
// codepoint indices and byte positions.

// Byte length of the UTF-8 character whose start byte is str[pos].
// Returns 0 if pos >= str.size(). For invalid bytes 0x80-0xBF (continuation
// without a preceding start) or 0xF8-0xFF (never valid), returns 1 so the
// caller advances and the bad byte is treated as one "codepoint".
inline size_t Utf8CharByteLen(std::string_view str, size_t pos) {
  if (pos >= str.size()) {
    return 0;
  }
  unsigned char c = static_cast<unsigned char>(str[pos]);
  if (c < 0x80) {
    return 1;
  }
  if (c >= 0xC0 && c <= 0xDF) {
    return 2;
  }
  if (c >= 0xE0 && c <= 0xEF) {
    return 3;
  }
  if (c >= 0xF0 && c <= 0xF7) {
    return 4;
  }
  return 1;
}

// Byte length of the maximal VALID UTF-8 sequence starting at pos; 1 for any
// byte that does not begin one (ASCII, lone continuation 0x80-0xBF, invalid
// lead 0xF8-0xFF, truncated or malformed sequence, overlong, surrogate).
// This is THE codepoint-stepping rule for arbitrary byte strings: a string
// that carries raw (invalid UTF-8) bytes -- e.g. a readRaw result -- has
// every byte accounted for as exactly one codepoint (reported as U+FFFD by
// ord(), decoded as U+FFFD by bytes.decode(replace)), so no byte is ever
// skipped by len/s[i]/iteration and no codepoint walk reads out of bounds.
// For valid UTF-8 this equals Utf8CharByteLen.
inline size_t ValidSeqLenAt(std::string_view str, size_t pos) {
  if (pos >= str.size()) {
    return 0;
  }
  unsigned char c = static_cast<unsigned char>(str[pos]);
  if (c < 0x80) {
    return 1;
  }
  size_t seqLen = Utf8CharByteLen(str, pos);
  if (seqLen == 1) {
    // Lone continuation (0x80-0xBF) or invalid lead (0xF8-0xFF).
    return 1;
  }
  if (pos + seqLen > str.size()) {
    return 1;  // truncated sequence
  }
  for (size_t k = 1; k < seqLen; ++k) {
    unsigned char cc = static_cast<unsigned char>(str[pos + k]);
    if (cc < 0x80 || cc > 0xBF) {
      return 1;  // malformed: continuation byte missing
    }
  }
  if (seqLen == 2) {
    if (c < 0xC2) {
      return 1;  // overlong 0xC0/0xC1
    }
  } else if (seqLen == 3) {
    unsigned char c1 = static_cast<unsigned char>(str[pos + 1]);
    if ((c == 0xE0 && c1 < 0xA0) || (c == 0xED && c1 > 0x9F)) {
      return 1;  // overlong / surrogate D800-DFFF
    }
  } else if (seqLen == 4) {
    if (c > 0xF4) {
      return 1;  // 0xF5-0xF7 cannot encode <= U+10FFFF: invalid leads
    }
    unsigned char c1 = static_cast<unsigned char>(str[pos + 1]);
    if ((c == 0xF0 && c1 < 0x90) || (c == 0xF4 && c1 > 0x8F)) {
      return 1;  // overlong / > U+10FFFF
    }
  }
  return seqLen;
}

// Count codepoints in a UTF-8 byte string, stepping by ValidSeqLenAt: a
// maximal valid sequence counts as one codepoint, and EVERY byte that does
// not begin one (lone continuation, invalid lead, truncated/malformed
// sequence) counts as exactly one (invalid) codepoint -- one codepoint per
// bad byte, matching the bytes.decode(replace) policy. No byte is skipped,
// so len() never loses bytes of a readRaw result.
inline size_t CountCodepoints(std::string_view str) {
  size_t count = 0;
  size_t i = 0;
  while (i < str.size()) {
    size_t l = ValidSeqLenAt(str, i);
    if (l == 0) {
      break;
    }
    ++count;
    i += l;
  }
  return count;
}

// Convert codepoint index -> byte position. Returns str.size() if cpIndex is
// out of range (past the last codepoint). Used to implement s[i]: find the
// byte position of the i-th codepoint, then slice ValidSeqLenAt bytes.
// Stepping matches CountCodepoints exactly so len() and s[i] stay in sync
// even for strings carrying raw invalid bytes.
inline size_t CodepointToByteIndex(std::string_view str, size_t cpIndex) {
  size_t cp = 0;
  size_t i = 0;
  while (i < str.size() && cp < cpIndex) {
    size_t clen = ValidSeqLenAt(str, i);
    if (clen == 0) {
      break;
    }
    i += clen;
    ++cp;
  }
  return i;
}

// Convert byte position -> codepoint index. Counts codepoint starts in
// str[0..bytePos). If bytePos falls mid-character, returns the codepoint
// index of the previous char start (i.e., the index of the char that
// contains bytePos). Returns codepoint_count for bytePos >= size.
inline size_t ByteToCodepointIndex(std::string_view str, size_t bytePos) {
  if (bytePos > str.size()) {
    bytePos = str.size();
  }
  size_t cp = 0;
  size_t i = 0;
  while (i < bytePos) {
    size_t clen = ValidSeqLenAt(str, i);
    if (clen == 0) {
      break;
    }
    if (i + clen > bytePos) {
      // bytePos is mid-character; the codepoint starting at i contains it.
      break;
    }
    i += clen;
    ++cp;
  }
  return cp;
}

struct GcString {
  GcHeader header;
  GcStrData data;
  // Cached count of UTF-8 codepoints in `data`. Computed once at
  // construction; ALang strings are immutable, so this never needs
  // recomputation. Enables O(1) s.len (was O(n) byte count + O(n) char
  // count via repeated Utf8CharByteLen calls).
  size_t codepointCount;

  // Accessors.
  size_t CodepointCount() const { return codepointCount; }
  size_t ByteLen() const { return data.size(); }

  explicit GcString(const std::string &str)
      : data(str.data(), str.size(), SlabCharAlloc()), codepointCount(CountCodepoints(data)) {}
  explicit GcString(std::string &&str)
      : data(str.data(), str.size(), SlabCharAlloc()), codepointCount(CountCodepoints(data)) {}
  explicit GcString(const char *str)
      : data(str != nullptr ? str : "", str != nullptr ? std::char_traits<char>::length(str) : 0, SlabCharAlloc()),
        codepointCount(CountCodepoints(data)) {}
  explicit GcString(const GcStrData &str) : data(str), codepointCount(CountCodepoints(data)) {}
  explicit GcString(GcStrData &&str) : data(std::move(str)), codepointCount(CountCodepoints(data)) {}
  GcString() : data(), codepointCount(0) {}

  const char *c_str() const { return data.c_str(); }
};

// Immutable byte sequence (the `bytes` type). Holds raw bytes without any
// UTF-8 interpretation. All byte values 0-255 are valid; GcStrData is reused
// as the storage buffer.
struct GcBytes {
  GcHeader header;
  GcStrData data;

  size_t ByteLen() const { return data.size(); }

  explicit GcBytes(const std::string &raw) : data(raw.data(), raw.size(), SlabCharAlloc()) {}
  explicit GcBytes(std::string &&raw) : data(raw.data(), raw.size(), SlabCharAlloc()) {}
  explicit GcBytes(const char *raw, size_t len)
      : data(raw != nullptr ? raw : "", raw != nullptr ? len : 0, SlabCharAlloc()) {}
  explicit GcBytes(const GcStrData &d) : data(d) {}
  explicit GcBytes(GcStrData &&d) : data(std::move(d)) {}
  GcBytes() : data() {}

  const char *c_str() const { return data.c_str(); }
};

// ========== GcUnref (after GcCollector is fully defined) ==========

inline void GcUnref(GcHeader *h) {
  if (h == nullptr) {
    return;
  }
  if (h->refcount > 0 && --h->refcount == 0) {
    auto &gc = GcCollector::instance();
    gc.CallFinalizer(h);
    gc.UnrefChildSlots(h);
    h->prev->next = h->next;
    h->next->prev = h->prev;
    gc.FreeObject(h);
  }
}

// ========== GcTypeFor primary template ==========

template <typename T>
struct GcTypeFor;

// ========== GcNew template ==========

template <typename T, typename... Args>
T *GcNew(Args &&...args) {
  auto &gc = GcCollector::instance();
  void *mem = gc.slab().Alloc(sizeof(T));
  auto *obj = ::new (mem) T(std::forward<Args>(args)...);
  auto *header = reinterpret_cast<GcHeader *>(obj);
  header->refcount = 0;
  header->type = GcTypeFor<T>::value;
  header->marked = true;
  gc.OnAlloc();
  gc.RegisterObject(header);
  return obj;
}

// ========== GcTypeFor specializations ==========

template <>
struct GcTypeFor<struct lang::vm::Object> {
  static constexpr GcType value = GcType_Object;
};
template <>
struct GcTypeFor<struct lang::vm::List> {
  static constexpr GcType value = GcType_List;
};
template <>
struct GcTypeFor<struct lang::vm::Dict> {
  static constexpr GcType value = GcType_Dict;
};
template <>
struct GcTypeFor<struct lang::vm::Set> {
  static constexpr GcType value = GcType_Set;
};
template <>
struct GcTypeFor<struct lang::vm::GcString> {
  static constexpr GcType value = GcType_String;
};
template <>
struct GcTypeFor<struct lang::vm::GcBytes> {
  static constexpr GcType value = GcType_Bytes;
};

// ========== GcStringPool ==========

class GcStringPool {
 public:
  GcString *Intern(const std::string &str) {
    auto it = interned_.find(str);
    if (it != interned_.end()) {
      return it->second;
    }
    auto *gs = GcNew<GcString>(str);
    GcRef(&gs->header);
    SetInterned(&gs->header);
    // interned_ keys stay std::string (hash/equality unaffected by allocator);
    // the conversion allocates one temporary per unique interned string.
    interned_[std::string(gs->data.data(), gs->data.size())] = gs;
    return gs;
  }

  GcString *Intern(const char *str) {
    // NOTE: never cache by pointer (a previous pointer-keyed cache here was
    // unsound: std::string buffer addresses get reused by the allocator, so a
    // caller's c_str() could alias a stale key and return the wrong interned
    // string). Content-keyed lookup only.
    return Intern(std::string(str ? str : ""));
  }

  // Template so callers can hand off either std::string (callers' temporaries)
  // or GcStrData (slab-backed buffers from the string-building hot paths)
  // without an intermediate copy. GcString's constructors dispatch on type.
  template <typename Str>
  GcString *StoreUnique(Str &&str) {
    return GcNew<GcString>(std::forward<Str>(str));
  }

  void GcTraceAll() {
    for (auto &[_, gs] : interned_) {
      GcCollector::instance().TraceObject(&gs->header);
    }
  }

  void Clear() {
    for (auto &[_, gs] : interned_) {
      GcUnref(&gs->header);
    }
    interned_.clear();
  }

 private:
  std::unordered_map<std::string, GcString *> interned_;
};

}  // namespace vm
}  // namespace lang

#endif  // __GC_GC_H__