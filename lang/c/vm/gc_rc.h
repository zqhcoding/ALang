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

#ifndef __VM_GC_RC_H__
#define __VM_GC_RC_H__

#include "vm/gc_types.h"
#include "vm/gc_hooks.h"

namespace lang {
namespace vm {

inline void GcRef(GcHeader *h) {
  if (h != nullptr) {
    // Dead-object guard (forensic builds): mirrors the unref-side probe. A
    // Slot copy/retain reaching a freed slot fetch_adds the freelist linkage
    // at offset 0 - the allocator chain corrupts silently and every later
    // allocation from that chain faults in unrelated code. Bust immediately
    // with the full attribution chain instead: the ref ring already recorded
    // this op (slot stamp + rc trajectory), the live backtrace names the
    // copying site.
    GcRefDeadProbe(h);
    // Per-ref history hook (AL_REF_REC): recorded immediately before the
    // fetch_add so the bust replay's timestamps order the ref with the
    // count change it produced. The resulting count is stored in the entry
    // (rcAfter) so the replay shows the refcount trajectory directly.
    if (memdbg::RefRecOn()) {
      memdbg::RecordRefOp(false, reinterpret_cast<uint64_t>(h));
    }
    const uint64_t after = h->refcount.fetch_add(1, std::memory_order_relaxed) + 1;
    if (memdbg::RefRecOn()) {
      memdbg::RecordRefRc(after);
    }
    GcHookNewbornFirstRef(h, after);
  }
}

inline void GcUnref(GcHeader *h);

}  // namespace vm
}  // namespace lang

#endif  // __VM_GC_RC_H__
