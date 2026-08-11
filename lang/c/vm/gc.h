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
struct Array;
struct Dict;
struct Set;
struct GcString;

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
//   1:  96 B  - Array (88), Dict (72), Set (72)
//   2: 128 B  - HeapFrame (128), ExceptionInfo (112)
//   3: 176 B  - Object (168)
// Larger sizes fall back to malloc/free.

class SlabAllocator {
 public:
  void *Alloc(size_t size) {
    int idx = BucketIndex(size);
    if (idx < 0) {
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
      std::free(ptr);
      return;
    }
    Bucket &b = buckets_[idx];
    auto *node = reinterpret_cast<FreeNode *>(ptr);
    node->next = b.freelist;
    b.freelist = node;
  }

 private:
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

  std::array<Bucket, 4> buckets_;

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
      size_t sizes[] = {64, 96, 128, 176};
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

// ========== GcString ==========

struct GcString {
  GcHeader header;
  std::string data;

  explicit GcString(const std::string &str) : data(str) {}
  explicit GcString(std::string &&str) : data(std::move(str)) {}
  GcString() : data() {}

  const char *c_str() const { return data.c_str(); }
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

  // Declared here, defined in gc.cc (needs full type definitions)
  void FreeObject(GcHeader *obj);
  void Collect();
  void SweepPhase();
  void TraceSlot(const Slot &slot);
  void TraceObject(GcHeader *obj);
  void UnrefChildSlots(GcHeader *obj);
  void ClearChildSlots(GcHeader *obj);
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

  void SetVM(VM *vm) { vm_ = vm; }
  VM *vm() { return vm_; }
  void SetThreshold(int threshold) {
    gcThreshold_ = threshold;
    fixedMode_ = true;  // SetThreshold forces fixed-threshold mode
  }
  int threshold() const { return gcThreshold_; }
  int allocCount() const { return allocCount_; }

  SlabAllocator &slab() { return slab_; }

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
    gcThreshold_ = 100000;  // Initial threshold (same as old fixed default)
    fixedMode_ = false;
    // If ALANG_GC_THRESHOLD is set, use fixed-threshold mode (backward compat)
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
struct GcTypeFor<struct lang::vm::Array> {
  static constexpr GcType value = GcType_Array;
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
    interned_[gs->data] = gs;
    return gs;
  }

  GcString *Intern(const char *str) {
    if (str != nullptr) {
      auto it = internedPtrCache_.find(str);
      if (it != internedPtrCache_.end()) {
        return it->second;
      }
    }
    auto *gs = Intern(std::string(str ? str : ""));
    internedPtrCache_[gs->data.c_str()] = gs;
    return gs;
  }

  GcString *StoreUnique(std::string &&str) { return GcNew<GcString>(std::move(str)); }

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
    internedPtrCache_.clear();
  }

 private:
  std::unordered_map<std::string, GcString *> interned_;
  std::unordered_map<const char *, GcString *> internedPtrCache_;
};

}  // namespace vm
}  // namespace lang

#endif  // __GC_GC_H__