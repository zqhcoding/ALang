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

#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace lang {
namespace vm {

class GcCollector;
class VM;  // Forward declaration (defined in vm.h)

// ========== Forward declarations of types that embed GcHeader ==========

struct Slot;  // Forward declaration (defined in vm.h)
class Object;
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

// ========== GcAllocator ==========
//
// Thin wrapper around malloc/free. malloc_trim is intentionally NOT called:
// returning freed memory to the OS (munmap) and re-extending the heap on the
// next allocation is far more expensive than keeping freed chunks in glibc's
// free list for immediate reuse. The GC adaptive threshold bounds peak RSS.

class GcAllocator {
 public:
  void *Alloc(size_t size) {
    auto *p = std::malloc(size);
    if (p == nullptr) {
      throw std::bad_alloc();
    }
    return p;
  }

  void Free(void *ptr, size_t /*size*/) { std::free(ptr); }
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

  // Declared here, defined in gc.cc (needs full type definitions)
  void FreeObject(GcHeader *obj);
  void Collect();
  void SweepPhase();
  void TraceSlot(const Slot &slot);
  void TraceObject(GcHeader *obj);
  void UnrefChildSlots(GcHeader *obj);
  void ClearChildSlots(GcHeader *obj);
  void CallFinalizer(GcHeader *obj);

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

  GcAllocator &allocator() { return allocator_; }

  static constexpr size_t kMaxFreeList = 4096;

  void *TryAllocObject() {
    if (objectFreeList_.empty()) {
      return nullptr;
    }
    void *mem = objectFreeList_.back();
    objectFreeList_.pop_back();
    return mem;
  }
  void FreeObjectToList(void *ptr) {
    if (objectFreeList_.size() < kMaxFreeList) {
      objectFreeList_.push_back(ptr);
    } else {
      allocator_.Free(ptr, 0);
    }
  }

  void *TryAllocString() {
    if (stringFreeList_.empty()) {
      return nullptr;
    }
    void *mem = stringFreeList_.back();
    stringFreeList_.pop_back();
    return mem;
  }
  void FreeStringToList(void *ptr) {
    if (stringFreeList_.size() < kMaxFreeList) {
      stringFreeList_.push_back(ptr);
    } else {
      allocator_.Free(ptr, 0);
    }
  }

  void *TryAllocArray() {
    if (arrayFreeList_.empty()) {
      return nullptr;
    }
    void *mem = arrayFreeList_.back();
    arrayFreeList_.pop_back();
    return mem;
  }
  void FreeArrayToList(void *ptr) {
    if (arrayFreeList_.size() < kMaxFreeList) {
      arrayFreeList_.push_back(ptr);
    } else {
      allocator_.Free(ptr, 0);
    }
  }

 private:
  ~GcCollector() {
    for (auto *ptr : objectFreeList_) {
      std::free(ptr);
    }
    for (auto *ptr : stringFreeList_) {
      std::free(ptr);
    }
    for (auto *ptr : arrayFreeList_) {
      std::free(ptr);
    }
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
  GcAllocator allocator_;
  VM *vm_{nullptr};
  int allocCount_{0};
  int gcThreshold_;
  double growthFactor_;
  bool fixedMode_;
  int gcDisableCount_{0};
  bool gcDeferred_{false};

  std::vector<void *> objectFreeList_;
  std::vector<void *> stringFreeList_;
  std::vector<void *> arrayFreeList_;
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
  void *mem;
  if constexpr (std::is_same_v<T, lang::vm::Object>) {
    mem = gc.TryAllocObject();
    if (mem == nullptr) {
      mem = gc.allocator().Alloc(sizeof(T));
    }
  } else if constexpr (std::is_same_v<T, lang::vm::GcString>) {
    mem = gc.TryAllocString();
    if (mem == nullptr) {
      mem = gc.allocator().Alloc(sizeof(T));
    }
  } else if constexpr (std::is_same_v<T, lang::vm::Array>) {
    mem = gc.TryAllocArray();
    if (mem == nullptr) {
      mem = gc.allocator().Alloc(sizeof(T));
    }
  } else {
    mem = gc.allocator().Alloc(sizeof(T));
  }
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
struct GcTypeFor<class lang::vm::Object> {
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