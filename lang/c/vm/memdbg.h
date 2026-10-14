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

#ifndef __VM_MEMDBG_H__
#define __VM_MEMDBG_H__

// Slab forensics shared surface (memory-problem writer localization: the
// issue-#141/#171 detector family). Layering contract:
//
//   - memdbg.h (this file): the hot-path inline pieces every alloc/free pays
//     for - the per-thread slab-op ring - plus declarations whose bodies and
//     backing rings live in memdbg.cc. No business logic here.
//   - memdbg.cc: the out-of-line forensics bodies (integrity walks, bust
//     emitters, trap quarantine, canary seal/check, crash-trace and stats
//     emitters, the GC-round and bust rings). They remain SlabAllocator /
//     GcCollector member functions - gc.h declares them, this translation
//     unit defines them - so the forensic code never interleaves with the
//     allocator's business flow.
//   - gc.h / gc.cc: only the thin hot-path hooks (RecordSlabOp calls, the
//     [SLABDBL]/stale-write probes, canary paint, poison/unpoison at the
//     lifecycle transitions) and the declarations.
//
// Every piece is env-switchable (AL_SLAB_POISON / AL_SLAB_VERIFY /
// AL_SLAB_TRAP / AL_SLAB_DEPTH / AL_GC_STATS / AL_GC_ALLOC_TRACE_MS); the
// crash-dump emitters run unconditionally because they only execute when the
// process is already dying.

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace lang {
namespace vm {
namespace memdbg {

// Per-thread crash forensics: the calling thread's recent slab operations
// (stale by design, same contract as the event loop's gDispatchingTimer*).
// Read by the SEGV handler ON the faulting thread, so plain TLS reads are
// coherent. Recorded BEFORE the freelist linkage is touched so the trace
// always names the operation that dereferenced a wild node. Fixed 16-entry
// ring: the same store volume as a single-slot trace, but the crash dump can
// replay the last 16 ops (the alloc/free sequence that preceded a bust).
enum class SlabOp : uint64_t {
  None = 0,
  CachePop = 1,
  RefillShared = 2,
  RefillCarve = 3,
  FreePush = 4,
  SurplusReturn = 5,
  MallocFallback = 6,
};

struct SlabOpTrace {
  SlabOp op{SlabOp::None};
  uint64_t bucket{0};
  uint64_t node{0};
  uint64_t reqSize{0};
};

constexpr size_t kOpRingSize = 16;

inline SlabOpTrace *OpRing() {
  static thread_local SlabOpTrace ring[kOpRingSize];
  return ring;
}

inline uint32_t &OpRingSeq() {
  static thread_local uint32_t seq{0};
  return seq;
}

inline void RecordSlabOp(SlabOp op, uint64_t bucket, uint64_t node, uint64_t reqSize) {
  SlabOpTrace &t = OpRing()[OpRingSeq()++ % kOpRingSize];
  t.op = op;
  t.bucket = bucket;
  t.node = node;
  t.reqSize = reqSize;
}

// GC round ring push (called from GcCollector::Collect; the ring and the
// crash-dump replay emitter live in memdbg.cc).
void RecordGcRound(uint64_t freed, uint64_t sharedNodes, uint64_t pages);

}  // namespace memdbg
}  // namespace vm
}  // namespace lang

#endif  // __VM_MEMDBG_H__
