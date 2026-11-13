/**
 * Copyright 2024 ZQH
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

#ifndef __VM_GC_NEW_H__
#define __VM_GC_NEW_H__

#include "vm/gc_values.h"
#include "vm/gc_unref.h"

namespace lang {
namespace vm {

// ========== GcTypeFor primary template ==========

template <typename T>
struct GcTypeFor;

// ========== GcNew template ==========

// Process-global candidate-generation sequence: every freshly constructed
// object takes the next value (see GcNew's re-seed below). Relaxed: the
// counter only needs uniqueness per handout, not ordering.
inline std::atomic<uint16_t> gGcCandidateGenSeq{1};

template <typename T, typename... Args>
T *GcNew(Args &&...args) {
  auto &gc = GcCollector::instance();
  void *mem = gc.slab().Alloc(sizeof(T));
  auto *obj = ::new (mem) T(std::forward<Args>(args)...);
  auto *header = reinterpret_cast<GcHeader *>(obj);
  // Candidate-generation re-seed: the generation lives in the GcHeader
  // padding (offsets 10..11), and construction may have ZEROED it - arg-less
  // GcNew calls spell T(), which value-initializes the whole object (zero
  // first, then the constructor) for every non-trivially-constructible T.
  // Without the re-seed a freed-then-reused slot always reads gen 0, the
  // round's stamp+gen identity check accepts a PREVIOUS occupant's stale
  // entry as the new object (same slot, same gen), the duplicate pin then
  // mismatches the island cross-check and every round drops its islands
  // conservatively - rc>0 garbage is never reclaimed and the live set grows
  // without bound (the stress_heavy unbounded-growth leak). The re-seed
  // completes the same post-construction pattern the registered stamp
  // already uses (RegisterObject re-stamps offset 9; this re-seeds 10..11).
  {
    const uint16_t gen = gGcCandidateGenSeq.fetch_add(1, std::memory_order_relaxed);
    std::memcpy(reinterpret_cast<uint8_t *>(header) + 10, &gen, sizeof(gen));
  }
  // Relaxed stores: the object is not yet visible to any other thread; the
  // register mutex below provides the publication edge.
  if (GcCollectorMode() != GcMode::kFull) {
    // Newborn net (rc and cycle modes): every object is born holding ONE
    // pin owned
    // by the collector and registered in the newborn registry. The first
    // real reference releases the pin (GcRef's ticket path), a newborn
    // never referenced is destroyed by the barrier prune - so a half-built
    // temporary abandoned by a throw can no longer leak, and no rc==0
    // object ever exists outside the register window.
    header->refcount.store(1, std::memory_order_relaxed);
    header->sweepGrace.fetch_or(kBirthPinFlag, std::memory_order_relaxed);
    gc.RegisterNewborn(header);
  } else {
    // Forensic mark-sweep: born at rc=0 with marked=true - the GcNew guard
    // keeps the same-round sweep from collecting the not-yet-stored object.
    header->refcount.store(0, std::memory_order_relaxed);
  }
  header->type = GcTypeFor<T>::value;
  header->marked.store(true, std::memory_order_relaxed);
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
    std::lock_guard<std::recursive_mutex> lock(mutex_);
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

  // Length-aware overload: strings carrying embedded NULs (e.g. constants
  // with \x00 escapes) must not be truncated by a strlen hop.
  GcString *Intern(const char *str, size_t len) {
    return Intern(str != nullptr ? std::string(str, len) : std::string());
  }

  // Template so callers can hand off either std::string (callers' temporaries)
  // or GcStrData (slab-backed buffers from the string-building hot paths)
  // without an intermediate copy. GcString's constructors dispatch on type.
  template <typename Str>
  GcString *StoreUnique(Str &&str) {
    return GcNew<GcString>(std::forward<Str>(str));
  }

  // StoreUnique variant carrying a precomputed codepoint count for buffers
  // assembled from already validated pieces - see the trusted-count
  // GcString constructors for the validity argument.
  template <typename Str>
  GcString *StoreUniqueTrusted(Str &&str, size_t trustedCodepoints) {
    return GcNew<GcString>(std::forward<Str>(str), trustedCodepoints);
  }

  void GcTraceAll() {
    // Recursive lock: GcNew under Intern may fire OnAlloc -> Collect ->
    // GcMarkRoots, which re-enters here on the same thread. Cross-thread
    // access stays serialized; the planned safepoint GC removes the nesting.
    // The trace body is full-collector machinery (the mark walk) - the only
    // caller is the root walk in the stripped collector, so collector-less
    // builds discard it.
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if constexpr (kGcCollectorsBuilt) {
      for (auto &[_, gs] : interned_) {
        GcCollector::instance().TraceObject(&gs->header);
      }
    }
  }

  void Clear() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    for (auto &[_, gs] : interned_) {
      GcUnref(&gs->header);
    }
    interned_.clear();
  }

  // Distinct interned strings currently held (gc module stats surface).
  size_t InternedCount() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return interned_.size();
  }

 private:
  // Interning may be reached from any scheduler thread once GcNew
  // is multi-thread capable; serialize map access (returns stay stable enough
  // for single-thread use: a caller holding the returned pointer across a
  // concurrent Intern must re-look-up, the map owns the entries).
  mutable std::recursive_mutex mutex_;
  std::unordered_map<std::string, GcString *> interned_;
};

}  // namespace vm
}  // namespace lang

#endif  // __VM_GC_NEW_H__
