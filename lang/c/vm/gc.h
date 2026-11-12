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

#ifndef __GC_GC_H__
#define __GC_GC_H__

// Layered umbrella header (the former gc.h monolith split into layers; the
// include order below is the original file's section order, unchanged):
//   gc_types.h     GcType / GcHeader / the sweepGrace flag map / mode selector
//   gc_rc.h        the GcRef hot path and the collector-mode forward declarations
//   gc_slab.h      SlabAllocator
//   gc_collector.h GcCollector
//   gc_values.h    GcGuard / SlabAlloc / GcStrData / GcString / GcBytes
//   gc_unref.h     the GcUnrefImpl destroy path (needs the full collector)
//   gc_new.h       GcNew / GcTypeFor / GcStringPool
// Every consumer keeps including "vm/gc.h"; the split headers are internal
// layering seams, not standalone entry points.

#include "vm/gc_types.h"
#include "vm/gc_hooks.h"
#include "vm/gc_rc.h"
#include "vm/gc_slab.h"
#include "vm/gc_collector.h"
#include "vm/gc_values.h"
#include "vm/gc_unref.h"
#include "vm/gc_new.h"

#endif  // __GC_GC_H__
