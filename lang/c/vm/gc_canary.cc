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

// gc_canary.cc - the exit leak canary (AL_GC_LEAKCANARY=1).
//
//   Census point: ReleaseAll, after the candidate/deferred drains and before
//   the registry invalidation - on the normal-completion path the residual
//   registered heap IS the precise leak set (all roots are cleared, the
//   candidate buffer ran to empty). Panic/error exits (EmergencyReleaseAll)
//   never arm the canary; an embedder that destroys the VM without Run()
//   does not either.
//
//   Classification over the residual heap (single thread, world stopped):
//     - by-design retained: interned strings, module namespaces, and
//       everything reachable from either (a namespace still pins its attrs
//       until the wholesale free) or from the pre-captured native-held
//       registry snapshot (C++ memory legitimately holding units);
//     - leak: everything else. Within it, per-object internal edges (strong
//       child edges landing inside the leak set) split components into
//       cycle islands (every member's rc fully accounted by internal edges)
//       and dangling-rooted components (some member's rc exceeds its
//       internal edges - an unaccounted external unit, the non-enumerable
//       C++ holder signal). Abandoned newborns surface as singleton
//       dangling roots (no per-object flag survives the prune); their
//       aggregate is printed for context.
//
//   Report: <dump dir>/alang_gc_leakcanary.log (frozen format, version
//   field in the header - the CI fingerprint gate diffs it). C-buffered
//   fprintf; every section is sample-capped.

#include "vm/vm.h"
#include "vm/gc_children.h"
#include "vm/gc_root_walk.h"
#include "vm/crash_dump.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace lang {
namespace vm {

namespace {

// Env gate (parsed once; the embedder switch rides on top).
bool LeakCanaryEnvOn() {
  static const bool on = [] {
    const char *e = std::getenv("AL_GC_LEAKCANARY");
    return e != nullptr && e[0] != '\0' && std::strcmp(e, "0") != 0;
  }();
  return on;
}

constexpr size_t kCanaryTopIslands = 10;
constexpr size_t kCanaryHistogramRows = 8;
constexpr size_t kCanarySampleMembers = 8;
constexpr size_t kCanarySiteRows = 20;

struct CanaryIsland {
  size_t members = 0;
  size_t dangling = 0;
  // (type, class) histogram, insertion-ordered, capped.
  std::vector<std::pair<std::pair<int, const char *>, uint64_t>> hist;
  // Member samples: header pointer + type + class + rc + margin.
  struct Sample {
    GcHeader *h;
    int type;
    const char *cls;
    int64_t rc;
    int64_t margin;
  };
  std::vector<Sample> samples;
};

const char *TypeBucketName(int type) {
  switch (type) {
    case GcType_Object:
      return "Object";
    case GcType_List:
      return "List";
    case GcType_Dict:
      return "Dict";
    case GcType_Set:
      return "Set";
    case GcType_String:
      return "String";
    case GcType_Bytes:
      return "Bytes";
    case GcType_HeapFrame:
      return "HeapFrame";
    case GcType_ExceptionInfo:
      return "ExceptionInfo";
    case GcType_Iterator:
      return "Iterator";
    default:
      return "Other";
  }
}

void BumpHist(std::vector<std::pair<std::pair<int, const char *>, uint64_t>> &hist, int type, const char *cls) {
  for (auto &row : hist) {
    if (row.first.first == type && std::strcmp(row.first.second, cls) == 0) {
      row.second += 1;
      return;
    }
  }
  if (hist.size() < 32) {
    hist.emplace_back(std::make_pair(type, cls), 1);
  }
}

constexpr size_t kCanaryHolderLines = 4;

// Name who holds a dangling root: the whole-heap reverse edge walk (mirrors
// the diagnostic kRetainers walk), a root-slot match, and the collector's
// own C++ registries (temp roots, candidate deque, newborn pending, the
// captured native-held sites). Bounded output; diagnostic-only.
struct CanaryRootMatchSink {
  GcHeader *target;
  bool matched = false;
  void Slot(const Slot &s) {
    const SlotType st = s.Type();
    if (st == SlotFunction || st == SlotGraph || st == SlotClass) {
      return;
    }
    if (s.GcPtr() == target) {
      matched = true;
    }
  }
  void Header(GcHeader *h) {
    if (h == target) {
      matched = true;
    }
  }
  void Upvalue(struct Upvalue *uv) { Slot(uv->heapValue); }
  void Cell(struct Upvalue *uv) { Slot(uv->heapValue); }
  void Callable(CallableExt *ext) {
    if (ext == nullptr || ext->upvalues == nullptr) {
      return;
    }
    for (int i = 0; i < ext->upvalueCount; ++i) {
      struct Upvalue *uv = ext->upvalues[i];
      if (uv != nullptr && uv->closeState.load(std::memory_order_acquire) == kUvClosed) {
        Slot(uv->heapValue);
      }
    }
  }
};

void NameDanglingHolders(GcCollector &gc, VM *vm, GcHeader *target,
                         const std::vector<std::pair<GcHeader *, const char *>> &nativeHeld,
                         std::vector<std::string> &out) {
  // 1. Heap reverse edges.
  size_t named = 0;
  gc.ForEachHeapObject([&](GcHeader *h) {
    if (h == target || named >= kCanaryHolderLines) {
      return;
    }
    ForEachGcChild(
      vm, h,
      [&](const Slot &s) {
        if (named >= kCanaryHolderLines) {
          return;
        }
        if (s.Type() == SlotFunction || s.Type() == SlotGraph || s.Type() == SlotClass) {
          CallableExt *ext = s.GetCallable();
          if (ext == nullptr || ext->upvalues == nullptr) {
            return;
          }
          for (int i = 0; i < ext->upvalueCount; ++i) {
            struct Upvalue *uv = ext->upvalues[i];
            if (uv != nullptr && uv->closeState.load(std::memory_order_acquire) == kUvClosed &&
                uv->heapValue.GcPtr() == target) {
              out.push_back("heap-edge upvalue from");
              named += 1;
              return;
            }
          }
          return;
        }
        if (s.GcPtr() == target) {
          const char *cls = h->type == GcType_Object ? reinterpret_cast<Object *>(h)->className.c_str() : "";
          out.push_back(std::string("heap-edge from ") + TypeBucketName(static_cast<int>(h->type)) +
                        (cls[0] == '\0' ? "" : std::string("/") + cls));
          named += 1;
        }
      },
      [&](GcHeader *ch, bool) {
        if (ch == target && named < kCanaryHolderLines) {
          const char *cls = h->type == GcType_Object ? reinterpret_cast<Object *>(h)->className.c_str() : "";
          out.push_back(std::string("data-edge from ") + TypeBucketName(static_cast<int>(h->type)) +
                        (cls[0] == '\0' ? "" : std::string("/") + cls));
          named += 1;
        }
      });
  });
  // 2. Root-slot match (the mark roots still see the target).
  if (vm != nullptr && named < kCanaryHolderLines) {
    CanaryRootMatchSink sink{target};
    vm->ForEachRootSlot(sink);
    if (sink.matched) {
      out.push_back("root slot (mark roots)");
      named += 1;
    }
  }
  // 3. Collector registries.
  for (GcHeader *h : gc.SnapshotTempRoots()) {
    if (h == target && named < kCanaryHolderLines) {
      out.push_back("temp-root registry");
      named += 1;
    }
  }
  if (gc.CandidateRegistryContains(target) && named < kCanaryHolderLines) {
    out.push_back("candidate deque (collector pin)");
    named += 1;
  }
  if (gc.NewbornRegistryContains(target) && named < kCanaryHolderLines) {
    out.push_back("newborn pending list (birth pin)");
    named += 1;
  }
  // 4. Native-held sites (named by their insertion path).
  for (const auto &entry : nativeHeld) {
    if (entry.first == target && named < kCanaryHolderLines) {
      out.push_back(std::string("native-held site=") + entry.second);
      named += 1;
    }
  }
}

}  // namespace

// ~VM capture point: snapshot (header, site) pairs before the registry
// clears (the clears precede ReleaseAll, so this is the last window with
// per-object native attribution).
void GcCollector::CaptureLeakCanaryNativeHeld() {
  leakCanaryNativeHeld_.clear();
  if (!LeakCanaryWanted()) {
    return;
  }
  SnapshotNativeHeldSites(leakCanaryNativeHeld_);
}

// Effective gate: the env default OR the embedder switch (VM::SetGcLeakCanary).
bool GcCollector::LeakCanaryWanted() {
  std::lock_guard<std::mutex> lock(leakCanaryCfgMutex_);
  return leakCanaryEmbed_ || LeakCanaryEnvOn();
}

// VM::Run normal completion: arm the canary so the teardown census runs.
void GcCollector::ArmLeakCanary() { leakCanaryArmed_.store(LeakCanaryWanted(), std::memory_order_relaxed); }

void GcCollector::RunLeakCanaryCensus() {
  if (!LeakCanaryWanted() || !leakCanaryArmed_.load(std::memory_order_relaxed)) {
    return;
  }
  std::string reportOverride;
  {
    std::lock_guard<std::mutex> lock(leakCanaryCfgMutex_);
    reportOverride = leakCanaryReportPath_;
  }
  // ---- pass 0: classify every registered object ----
  std::unordered_set<GcHeader *> extRoots;
  extRoots.reserve(leakCanaryNativeHeld_.size() * 2 + 1);
  for (const auto &entry : leakCanaryNativeHeld_) {
    if (entry.first != nullptr) {
      extRoots.insert(entry.first);
    }
  }
  std::vector<GcHeader *> leakList;
  std::unordered_map<GcHeader *, uint32_t> leakIdx;
  uint64_t totalObjs = 0;
  uint64_t internedObjs = 0;
  uint64_t nsObjs = 0;
  uint64_t nativeHeldObjs = 0;
  std::vector<GcHeader *> nsRoots;
  ForEachHeapObject([&](GcHeader *h) {
    totalObjs += 1;
    if (IsInterned(h)) {
      internedObjs += 1;
      return;
    }
    if ((h->sweepGrace.load(std::memory_order_relaxed) & kModuleNsFlag) != 0) {
      nsObjs += 1;
      nsRoots.push_back(h);
      return;
    }
    if (extRoots.count(h) > 0) {
      nativeHeldObjs += 1;
      return;
    }
    leakIdx.emplace(h, static_cast<uint32_t>(leakList.size()));
    leakList.push_back(h);
  });

  // ---- pass 1: retain everything reachable from the by-design roots ----
  // Native-held objects and module namespaces legitimately pin their
  // subgraphs at teardown (the wholesale free below releases those units);
  // their reachable closure is by-design retained, not leaked. Slot edges
  // traverse (the namespaces hold their globals in attrs slots); callable
  // slots skip (C++ memory - their units are external by definition), the
  // same convention as the census root sink.
  std::vector<uint8_t> retained(leakList.size(), 0);
  {
    std::vector<GcHeader *> frontier(extRoots.begin(), extRoots.end());
    frontier.insert(frontier.end(), nsRoots.begin(), nsRoots.end());
    std::unordered_set<GcHeader *> seen(extRoots);
    while (!frontier.empty()) {
      GcHeader *cur = frontier.back();
      frontier.pop_back();
      ForEachGcChild(
        vm_, cur,
        [&](const Slot &s) {
          const SlotType st = s.Type();
          if (st == SlotFunction || st == SlotGraph || st == SlotClass) {
            return;
          }
          GcHeader *ch = s.GcPtr();
          if (ch == nullptr || IsInterned(ch) || seen.count(ch) > 0) {
            return;
          }
          seen.insert(ch);
          const auto it = leakIdx.find(ch);
          if (it != leakIdx.end()) {
            retained[it->second] = 1;
          }
          frontier.push_back(ch);
        },
        [&](GcHeader *ch, bool) {
          if (ch == nullptr || IsInterned(ch) || seen.count(ch) > 0) {
            return;
          }
          seen.insert(ch);
          const auto it = leakIdx.find(ch);
          if (it != leakIdx.end()) {
            retained[it->second] = 1;
          }
          frontier.push_back(ch);
        });
    }
  }
  uint64_t nativeHeldReachable = 0;
  for (size_t i = 0; i < leakList.size(); ++i) {
    if (retained[i] != 0) {
      nativeHeldReachable += 1;
    }
  }

  // ---- pass 2: margins over the leak set ----
  // incoming[i] = strong child edges from OTHER leak objects landing on
  // leakList[i] (each container slot holds a real unit - an attrs/flatAttrs
  // duplicated slot is two units, and both emissions count). A retained
  // member's edge is an external unit for the target - correct: the holder
  // is by-design retained C++/namespace memory. margin = rc - incoming;
  // margin > 0 marks a dangling root (unaccounted external unit).
  const size_t leakCount = leakList.size();
  std::vector<int64_t> incoming(leakCount, 0);
  for (size_t i = 0; i < leakCount; ++i) {
    if (retained[i] != 0) {
      continue;
    }
    GcHeader *h = leakList[i];
    ForEachGcChild(
      vm_, h,
      [&](const Slot &s) {
        GcHeader *ch = s.GcPtr();
        if (ch != nullptr && leakIdx.find(ch) != leakIdx.end() && retained[leakIdx.at(ch)] == 0) {
          incoming[leakIdx.at(ch)] += 1;
        }
      },
      [&](GcHeader *ch, bool refHeld) {
        if (refHeld && ch != nullptr && leakIdx.find(ch) != leakIdx.end() && retained[leakIdx.at(ch)] == 0) {
          incoming[leakIdx.at(ch)] += 1;
        }
      });
  }
  std::vector<int64_t> margins(leakCount, 0);
  uint64_t candidatePinned = 0;
  uint64_t birthPinned = 0;
  for (size_t i = 0; i < leakCount; ++i) {
    if (retained[i] != 0) {
      continue;
    }
    GcHeader *h = leakList[i];
    const int64_t rc = static_cast<int64_t>(h->refcount.load(std::memory_order_acquire) & ~kInternedFlag);
    // Collector-owned pins ride inside rc but enumerate nowhere: a queued
    // candidate carries one pin (kCandidateFlag), a never-referenced newborn
    // carries its birth pin (kBirthPinFlag). Subtract them so the margin
    // names only genuinely unaccounted external units.
    const uint32_t grace = h->sweepGrace.load(std::memory_order_relaxed);
    int64_t pinUnits = 0;
    if ((grace & kCandidateFlag) != 0) {
      pinUnits += 1;
      candidatePinned += 1;
    }
    if ((grace & kBirthPinFlag) != 0) {
      pinUnits += 1;
      birthPinned += 1;
    }
    margins[i] = rc - incoming[i] - pinUnits;
  }

  // ---- pass 3: connected components over strong edges within the leak set ----
  std::vector<uint32_t> compOf(leakCount, UINT32_MAX);
  std::vector<CanaryIsland> islands;
  uint64_t danglingRoots = 0;
  for (size_t i = 0; i < leakCount; ++i) {
    if (retained[i] != 0 || compOf[i] != UINT32_MAX) {
      continue;
    }
    const uint32_t compId = static_cast<uint32_t>(islands.size());
    islands.emplace_back();
    CanaryIsland &island = islands.back();
    std::vector<uint32_t> stack;
    stack.push_back(static_cast<uint32_t>(i));
    compOf[i] = compId;
    while (!stack.empty()) {
      const uint32_t cur = stack.back();
      stack.pop_back();
      GcHeader *h = leakList[cur];
      island.members += 1;
      if (margins[cur] > 0) {
        island.dangling += 1;
        danglingRoots += 1;
      }
      const char *cls = h->type == GcType_Object ? reinterpret_cast<Object *>(h)->className.c_str() : "";
      BumpHist(island.hist, static_cast<int>(h->type), cls);
      if (island.samples.size() < kCanarySampleMembers) {
        island.samples.push_back(CanaryIsland::Sample{
          h, static_cast<int>(h->type), cls,
          static_cast<int64_t>(h->refcount.load(std::memory_order_acquire) & ~kInternedFlag), margins[cur]});
      }
      ForEachGcChild(
        vm_, h,
        [&](const Slot &s) {
          GcHeader *ch = s.GcPtr();
          if (ch == nullptr) {
            return;
          }
          const auto it = leakIdx.find(ch);
          if (it == leakIdx.end() || retained[it->second] != 0 || compOf[it->second] != UINT32_MAX) {
            return;
          }
          compOf[it->second] = compId;
          stack.push_back(it->second);
        },
        [&](GcHeader *ch, bool refHeld) {
          if (!refHeld || ch == nullptr) {
            return;
          }
          const auto it = leakIdx.find(ch);
          if (it == leakIdx.end() || retained[it->second] != 0 || compOf[it->second] != UINT32_MAX) {
            return;
          }
          compOf[it->second] = compId;
          stack.push_back(it->second);
        });
    }
  }

  // ---- report ----
  char path[600];
  if (!reportOverride.empty()) {
    std::snprintf(path, sizeof(path), "%s", reportOverride.c_str());
  } else {
    char dir[512];
    ResolveDumpDir(dir, sizeof(dir));
    std::snprintf(path, sizeof(path), "%s/alang_gc_leakcanary.log", dir);
  }
  FILE *f = std::fopen(path, "a");
  if (f == nullptr) {
    std::fprintf(stderr, "[GCLEAKCANARY] cannot open report file: %s\n", path);
    return;
  }
  uint64_t leakTotal = 0;
  for (const auto &island : islands) {
    leakTotal += island.members;
  }
  std::fprintf(f, "# alang gc leak canary v1\n");
  std::fprintf(f, "heap live=%llu interned=%llu moduleNs=%llu nativeHeld=%llu nativeHeldReachable=%llu\n",
               static_cast<unsigned long long>(totalObjs), static_cast<unsigned long long>(internedObjs),
               static_cast<unsigned long long>(nsObjs), static_cast<unsigned long long>(extRoots.size()),
               static_cast<unsigned long long>(nativeHeldReachable));
  std::fprintf(f,
               "leak objects=%llu components=%llu islandMembers=%llu danglingRoots=%llu candidatePinned=%llu "
               "birthPinned=%llu abandonedNewborns(note)=%llu\n",
               static_cast<unsigned long long>(leakTotal), static_cast<unsigned long long>(islands.size()),
               static_cast<unsigned long long>(leakTotal), static_cast<unsigned long long>(danglingRoots),
               static_cast<unsigned long long>(candidatePinned), static_cast<unsigned long long>(birthPinned),
               static_cast<unsigned long long>(abandonedNewborns_.load(std::memory_order_relaxed)));
  // Native-held site histogram (site tags are static literals).
  if (!leakCanaryNativeHeld_.empty()) {
    std::vector<std::pair<const char *, uint64_t>> sites;
    for (const auto &entry : leakCanaryNativeHeld_) {
      bool merged = false;
      for (auto &row : sites) {
        if (std::strcmp(row.first, entry.second) == 0) {
          row.second += 1;
          merged = true;
          break;
        }
      }
      if (!merged && sites.size() < kCanarySiteRows) {
        sites.emplace_back(entry.second, 1);
      }
    }
    for (const auto &row : sites) {
      std::fprintf(f, "native-held site=%s units=%llu\n", row.first, static_cast<unsigned long long>(row.second));
    }
  }
  // Top islands by member count (sample-capped output).
  std::vector<uint32_t> order(islands.size());
  for (uint32_t i = 0; i < order.size(); ++i) {
    order[i] = i;
  }
  const size_t top = std::min(islands.size(), kCanaryTopIslands);
  std::partial_sort(order.begin(), order.begin() + static_cast<long>(top), order.end(),
                    [&](uint32_t a, uint32_t b) { return islands[a].members > islands[b].members; });
  for (size_t rank = 0; rank < top; ++rank) {
    const CanaryIsland &island = islands[order[rank]];
    std::fprintf(f, "island rank=%zu members=%llu dangling=%llu\n", rank + 1,
                 static_cast<unsigned long long>(island.members), static_cast<unsigned long long>(island.dangling));
    size_t rows = 0;
    for (const auto &row : island.hist) {
      if (rows++ >= kCanaryHistogramRows) {
        std::fprintf(f, "  hist ...\n");
        break;
      }
      std::fprintf(f, "  hist type=%s class=%s count=%llu\n", TypeBucketName(row.first.first),
                   row.first.second[0] == '\0' ? "-" : row.first.second, static_cast<unsigned long long>(row.second));
    }
    for (const auto &s : island.samples) {
      std::fprintf(f, "  sample h=%p type=%s class=%s rc=%lld margin=%lld\n", reinterpret_cast<void *>(s.h),
                   TypeBucketName(s.type), s.cls[0] == '\0' ? "-" : s.cls, static_cast<long long>(s.rc),
                   static_cast<long long>(s.margin));
      // Creation-site cross-reference (AL_GC_SITES recording tiers): the
      // leak class x creation-site pairing - where the sampled object was
      // allocated (source line for ALang sites).
      const uint32_t siteId = AllocSiteOf(s.h);
      if (siteId != 0) {
        const std::string site = DescribeAllocSite(siteId, vm_);
        if (!site.empty()) {
          std::fprintf(f, "    site: %s\n", site.c_str());
        }
      }
      if (s.margin > 0) {
        std::vector<std::string> holders;
        NameDanglingHolders(*this, vm_, s.h, leakCanaryNativeHeld_, holders);
        for (const auto &holder : holders) {
          std::fprintf(f, "    holder: %s\n", holder.c_str());
        }
      }
    }
  }
  if (islands.size() > top) {
    std::fprintf(f, "islands beyond top %zu suppressed (%llu total)\n", top,
                 static_cast<unsigned long long>(islands.size()));
  }
  std::fclose(f);
  std::fprintf(stderr, "[GCLEAKCANARY] report: %s (leak=%llu components=%llu danglingRoots=%llu)\n", path,
               static_cast<unsigned long long>(leakTotal), static_cast<unsigned long long>(islands.size()),
               static_cast<unsigned long long>(danglingRoots));
  std::fflush(stderr);
}

}  // namespace vm
}  // namespace lang
