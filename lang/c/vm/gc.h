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

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace lang {
namespace vm {

class GcCollector;
class VM;          // Forward declaration (defined in vm.h)

// ========== Forward declarations of types that embed GcHeader ==========

struct Slot;       // Forward declaration (defined in vm.h)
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

// ========== GcRef / GcUnref ==========

inline void GcRef(GcHeader *h) {
  if (h != nullptr) {
    ++h->refcount;
  }
}

inline void GcUnref(GcHeader *h);

// ========== GcAllocator ==========

class GcAllocator {
 public:
  static constexpr size_t kSlabSize = 64 * 1024;
  static constexpr size_t kMaxSmall = 256;

  struct Slab {
    char *memory;
    size_t used;
    std::vector<size_t> freeList;

    Slab() : memory(new char[kSlabSize]), used(0) {}
    ~Slab() { delete[] memory; }
    Slab(const Slab &) = delete;
    Slab &operator=(const Slab &) = delete;

    void *Alloc(size_t size) {
      size = (size + 7) & ~7;
      if (!freeList.empty()) {
        auto idx = freeList.back();
        freeList.pop_back();
        return memory + idx;
      }
      if (used + size > kSlabSize) {
        return nullptr;
      }
      auto *ptr = memory + used;
      used += size;
      return ptr;
    }

    void Free(void *ptr) {
      auto idx = static_cast<char *>(ptr) - memory;
      if (idx >= 0 && static_cast<size_t>(idx) < used) {
        freeList.push_back(idx);
      }
    }

    bool Contains(void *ptr) const {
      return ptr >= memory && ptr < memory + kSlabSize;
    }
  };

  void *Alloc(size_t size) {
    if (size <= kMaxSmall) {
      for (auto &slab : slabs_) {
        if (auto *p = slab->Alloc(size)) {
          return p;
        }
      }
      slabs_.push_back(std::make_unique<Slab>());
      return slabs_.back()->Alloc(size);
    }
    auto *p = std::malloc(size);
    if (p != nullptr) {
      largeObjects_.push_back(p);
    }
    return p;
  }

  void Free(void *ptr, size_t size) {
    if (size <= kMaxSmall) {
      for (auto &slab : slabs_) {
        if (slab->Contains(ptr)) {
          slab->Free(ptr);
          return;
        }
      }
    }
    auto it = std::find(largeObjects_.begin(), largeObjects_.end(), ptr);
    if (it != largeObjects_.end()) {
      std::free(*it);
      largeObjects_.erase(it);
    }
  }

 private:
  std::vector<std::unique_ptr<Slab>> slabs_;
  std::vector<void *> largeObjects_;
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

  // Declared here, defined in vm.cc (needs full type definitions)
  void FreeObject(GcHeader *obj);
  void Collect();
  void MarkPhase();
  void SweepPhase();
  void TraceSlot_(const Slot &slot);
  void TraceObject(GcHeader *obj);
  void ClearChildSlots(GcHeader *obj);

  void OnAlloc();  // Defined in vm.cc (needs full VM type)

  void SetVM(VM *vm) { vm_ = vm; }
  void SetThreshold(int threshold) { gcThreshold_ = threshold; }
  int threshold() const { return gcThreshold_; }

  GcAllocator &allocator() { return allocator_; }

 private:
  GcCollector() {
    sentinel_.next = &sentinel_;
    sentinel_.prev = &sentinel_;
    InitThreshold();
  }

  void InitThreshold() {
    gcThreshold_ = 100000;
    const char *env = std::getenv("ALANG_GC_THRESHOLD");
    if (env != nullptr) {
      gcThreshold_ = std::stoi(env);
    }
  }

  GcHeader sentinel_;
  GcAllocator allocator_;
  VM *vm_{nullptr};
  int allocCount_{0};
  int gcThreshold_;
};

// ========== GcUnref (after GcCollector is fully defined) ==========

inline void GcUnref(GcHeader *h) {
  if (h == nullptr) {
    return;
  }
  if (--h->refcount == 0) {
    GcCollector::instance().FreeObject(h);
  }
}

// ========== GcTypeFor primary template ==========

template<typename T> struct GcTypeFor;

// ========== GcNew template ==========

template<typename T, typename... Args>
T *GcNew(Args&&... args) {
  auto &gc = GcCollector::instance();
  auto *mem = gc.allocator().Alloc(sizeof(T));
  auto *obj = ::new (mem) T(std::forward<Args>(args)...);
  auto *header = reinterpret_cast<GcHeader *>(obj);
  header->refcount = 1;
  header->type = GcTypeFor<T>::value;
  header->marked = false;
  gc.RegisterObject(header);
  gc.OnAlloc();
  return obj;
}

// ========== GcTypeFor specializations ==========

template<> struct GcTypeFor<class lang::vm::Object> {
  static constexpr GcType value = GcType_Object;
};
template<> struct GcTypeFor<struct lang::vm::Array> {
  static constexpr GcType value = GcType_Array;
};
template<> struct GcTypeFor<struct lang::vm::Dict> {
  static constexpr GcType value = GcType_Dict;
};
template<> struct GcTypeFor<struct lang::vm::Set> {
  static constexpr GcType value = GcType_Set;
};
template<> struct GcTypeFor<struct lang::vm::GcString> {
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
    interned_[gs->data] = gs;
    return gs;
  }

  GcString *Intern(const char *str) {
    return Intern(std::string(str));
  }

  GcString *StoreUnique(std::string &&str) {
    return GcNew<GcString>(std::move(str));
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
