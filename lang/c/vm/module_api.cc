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

#include <thread>
#include <functional>
#include <limits>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <unordered_map>
#include "common/logger.h"
#include "common/json_escape.h"
#include <unordered_set>
#include <vector>
#include "api/lang_module.h"
#include "vm/crash_dump.h"
#include "vm/event_loop.h"
#include "vm/core/coro/coro_internal.h"
#include "vm/native_wait.h"
#include "vm/vm.h"

#include <cstdlib>
#if !defined(_MSC_VER)
#include <execinfo.h>
#include <unistd.h>
#endif

// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, strlen(s)); }

namespace lang {
namespace vm {

// RaiseError wrapper for the VM-side module functions (gc/capability and
// friends): assemble the length-prefixed report on the stack and hand it to
// the error channel; the caller returns right after.
static void RaiseErr(LangModuleApi *api, const char *typeName, const char *msg) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  api->RaiseError(api, &info);
}

// VM-internal layout behind the function and class slots of the module API.
// Native modules only carry the pointer inside LANG_SLOT_FUNCTION and
// LANG_SLOT_CLASS slots; this file is the only place that constructs,
// dereferences, and frees it. A reference wraps either an ALang closure
// (isNative false, callable/codeIndex carry the target) or a native C
// function value built by NewFunction (isNative true).
struct LangFuncRef {
  bool isNative = false;
  LangNativeFunc nativeFunc = nullptr;
  void *nativeApi = nullptr;
  void *nativeData = nullptr;
  size_t codeIndex = 0;
  void *moduleObj = nullptr;
  void *upvalues = nullptr;
  void *vm = nullptr;
  void *callable = nullptr;
  int argCount = 0;
  std::vector<std::string> argNames;
};

// Native-held closures: every LangFuncRef handout retains the CallableExt
// from C++ memory no root walk can see. The closure root rule traces a
// closure's captured values only through REACHABLE closures, so each
// native-held closure is itself a root and must be enumerable. The registry
// mirrors the handout refcounts: each LangFuncRef creation adds one unit
// (ConvertVmSlotToLangSlot's function arm, Retain's persistent clone,
// ReleaseToBorrow's fresh handout), LangFreeFunctionRef drops it. Snapshotted under the
// mutex by the root walk: native threads register and release without
// parking at the safepoint barrier.
static std::mutex gNativeCallableMutex;
static std::unordered_map<CallableExt *, size_t> gNativeHeldCallables;

static void NativeHeldCallablesAdd(CallableExt *c) {
  if (c == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> lock(gNativeCallableMutex);
  gNativeHeldCallables[c] += 1;
}

static void NativeHeldCallablesRemove(CallableExt *c) {
  if (c == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> lock(gNativeCallableMutex);
  auto it = gNativeHeldCallables.find(c);
  if (it != gNativeHeldCallables.end() && --it->second == 0) {
    gNativeHeldCallables.erase(it);
  }
}

void SnapshotNativeHeldCallables(std::vector<CallableExt *> &out) {
  out.clear();
  std::lock_guard<std::mutex> lock(gNativeCallableMutex);
  out.reserve(gNativeHeldCallables.size());
  for (const auto &entry : gNativeHeldCallables) {
    out.push_back(entry.first);
  }
}

void ClearNativeHeldCallables() {
  std::lock_guard<std::mutex> lock(gNativeCallableMutex);
  gNativeHeldCallables.clear();
}

static void LangFreeFunctionRef(LangFuncRef *ref) {
  if (ref == nullptr) {
    return;
  }
  if (ref->callable != nullptr) {
    NativeHeldCallablesRemove(static_cast<CallableExt *>(ref->callable));
    static_cast<CallableExt *>(ref->callable)->release();
  }
  delete ref;
}

// Thread-local set tracking which LangSlot resources have been freed by
// ConvertLangSlotToVmSlot. After a native function call, CleanupUnconsumedArgs
// checks this set to free any leftover (unconsumed) resources without double-free.
// It is ALSO the single mutual guard for OBJECT/ITERATOR GC releases across
// the scope release helpers (CleanupLangSlotArgs, the scope sweep,
// ApiRelease): a struct-copied LangSlot shares one handout pin across
// copies, so a release through one helper must make every other helper skip
// that pointer - a repeat release would drop a reference a surviving VM slot
// still owns (the freed-node-under-live-holder family). Every actual GcUnref
// of an object/iterator pointer inserts it here; every helper skips pointers
// already present. Accepted trade-off: a freed pointer whose slab address the
// allocator reuses within the same scope suppresses one later release of the
// new occupant (a bounded leak, the safe direction) instead of allowing a
// double release (use-after-free). Scope lifetime: pushed/popped with the
// call-scope stack, cleared by CleanupUnconsumedArgs at call end.
static thread_local std::unordered_set<const void *> s_freedLangResources;

// Thread-local set tracking all strdup'd strings created by ConvertVmSlotToLangSlot.
// Strings are removed when consumed by ConvertLangSlotToVmSlot, and any remaining
// strings are freed after each native function call to prevent leaks.
static thread_local std::unordered_set<const void *> s_langSlotOwnedStrings;

// Ordered per-scope handout registry: every VM->module value handout
// registers here (strings, bytes, objects, iterators, function refs). The
// registry is released in one batch at call end - or at CloseScope for the
// entries created after an OpenScope mark - which is what makes every
// module-held slot a call-scope borrow under the borrow model. The
// s_langSlotOwnedStrings / s_freedLangResources sets keep their guard roles
// (membership + single-release); this vector supplies the release ORDER the
// scopes need.
static thread_local std::vector<LangSlot> s_scopeHandouts;
static thread_local std::vector<size_t> s_scopeMarks;
// One pin per pointer per scope: a repeated handout of the same object or
// iterator (a walk re-reading one child) aliases the existing pin instead
// of taking another, so registration count and release count stay equal.
static thread_local std::unordered_set<const void *> s_scopeHandoutPtrs;

// Thread-local stack to scope tracking sets across nested native calls.
// Inner calls must not free strings owned by outer calls' ConvertVmSlotToLangSlot.
// PushLangSlotScope saves current state; PopLangSlotScope restores it after inner cleanup.
struct LangSlotScope {
  std::unordered_set<const void *> savedStrings;
  std::unordered_set<const void *> savedFreed;
  std::vector<LangSlot> savedHandouts;
  std::vector<size_t> savedMarks;
  std::unordered_set<const void *> savedHandoutPtrs;
};
static thread_local std::vector<LangSlotScope> s_langSlotScopeStack;

// Shared sweep-visibility registry for GC references handed to native code.
// The refcount bump at each handout (ConvertVmSlotToLangSlot / ApiMake*) is
// invisible to GcMarkRoots - the holder lives in C++ memory no root walk can
// see - and SweepPhase frees unmarked non-string objects regardless of
// refcount, so a native-held object was swept under its holder (the
// dead-object unref / stale-receiver crash family). Every site that takes a
// native-side GC reference registers here; the entry clears when that
// reference is released by the scope sweep, by Release, or at VM teardown. Counts mirror the refcount bumps so objects
// held through several handles stay marked until the last one releases.
static std::mutex gNativeHeldMutex;
struct NativeHeldEntry {
  size_t count;
  const char *site;  // inserting call site, for stale-entry attribution
};
static std::unordered_map<GcHeader *, NativeHeldEntry> gNativeHeldRefs;

static void NativeHeldRefsAdd(GcHeader *h, const char *site) {
  if (h == nullptr) {
    return;
  }
  // Registry-integrity guard (AL_MARK_VERIFY): an entry whose pointer is not
  // a REGISTERED GC object (raw container buffer / freed-then-reused slot)
  // gets TRACED as an object by GcTraceNativeHeldRefs - MarkPush then writes
  // marked=true into whatever lives there, corrupting live slot payloads
  // (the +1 misaligned-pointer crash family). Capture the inserter's native
  // stack at insertion time.
  static const bool addVerify = std::getenv("AL_MARK_VERIFY") != nullptr;
  if (addVerify && *(reinterpret_cast<const uint8_t *>(h) + 9) != kRegisteredStamp) {
    std::fprintf(stderr, "[NATIVEHELD] non-object entering registry: h=%p site=%s\n", reinterpret_cast<void *>(h),
                 site);
    std::fflush(stderr);
#if !defined(_MSC_VER)
    void *insFrames[20];
    int insN = backtrace(insFrames, 20);
    backtrace_symbols_fd(insFrames, insN, STDERR_FILENO);
#endif
  }
  std::lock_guard<std::mutex> lock(gNativeHeldMutex);
  auto &entry = gNativeHeldRefs[h];
  ++entry.count;
  entry.site = site;
}

static void NativeHeldRefsRemove(GcHeader *h) {
  if (h == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> lock(gNativeHeldMutex);
  auto it = gNativeHeldRefs.find(h);
  if (it != gNativeHeldRefs.end() && --(it->second.count) == 0) {
    gNativeHeldRefs.erase(it);
  }
}

// ========== native data wrapped on objects (Wrap / Unwrap / RemoveWrap) ==========
//
// Bindings live in one process-wide registry keyed by (object header, tag);
// one object carries one binding per tag and several tags side by side. The
// GC destroy paths dispatch the finalize callbacks through
// RunNativeWrapFinalizers below, and RemoveWrap detaches without running
// one. The kNativeWrapFlag bit on the object header lets every destroy path
// skip the registry lookup for objects that carry no binding, and FreeObject
// clears it so a recycled slot never inherits a stale flag.

static std::mutex gNativeWrapMutex;
struct NativeWrapKey {
  GcHeader *obj;
  uint64_t tag;
  bool operator==(const NativeWrapKey &o) const { return obj == o.obj && tag == o.tag; }
};
struct NativeWrapKeyHash {
  size_t operator()(const NativeWrapKey &k) const {
    size_t h = std::hash<GcHeader *>()(k.obj);
    return h ^ (std::hash<uint64_t>()(k.tag) + 0x9E3779B97F4A7C15ULL + (h << 6) + (h >> 2));
  }
};
struct NativeWrapEntry {
  void *data;
  void *hint;
  LangWrapFinalize finalize;
  LangModuleApi *ownerApi;  // the api the Wrap call ran on; CloneApiForThread's base at dispatch
};
static std::unordered_map<NativeWrapKey, NativeWrapEntry, NativeWrapKeyHash> gNativeWraps;

static bool NativeWrapHasBindingsFor(GcHeader *header) {
  for (const auto &binding : gNativeWraps) {
    if (binding.first.obj == header) {
      return true;
    }
  }
  return false;
}

static LangStatus ApiWrap(LangModuleApi *api, LangSlot obj, const LangWrapOpts *opts) {
  if (opts == nullptr || opts->structSize < sizeof(LangWrapOpts) || opts->flags != 0 || opts->reserved != 0) {
    return LANG_INVALID_ARG;
  }
  if (obj.type != LANG_SLOT_OBJECT || obj.value.ptrVal == nullptr) {
    return LANG_INVALID_ARG;
  }
  auto *header = reinterpret_cast<GcHeader *>(static_cast<Object *>(obj.value.ptrVal));
  NativeWrapEntry entry{opts->data, opts->hint, opts->finalize, api};
  {
    std::lock_guard<std::mutex> lock(gNativeWrapMutex);
    if (!gNativeWraps.emplace(NativeWrapKey{header, opts->tag}, entry).second) {
      // A binding for (obj, tag) already exists: detach it with RemoveWrap
      // before rebinding.
      return LANG_INVALID_ARG;
    }
  }
  header->sweepGrace.fetch_or(kNativeWrapFlag, std::memory_order_acq_rel);
  return LANG_OK;
}

static LangStatus ApiUnwrap(LangModuleApi *api, LangSlot obj, uint64_t tag, void **out) {
  (void)api;
  if (out == nullptr || obj.type != LANG_SLOT_OBJECT || obj.value.ptrVal == nullptr) {
    return LANG_INVALID_ARG;
  }
  auto *header = reinterpret_cast<GcHeader *>(static_cast<Object *>(obj.value.ptrVal));
  std::lock_guard<std::mutex> lock(gNativeWrapMutex);
  auto it = gNativeWraps.find(NativeWrapKey{header, tag});
  if (it == gNativeWraps.end()) {
    // No binding under this tag: also the "not this module's handle" answer.
    return LANG_TYPE_ERROR;
  }
  *out = it->second.data;
  return LANG_OK;
}

static LangStatus ApiRemoveWrap(LangModuleApi *api, LangSlot obj, uint64_t tag, void **out) {
  (void)api;
  if (out == nullptr || obj.type != LANG_SLOT_OBJECT || obj.value.ptrVal == nullptr) {
    return LANG_INVALID_ARG;
  }
  auto *header = reinterpret_cast<GcHeader *>(static_cast<Object *>(obj.value.ptrVal));
  {
    std::lock_guard<std::mutex> lock(gNativeWrapMutex);
    auto it = gNativeWraps.find(NativeWrapKey{header, tag});
    if (it == gNativeWraps.end()) {
      return LANG_TYPE_ERROR;
    }
    *out = it->second.data;
    gNativeWraps.erase(it);
    if (!NativeWrapHasBindingsFor(header)) {
      header->sweepGrace.fetch_and(~kNativeWrapFlag, std::memory_order_acq_rel);
    }
  }
  return LANG_OK;
}

bool RunNativeWrapFinalizers(VM *vm, GcHeader *header) {
  if (vm == nullptr || header == nullptr ||
      (header->sweepGrace.load(std::memory_order_relaxed) & kNativeWrapFlag) == 0) {
    return false;
  }
  std::vector<NativeWrapEntry> entries;
  {
    std::lock_guard<std::mutex> lock(gNativeWrapMutex);
    for (auto it = gNativeWraps.begin(); it != gNativeWraps.end();) {
      if (it->first.obj == header) {
        entries.push_back(it->second);
        it = gNativeWraps.erase(it);
      } else {
        ++it;
      }
    }
    if (entries.empty()) {
      // Stale flag (every binding was detached): drop it so later destroy
      // paths skip the lookup.
      header->sweepGrace.fetch_and(~kNativeWrapFlag, std::memory_order_acq_rel);
      return false;
    }
  }
  // Same per-call discipline as RunNativeFinalizer: the callbacks run on
  // this thread's api clone with the dying object as the receiver and the
  // per-call fields restored afterwards; GcGuard keeps a sweep triggered by
  // an allocating finalize from corrupting the destroy iteration we run in.
  for (const auto &entry : entries) {
    if (entry.finalize == nullptr) {
      continue;
    }
    auto *api = vm->CloneApiForThread(entry.ownerApi);
    auto *apiState = ModuleApiState::From(api);
    void *savedHeapFrame = apiState->heapFrame;
    void *savedResumeContext = apiState->resumeContext;
    void *savedReceiver = apiState->receiver;
    apiState->heapFrame = nullptr;
    apiState->resumeContext = nullptr;
    apiState->receiver = header;
    LangWrapInfo info{};
    info.structSize = sizeof(LangWrapInfo);
    info.data = entry.data;
    info.hint = entry.hint;
    GcGuard guard;
    try {
      entry.finalize(api, &info);
    } catch (const Exception &ex) {
      std::fprintf(stderr, "[FATAL] native wrap finalizer failed: %s\n", ex.what());
    } catch (const std::exception &e) {
      std::fprintf(stderr, "[FATAL] native wrap finalizer failed: %s\n", e.what());
    } catch (...) {
      std::fprintf(stderr, "[FATAL] native wrap finalizer failed: unknown error\n");
    }
    apiState->heapFrame = savedHeapFrame;
    apiState->resumeContext = savedResumeContext;
    apiState->receiver = savedReceiver;
  }
  return true;
}

// Process-wide teardown latch for detached module background threads (see
// LangModuleApi::IsVmShuttingDown). They capture the API function pointer
// into their task at submit time; after the latch is set they must not
// dereference the api struct or post to the (freed) event loop.
static std::atomic<bool> gModulesShuttingDown{false};

// Console window resize hook slot (see LangModuleApi::SetWindowResizeHook).
// Written by a module through ApiSetWindowResizeHook, read by the VM console
// drain paths in vm.cc when a WINDOW_BUFFER_SIZE_EVENT record is consumed.
// Registration and firing both run on the VM thread.
void (*gWindowResizeHook)(void *ctx) = nullptr;
void *gWindowResizeHookCtx = nullptr;

void VM::MarkModuleShutdownLatch() { gModulesShuttingDown.store(true, std::memory_order_release); }

static bool ApiIsVmShuttingDown(LangModuleApi *api) {
  (void)api;
  return gModulesShuttingDown.load(std::memory_order_acquire);
}

#ifdef _WIN32
// vm.cc (Windows): console sweep consuming resize/junk records and firing the
// hook; armed into the event loop below.
void PollWindowResizeHook();
#endif

static void ApiSetWindowResizeHook(LangModuleApi *api, void (*cb)(void *ctx), void *ctx) {
  (void)api;
  gWindowResizeHook = cb;
  gWindowResizeHookCtx = ctx;
#ifdef _WIN32
  // Arm the event-loop resize sweep: without it RunEventLoop would never drain
  // WINDOW_BUFFER_SIZE_EVENT records while no coroutine watches stdin.
  SetWindowResizePollBridge([]() { return gWindowResizeHook != nullptr; }, []() { PollWindowResizeHook(); });
#endif
}

void PushLangSlotScope() {
  // Move the outer tracking sets onto the scope stack instead of copying
  // them: scopes are strictly nested (RAII LangSlotScopeGuard), and a long
  // native call that accumulates many owned strings made every nested
  // callback pay an O(n) hash-table copy (25s+ stalls under parallel load).
  s_langSlotScopeStack.push_back(LangSlotScope{std::move(s_langSlotOwnedStrings), std::move(s_freedLangResources),
                                               std::move(s_scopeHandouts), std::move(s_scopeMarks),
                                               std::move(s_scopeHandoutPtrs)});
  // Moved-from sets are valid but unspecified; clear() guarantees the inner
  // scope starts with empty tracking sets.
  s_langSlotOwnedStrings.clear();
  s_freedLangResources.clear();
  s_scopeHandoutPtrs.clear();
}

void PopLangSlotScope() {
  if (s_langSlotScopeStack.empty()) {
    return;
  }
  LangSlotScope scope = std::move(s_langSlotScopeStack.back());
  s_langSlotScopeStack.pop_back();
  s_langSlotOwnedStrings = std::move(scope.savedStrings);
  s_freedLangResources = std::move(scope.savedFreed);
  s_scopeHandouts = std::move(scope.savedHandouts);
  s_scopeMarks = std::move(scope.savedMarks);
  s_scopeHandoutPtrs = std::move(scope.savedHandoutPtrs);
}

// Mutable on purpose: the array is the VM-side staging buffer (never the
// module-facing const args), and consumed entries are nulled in place so a
// later sweep pass cannot release them twice.
// Release one handout resource exactly once (the freed-guard set makes a
// struct-copied LangSlot's shared pin safe: the first release inserts the
// pointer, every later release skips it). Primitive slots release nothing.
// Iterator entries release their pending Next handouts first (same guard
// discipline), then their own pin.
static void ReleaseHandoutResource(const LangSlot &s) {
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::ModuleApiRelease);
  switch (s.type) {
    case LANG_SLOT_STRING: {
      if (s.value.strVal == nullptr) {
        break;
      }
      s_langSlotOwnedStrings.erase(s.value.strVal);
      if (s_freedLangResources.find(s.value.strVal) == s_freedLangResources.end()) {
        s_freedLangResources.insert(s.value.strVal);
        free((void *)s.value.strVal);
      }
      break;
    }
    case LANG_SLOT_BYTES: {
      if (s.value.ptrVal == nullptr) {
        break;
      }
      s_langSlotOwnedStrings.erase(s.value.ptrVal);
      if (s_freedLangResources.find(s.value.ptrVal) == s_freedLangResources.end()) {
        s_freedLangResources.insert(s.value.ptrVal);
        free(s.value.ptrVal);
      }
      break;
    }
    case LANG_SLOT_OBJECT: {
      if (s.value.ptrVal == nullptr) {
        break;
      }
      // The dedup set intentionally KEEPS naming a released pointer: a
      // re-staged handout must not re-pin (the re-pin would land after the
      // freed-guard entry and its sweep release would be suppressed), and a
      // recycled slab address skipping its pin stays protected by the VM's
      // own reference for the call's duration.
      if (s_freedLangResources.find(s.value.ptrVal) == s_freedLangResources.end()) {
        NativeHeldRefsRemove(reinterpret_cast<GcHeader *>(s.value.ptrVal));
        GcUnref(reinterpret_cast<GcHeader *>(s.value.ptrVal));
        s_freedLangResources.insert(s.value.ptrVal);
      }
      break;
    }
    case LANG_SLOT_ITERATOR: {
      if (s.value.ptrVal == nullptr) {
        break;
      }
      auto *it = static_cast<Iterator *>(s.value.ptrVal);
      ReleaseHandoutResource(it->pendingKey);
      ReleaseHandoutResource(it->pendingVal);
      it->pendingKey = LangSlot{};
      it->pendingVal = LangSlot{};
      // The dedup set keeps naming the released pointer (same reasoning as
      // the object arm: a re-staged handout must not re-pin after the
      // freed-guard entry exists).
      if (s_freedLangResources.find(s.value.ptrVal) == s_freedLangResources.end()) {
        NativeHeldRefsRemove(reinterpret_cast<GcHeader *>(s.value.ptrVal));
        GcUnref(reinterpret_cast<GcHeader *>(s.value.ptrVal));
        s_freedLangResources.insert(s.value.ptrVal);
      }
      break;
    }
    case LANG_SLOT_FUNCTION: {
      if (s.value.ptrVal == nullptr) {
        break;
      }
      if (s_freedLangResources.find(s.value.ptrVal) == s_freedLangResources.end()) {
        s_freedLangResources.insert(s.value.ptrVal);
        LangFreeFunctionRef(static_cast<LangFuncRef *>(s.value.ptrVal));
      }
      break;
    }
    default: {
      break;
    }
  }
}

// Public alias kept for the callers outside this file (the iterator advance
// engine releases the previous pair's handouts through it).
void ReleaseLangSlotHandout(const LangSlot &s) { ReleaseHandoutResource(s); }

void CleanupLangSlotArgs(LangSlot *args, size_t count) {
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::ModuleApiRelease);
  for (size_t i = 0; i < count; ++i) {
    ReleaseHandoutResource(args[i]);
    args[i] = LangSlot{};
  }
}

void FreeLangSlotString(const char *str) {
  if (str != nullptr) {
    s_langSlotOwnedStrings.erase(str);
    free(const_cast<char *>(str));
  }
}

// Register one handout in the current scope's ordered registry (the
// per-kind tracking sets keep their guard roles).
static void RegisterScopeHandout(const LangSlot &s) {
  switch (s.type) {
    case LANG_SLOT_STRING:
    case LANG_SLOT_BYTES:
    case LANG_SLOT_OBJECT:
    case LANG_SLOT_ITERATOR:
    case LANG_SLOT_FUNCTION: {
      s_scopeHandouts.push_back(s);
      break;
    }
    default: {
      break;
    }
  }
}

// Release every handout registered at or after mark (the OpenScope
// boundaries live in s_scopeMarks). The freed-guard set makes repeated
// registration of one resource safe.
static void ReleaseScopeRange(size_t mark) {
  if (mark > s_scopeHandouts.size()) {
    return;
  }
  for (size_t i = mark; i < s_scopeHandouts.size(); ++i) {
    ReleaseHandoutResource(s_scopeHandouts[i]);
  }
  s_scopeHandouts.resize(mark);
}

// Release every handout of the current scope, except the one an iterator
// advance produced. The callback-scope sweep and the iterator advance sweep
// share this body.
static void SweepScopeHandouts(const LangSlot *produced) {
  const bool keepProduced =
    produced != nullptr && (produced->type == LANG_SLOT_OBJECT || produced->type == LANG_SLOT_ITERATOR);
  for (const LangSlot &handout : s_scopeHandouts) {
    if (keepProduced && handout.type == produced->type && handout.value.ptrVal == produced->value.ptrVal) {
      continue;
    }
    ReleaseHandoutResource(handout);
  }
  s_scopeHandouts.clear();
  // Also free any strdup'd strings created during the call that were not registered
  // through the ordered path (defensive: the sets and the registry are kept in
  // sync, so this is normally empty).
  for (auto *ptr : s_langSlotOwnedStrings) {
    if (s_freedLangResources.find(ptr) == s_freedLangResources.end()) {
      free(const_cast<void *>(ptr));
    }
  }
  s_langSlotOwnedStrings.clear();
  s_freedLangResources.clear();
}

void CleanupUnconsumedArgs(LangSlot *args, size_t count) {
  // The unified scope sweep: every handout (arguments included - they were
  // registered at the boundary's conversion) releases here exactly once.
  (void)args;
  (void)count;
  SweepScopeHandouts(nullptr);
}

void CleanupIteratorAdvanceHandouts(const LangSlot *produced) {
  // The advance opened its own scope (the native next callback runs outside
  // every native call). Everything the callback built on the way to the
  // produced value releases now. The produced object or iterator is the one
  // exception: its creation reference stays with the caller, which consumes
  // it through ConsumeIteratorProducedRef once the value is rooted. A
  // produced string, bytes value or function reference is swept like any
  // other handout, because the conversion already gave the VM value a
  // resource of its own.
  SweepScopeHandouts(produced);
}

// Consume a native-iterator produced value's handout (the advance engine's
// CallNative-equivalent: the value crossed into VM ownership, so the
// creation pin and its sweep-visibility entry drop here). This must NOT
// touch the call-scoped freed-guard set: the advance runs outside any call
// scope, so an insert there would outlive its scope and - once the slab
// reuses the address - suppress a legitimate release of an unrelated later
// object.
// Deep-copy one argument slot for the nested native call in Call: the
// boundary's argument conversion consumes string/bytes staging, so the
// copies must own fresh resources and the caller's borrow array stays
// intact - strings get a fresh staged buffer, bytes a fresh payload,
// functions a fresh ref wrapper holding its own CallableExt retain,
// objects their own scope-registered pin.
static LangSlot CloneLangSlotArg(const LangSlot &src) {
  LangSlot copy = src;
  copy.strLen = 0;
  switch (src.type) {
    case LANG_SLOT_STRING: {
      const size_t len = LangSlotStrLen(&src);
      auto *buf = static_cast<char *>(malloc(len + 1));
      if (len > 0 && src.value.strVal != nullptr) {
        memcpy(buf, src.value.strVal, len);
      }
      buf[len] = '\0';
      copy.value.strVal = buf;
      copy.strLen = len;
      s_freedLangResources.erase(buf);
      s_langSlotOwnedStrings.insert(buf);
      RegisterScopeHandout(copy);
      break;
    }
    case LANG_SLOT_BYTES: {
      auto *b = static_cast<LangBytesBuffer *>(src.value.ptrVal);
      const size_t blen = b != nullptr ? b->len : 0;
      auto *nb = static_cast<LangBytesBuffer *>(malloc(sizeof(LangBytesBuffer) + blen));
      nb->len = blen;
      if (blen > 0 && b != nullptr) {
        memcpy(nb->data, b->data, blen);
      }
      copy.value.ptrVal = nb;
      s_freedLangResources.erase(nb);
      s_langSlotOwnedStrings.insert(nb);
      RegisterScopeHandout(copy);
      break;
    }
    case LANG_SLOT_FUNCTION: {
      auto *ref = static_cast<LangFuncRef *>(src.value.ptrVal);
      if (ref != nullptr) {
        auto *dup = new LangFuncRef(*ref);
        s_freedLangResources.erase(dup);
        if (ref->callable != nullptr) {
          static_cast<CallableExt *>(ref->callable)->retain();
          NativeHeldCallablesAdd(static_cast<CallableExt *>(ref->callable));
        }
        copy.value.ptrVal = dup;
        RegisterScopeHandout(copy);
      }
      break;
    }
    case LANG_SLOT_OBJECT: {
      if (src.value.ptrVal != nullptr) {
        copy.value.ptrVal = src.value.ptrVal;
        if (s_scopeHandoutPtrs.insert(src.value.ptrVal).second) {
          GcRef(reinterpret_cast<GcHeader *>(src.value.ptrVal));
          NativeHeldRefsAdd(reinterpret_cast<GcHeader *>(src.value.ptrVal), "call-arg");
          RegisterScopeHandout(copy);
        }
      }
      break;
    }
    default:
      break;
  }
  return copy;
}

void ConsumeIteratorProducedRef(const LangSlot &out) {
  if (out.type == LANG_SLOT_OBJECT && out.value.ptrVal != nullptr) {
    NativeHeldRefsRemove(reinterpret_cast<GcHeader *>(out.value.ptrVal));
    GcUnref(reinterpret_cast<GcHeader *>(out.value.ptrVal));
  } else if (out.type == LANG_SLOT_ITERATOR && out.value.ptrVal != nullptr) {
    NativeHeldRefsRemove(reinterpret_cast<GcHeader *>(out.value.ptrVal));
    GcUnref(reinterpret_cast<GcHeader *>(out.value.ptrVal));
  }
}

// ========== Slot conversion ==========

LangSlot ConvertVmSlotToLangSlot(VM *vm, const Slot &slot) {
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::ModuleApiPin);
  LangSlot result;
  // Zero the tail field with the value union: every producer below either
  // sets strLen explicitly (strings) or must leave it 0 (non-string kinds).
  result.type = LANG_SLOT_INVALID;
  result.strLen = 0;
  memset(&result.value, 0, sizeof(result.value));

  switch (slot.Type()) {
    case SlotBool: {
      result.type = LANG_SLOT_BOOL;
      result.value.boolVal = slot.GetBool() ? 1 : 0;
      break;
    }
    case SlotInt: {
      result.type = LANG_SLOT_INT;
      result.value.intVal = slot.GetInt();
      break;
    }
    case SlotFloat: {
      result.type = LANG_SLOT_FLOAT;
      result.value.floatVal = slot.GetFloat();
      break;
    }
    case SlotString: {
      result.type = LANG_SLOT_STRING;
      // Length-preserving staging: ALang strings carry embedded NULs and
      // strdup would truncate the payload at the first NUL
      // byte. malloc+memcpy keeps every byte; the buffer stays NUL-terminated
      // so strlen-based consumers are unchanged, and strLen records the true
      // byte length for length-aware consumers (LangSlotStrLen).
      const GcString *gs = slot.GetString();
      const size_t byteLen = gs != nullptr ? gs->data.size() : 0;
      auto *copy = static_cast<char *>(malloc(byteLen + 1));
      if (byteLen > 0) {
        memcpy(copy, gs->data.data(), byteLen);
      }
      copy[byteLen] = '\0';
      result.value.strVal = copy;
      result.strLen = byteLen;
      // A fresh staging copy can land on an address an earlier buffer freed
      // in this call scope (the sweep releases the iterator's previous
      // advance pair mid-call); the stale freed-guard entry must not keep
      // naming the address for the old buffer, or the call-end sweep skips
      // this buffer's release and every recycled address leaks one staging
      // copy. Reset the guard for the new owner (same rule as ApiMakeString).
      s_freedLangResources.erase(result.value.strVal);
      s_langSlotOwnedStrings.insert(result.value.strVal);
      RegisterScopeHandout(result);
      break;
    }
    case SlotBytes: {
      auto *bytes = slot.GetBytes();
      result.type = LANG_SLOT_BYTES;
      size_t byteLen = bytes != nullptr ? bytes->data.size() : 0;
      auto *buf = static_cast<LangBytesBuffer *>(malloc(sizeof(LangBytesBuffer) + byteLen));
      buf->len = byteLen;
      if (byteLen > 0) {
        memcpy(buf->data, bytes->data.data(), byteLen);
      }
      result.value.ptrVal = buf;
      // Same recycled-address guard reset as the string arm above.
      s_freedLangResources.erase(result.value.ptrVal);
      s_langSlotOwnedStrings.insert(result.value.ptrVal);
      RegisterScopeHandout(result);
      break;
    }
    case SlotObject: {
      result.type = LANG_SLOT_OBJECT;
      result.value.ptrVal = slot.GetObject();
      // The reference crosses into native ownership: pin the refcount AND
      // set the native-retained flag - the sweep frees unmarked non-string
      // objects regardless of refcount, and the holder lives in C++ memory
      // GcMarkRoots cannot see. The pin releases at the call-end scope sweep
      // (or when the module Retains the value, which outlives the scope).
      // One pin per pointer per scope: a repeated handout of the same
      // object aliases the existing pin (the sweep releases once).
      if (s_scopeHandoutPtrs.insert(slot.GetObject()).second) {
        GcRef(reinterpret_cast<GcHeader *>(slot.GetObject()));
        NativeHeldRefsAdd(reinterpret_cast<GcHeader *>(slot.GetObject()), "pin-arg");
        RegisterScopeHandout(result);
      }
      break;
    }
    case SlotFunction: {
      auto *c = slot.GetCallable();
      auto *ref = new LangFuncRef();
      s_freedLangResources.erase(ref);
      ref->codeIndex = c->codeIndex;
      ref->moduleObj = c->module;
      ref->upvalues = c->upvalues;
      ref->vm = vm;
      ref->callable = c;
      c->retain();
      NativeHeldCallablesAdd(c);
      result.type = LANG_SLOT_FUNCTION;
      result.value.ptrVal = ref;
      RegisterScopeHandout(result);
      break;
    }
    case SlotClass: {
      // A class value travels like a function closure: the slot borrows the
      // class callable for the call scope (Retain keeps it longer), and the
      // native-held registry keeps its captured variables traced.
      auto *c = slot.GetCallable();
      if (c == nullptr) {
        break;
      }
      auto *ref = new LangFuncRef();
      s_freedLangResources.erase(ref);
      ref->codeIndex = c->codeIndex;
      ref->moduleObj = c->module;
      ref->vm = vm;
      ref->callable = c;
      c->retain();
      NativeHeldCallablesAdd(c);
      result.type = LANG_SLOT_CLASS;
      result.value.ptrVal = ref;
      RegisterScopeHandout(result);
      break;
    }
    case SlotNativeFunc: {
      auto *nf = slot.GetNativeFunc();
      auto *ref = new LangFuncRef();
      s_freedLangResources.erase(ref);
      ref->isNative = true;
      ref->nativeFunc = reinterpret_cast<LangNativeFunc>(nf != nullptr ? nf->func : nullptr);
      ref->nativeApi = nf != nullptr ? nf->api : nullptr;
      ref->nativeData = nf != nullptr ? nf->data : nullptr;
      ref->vm = vm;
      ref->argCount = nf != nullptr ? nf->argCount : 0;
      if (nf != nullptr) {
        ref->argNames = nf->argNames;
      }
      result.type = LANG_SLOT_FUNCTION;
      result.value.ptrVal = ref;
      RegisterScopeHandout(result);
      break;
    }
    case SlotVoid: {
      result.type = LANG_SLOT_VOID;
      break;
    }
    default: {
      result.type = LANG_SLOT_VOID;
      break;
    }
  }
  return result;
}

Slot ConvertLangSlotToVmSlot(VM *vm, const LangSlot &aslot) {
  switch (aslot.type) {
    case LANG_SLOT_BOOL: {
      return Slot::Bool(aslot.value.boolVal != 0);
    }
    case LANG_SLOT_INT: {
      return Slot::Int(aslot.value.intVal);
    }
    case LANG_SLOT_FLOAT: {
      return Slot::Float(aslot.value.floatVal);
    }
    case LANG_SLOT_STRING: {
      // Copy + free: the string staging stays EPHEMERAL (freed at the
      // conversion, exactly like the pre-borrow model) - deferring the frees
      // to the call-end sweep fragments the allocator and the GC slab under
      // string-churn workloads. Only object/iterator/function handouts are
      // call-scope borrows; a string slot's buffer must not be reused after
      // the slot crossed into VM ownership (the old consuming contract).
      // Length-carried semantics: a slot whose strLen is set (MakeString
      // results, VM-staged argument slots) carries the true byte length and
      // may contain embedded NULs. Hand-built slots keep strLen 0 and fall
      // back to strlen (NUL-terminated text) - exact for every sanctioned
      // flow either way.
      const size_t byteLen = LangSlotStrLen(&aslot);
      Slot result = Slot::String(vm->MakeDataString(std::string(aslot.value.strVal, byteLen)));
      // Consuming sink with the freed-set guard: a struct-copied slot shares
      // one buffer across copies, and a pointer another release helper (or
      // this conversion, twice over one reused argument array) already
      // freed must not be freed again - the repeat release would drop a
      // buffer a surviving slot still names.
      if (s_freedLangResources.find(aslot.value.strVal) == s_freedLangResources.end()) {
        s_freedLangResources.insert(aslot.value.strVal);
        s_langSlotOwnedStrings.erase(aslot.value.strVal);
        free((void *)aslot.value.strVal);
      }
      return result;
    }
    case LANG_SLOT_BYTES: {
      auto *buf = static_cast<LangBytesBuffer *>(aslot.value.ptrVal);
      Slot result = Slot::Bytes(GcNew<GcBytes>(buf != nullptr ? buf->data : "", buf != nullptr ? buf->len : 0));
      // Consuming sink, same discipline as the string arm above.
      if (buf != nullptr && s_freedLangResources.find(buf) == s_freedLangResources.end()) {
        s_freedLangResources.insert(buf);
        s_langSlotOwnedStrings.erase(buf);
        free(buf);
      }
      return result;
    }
    case LANG_SLOT_OBJECT: {
      auto *obj = static_cast<Object *>(aslot.value.ptrVal);
      // Borrow semantics: the native caller may hold and REUSE the same
      // LangSlot across calls (Set stores, Call arguments), so
      // the native-retained flag MUST survive this conversion - clearing it
      // here would strip the sweep keep-alive from an object the native
      // still references (observed as the TerminalBackend stale-receiver
      // SIGSEGV). The flag clears on Release / VM teardown only.
      return Slot::MakeObject(obj);
    }
    case LANG_SLOT_ITERATOR: {
      auto *it = static_cast<Iterator *>(aslot.value.ptrVal);
      if (it == nullptr) {
        return Slot::Void();
      }
      // The slot hands its initial GC reference to the VM value (same
      // lifetime pattern as LANG_SLOT_OBJECT); the flag stays for the same
      // borrow reason as above.
      return Slot::MakeIterator(it);
    }
    case LANG_SLOT_FUNCTION: {
      auto *ref = static_cast<LangFuncRef *>(aslot.value.ptrVal);
      if (ref == nullptr) {
        return Slot::Void();
      }
      // Non-consuming conversion (borrow model): the callable gains its own
      // reference for the VM value; the module's handout ref stays a
      // call-scope borrow the sweep releases, so the same slot can feed
      // several Call invocations inside one native call. A ref another
      // release path already consumed (degenerate hand-built refs only) is
      // skipped via the freed-set guard.
      if (s_freedLangResources.find(ref) != s_freedLangResources.end()) {
        return Slot::Void();
      }
      if (ref->isNative) {
        // Native function value (NewFunction or a SlotNativeFunc handout):
        // rebuild the NativeFuncExt slot; no callable or registry entry
        // exists behind it. The ext carries the api pointer saved with the
        // ref (the master table pointer, same as RegisterFunctions rows -
        // per-thread clones happen at dispatch like every native call).
        return Slot::NativeFunc(reinterpret_cast<void *>(ref->nativeFunc), ref->nativeApi, ref->nativeData,
                                ref->argCount, ref->argNames);
      }
      if (ref->callable != nullptr) {
        auto *c = static_cast<CallableExt *>(ref->callable);
        c->retain();
        return Slot::MakeCallable(c, Slot::kTagFunction);
      }
      auto *c = new CallableExt();
      c->codeIndex = ref->codeIndex;
      c->module = static_cast<Object *>(ref->moduleObj);
      c->upvalues = static_cast<Upvalue **>(ref->upvalues);
      // Derive upvalueCount from the authoritative Code (freeVarNames size)
      // rather than trusting a count carried through the opaque LangFuncRef,
      // so a malformed/externally-constructed ref cannot desync the GC walk.
      // Degenerate path (no callable behind the ref): the freshly built ext
      // is the value's only owner, so the ref consumes here.
      c->upvalueCount = static_cast<int>(vm->GetFreeVarCount(ref->codeIndex));
      s_freedLangResources.insert(ref);
      LangFreeFunctionRef(ref);
      return Slot::MakeCallable(c, Slot::kTagFunction);
    }
    case LANG_SLOT_CLASS: {
      // Non-consuming conversion, the function arm's discipline: the VM
      // value takes its own reference on the class callable and the module's
      // handout stays a call-scope borrow.
      auto *ref = static_cast<LangFuncRef *>(aslot.value.ptrVal);
      if (ref == nullptr || ref->callable == nullptr || s_freedLangResources.find(ref) != s_freedLangResources.end()) {
        return Slot::Void();
      }
      auto *c = static_cast<CallableExt *>(ref->callable);
      c->retain();
      return Slot::Class(c);
    }
    case LANG_SLOT_VOID: {
      return Slot::Void();
    }
    default: {
      return Slot::Void();
    }
  }
}

// ========== Module API function implementations ==========

// Copies the argument names of one registration row (see LangFunctionReg). A
// row without names yields an empty vector, and keyword calls to that
// function then fail at the call site.
static std::vector<std::string> CopyArgNames(int argCount, const char *const *argNames) {
  std::vector<std::string> names;
  if (argNames != nullptr && argCount > 0) {
    names.reserve(static_cast<size_t>(argCount));
    for (int i = 0; i < argCount; ++i) {
      names.emplace_back(argNames[i] != nullptr ? argNames[i] : "");
    }
  }
  return names;
}

// Builds the native function value described by one registration row. The
// capability identity on the value names the module namespace the row is
// registered in. The value is not stored anywhere yet.
static Slot MakeNativeFuncSlot(LangModuleApi *api, Object *namespaceObj, const LangFunctionReg *reg) {
  Slot nativeSlot = Slot::NativeFunc(reinterpret_cast<void *>(reg->func), api, reg->data, reg->argCount,
                                     CopyArgNames(reg->argCount, reg->argNames));
  if (auto *ext = nativeSlot.GetNativeFunc()) {
    ext->capModule = namespaceObj->className;
    ext->capFunc = reg->name;
  }
  return nativeSlot;
}

// Checks one registration row against the row contract: the struct covers
// the layout, and the name and the function are present.
static bool FunctionRegIsValid(const LangFunctionReg *reg) {
  return reg->structSize >= sizeof(LangFunctionReg) && reg->name != nullptr && reg->name[0] != '\0' &&
         reg->func != nullptr;
}

// The table is validated as a whole before anything is registered, so a
// rejected row leaves the namespace unchanged. Rows may be longer than the
// layout this VM knows: the first row's structSize is the stride of the
// table.
static LangStatus ApiRegisterFunctions(LangModuleApi *api, const LangFunctionReg *regs, int *failedIndex) {
  auto *state = ModuleApiState::From(api);
  auto *namespaceObj = state->moduleNamespace;
  auto *vm = state->vm;
  if (failedIndex != nullptr) {
    *failedIndex = 0;
  }
  if (regs == nullptr || regs[0].structSize < sizeof(LangFunctionReg)) {
    return LANG_INVALID_ARG;
  }
  const size_t stride = regs[0].structSize;
  std::vector<std::pair<uint32_t, Slot>> pending;
  std::unordered_set<uint32_t> seen;
  for (int index = 0;; ++index) {
    auto *reg = reinterpret_cast<const LangFunctionReg *>(reinterpret_cast<const char *>(regs) +
                                                          static_cast<size_t>(index) * stride);
    if (reg->name == nullptr) {
      break;
    }
    const char *why = nullptr;
    uint32_t nameId = 0;
    if (!FunctionRegIsValid(reg)) {
      why = "the struct must cover LangFunctionReg and carry a non-empty name and a function";
    } else {
      nameId = vm->InternName(reg->name);
      if (!seen.insert(nameId).second) {
        why = "the name is repeated in the table";
      } else {
        VM::ContainerGuard containerGuard(*vm);
        if (namespaceObj->attrs.Find(nameId) != nullptr) {
          why = "the name is already registered in the module namespace";
        } else {
          pending.emplace_back(nameId, MakeNativeFuncSlot(api, namespaceObj, reg));
        }
      }
    }
    if (why != nullptr) {
      if (failedIndex != nullptr) {
        *failedIndex = index;
      }
      LOG_E << "RegisterFunctions rejected row " << index << " of module '" << namespaceObj->className << "': " << why;
      return LANG_INVALID_ARG;
    }
  }
  for (auto &entry : pending) {
    VM::ContainerGuard containerGuard(*vm);
    namespaceObj->attrs.Insert(entry.first, std::move(entry.second));
  }
  return LANG_OK;
}

static LangSlot ApiMakeInt(LangModuleApi *api, int64_t val) {
  (void)api;
  LangSlot result = {};  // zero strLen: every Make* leaves the tail field defined
  result.type = LANG_SLOT_INT;
  result.value.intVal = val;
  return result;
}

static LangSlot ApiMakeFloat(LangModuleApi *api, double val) {
  (void)api;
  LangSlot result = {};
  result.type = LANG_SLOT_FLOAT;
  result.value.floatVal = val;
  return result;
}

static LangSlot ApiMakeBool(LangModuleApi *api, int val) {
  (void)api;
  LangSlot result = {};
  result.type = LANG_SLOT_BOOL;
  result.value.boolVal = val;
  return result;
}

static LangSlot ApiMakeString(LangModuleApi *api, const char *data, size_t len) {
  (void)api;
  LangSlot result = {};
  result.type = LANG_SLOT_STRING;
  // Heap copy to avoid stack-use-after-return: InternString in
  // ConvertLangSlotToVmSlot copies the string (so the heap copy leaks
  // harmlessly), but intermediate stack reuse could corrupt the original
  // pointer before InternString reads it. len is authoritative and may count
  // embedded NULs; the copy stays NUL-terminated for strlen-based consumers.
  char *copy = static_cast<char *>(malloc(len + 1));
  if (len > 0 && data != nullptr) {
    memcpy(copy, data, len);
  }
  copy[len] = '\0';
  result.value.strVal = copy;
  result.strLen = len;
  // Register the copy in the call-scope tracking set. Consumption (conversion to
  // a VM slot) frees and unregisters it; CleanupUnconsumedArgs frees whatever is
  // left when the native call ends - on return AND on throw - which closes the
  // orphan-MakeString leak class: slots used only as intermediates (e.g. module
  // init paths) or as RaiseError extension attributes never reach a
  // converting sink and previously leaked their strdup.
  // A fresh allocation can land on an address an earlier buffer freed in this
  // call scope; the freed-guard set still names the OLD buffer there, so the
  // guard must reset for the new owner - otherwise the new buffer's consuming
  // release sees the stale entry, skips the free, and every recycled-address
  // Make* result leaks (the json parse-churn growth).
  s_freedLangResources.erase(result.value.strVal);
  s_langSlotOwnedStrings.insert(result.value.strVal);
  RegisterScopeHandout(result);
  return result;
}

static LangSlot ApiMakeBytes(LangModuleApi *api, const char *data, size_t len) {
  (void)api;
  LangSlot result = {};
  result.type = LANG_SLOT_BYTES;
  auto *buf = static_cast<LangBytesBuffer *>(malloc(sizeof(LangBytesBuffer) + (len > 0 ? len : 0)));
  buf->len = len;
  if (len > 0) {
    memcpy(buf->data, data != nullptr ? data : "", len);
  }
  result.value.ptrVal = buf;
  // Same ownership story as ApiMakeString: register the malloc'd buffer in the
  // call-scope tracking set so consumption (conversion to a VM slot) or the
  // end-of-call sweep frees it. ConvertLangSlotToVmSlot's BYTES case inserts
  // the pointer into s_freedLangResources, which keeps the sweep from
  // double-freeing buffers that were already converted. A recycled address
  // carries a stale guard entry for the old buffer - reset it (same reason
  // as the ApiMakeString arm).
  s_freedLangResources.erase(result.value.ptrVal);
  s_langSlotOwnedStrings.insert(result.value.ptrVal);
  RegisterScopeHandout(result);
  return result;
}

static LangSlot ApiMakeVoid(LangModuleApi *api) {
  (void)api;
  LangSlot result = {};
  result.type = LANG_SLOT_VOID;
  return result;
}

static LangSlot ApiNewContainer(LangModuleApi *api, int kind) {
  if (kind == LANG_CONTAINER_NONE) {
    // Plain object: no array/dict/set data, empty attrs map. Attributes are
    // read and written through Get/Set with the attribute name as the key.
    auto *obj = GcNew<Object>();
    obj->className = "object";
    obj->classCodeIndex = 0;
    LangSlot result = {};
    result.type = LANG_SLOT_OBJECT;
    result.value.ptrVal = obj;
    GcRef(reinterpret_cast<GcHeader *>(obj));
    // Recycled-address guard reset: an earlier mid-call release may have left
    // the freed-guard naming this slab address for a released container; a
    // stale entry would make the sweep skip this container's release and
    // retain the fresh container with its subtree (same rule as ApiMakeString).
    s_freedLangResources.erase(reinterpret_cast<void *>(obj));
    NativeHeldRefsAdd(reinterpret_cast<GcHeader *>(obj), "make");
    RegisterScopeHandout(result);
    return result;
  }
  auto *obj = GcNew<Object>();
  obj->classCodeIndex = 0;
  if (kind == LANG_CONTAINER_LIST) {
    obj->className = "list";
    obj->SetListData(GcNew<List>());
  } else if (kind == LANG_CONTAINER_DICT) {
    obj->className = "dict";
    obj->SetDictData(GcNew<Dict>());
  } else if (kind == LANG_CONTAINER_SET) {
    obj->className = "set";
    obj->SetSetData(GcNew<Set>());
  } else {
    return ApiMakeVoid(api);
  }

  LangSlot result = {};
  result.type = LANG_SLOT_OBJECT;
  result.value.ptrVal = obj;
  GcRef(reinterpret_cast<GcHeader *>(obj));
  // Recycled-address guard reset (same reason as the plain-object arm).
  s_freedLangResources.erase(reinterpret_cast<void *>(obj));
  NativeHeldRefsAdd(reinterpret_cast<GcHeader *>(obj), "make");
  RegisterScopeHandout(result);
  return result;
}

// Adapter for NewIterator: the VM's iterator advance invokes plain
// (nativeCtx, out) callbacks, while the module-facing contract passes the
// api first. The wrapper carries the api captured at NewIterator time; it
// is freed by the destroy adapter, which the VM invokes exactly once when
// the iterator is collected.
struct LoopNativeIterWrap {
  LangModuleApi *api;
  bool (*userNext)(LangModuleApi *api, void *nativeCtx, LangSlot *out);
  void (*userDestroy)(LangModuleApi *api, void *nativeCtx);
  void *nativeCtx;
};

static bool LoopNativeIterNext(void *wrapCtx, LangSlot *out) {
  auto *w = static_cast<LoopNativeIterWrap *>(wrapCtx);
  return w->userNext(w->api, w->nativeCtx, out);
}

static void LoopNativeIterDestroy(void *wrapCtx) {
  auto *w = static_cast<LoopNativeIterWrap *>(wrapCtx);
  auto *api = w->api;
  auto *userDestroy = w->userDestroy;
  void *nativeCtx = w->nativeCtx;
  delete w;
  if (userDestroy != nullptr) {
    userDestroy(api, nativeCtx);
  }
}

static LangSlot ApiNewIterator(LangModuleApi *api, void *nativeCtx,
                               bool (*next)(LangModuleApi *api, void *nativeCtx, LangSlot *out),
                               void (*destroy)(LangModuleApi *api, void *nativeCtx)) {
  auto *w = new LoopNativeIterWrap();
  w->api = api;
  w->userNext = next;
  w->userDestroy = destroy;
  w->nativeCtx = nativeCtx;
  auto *it = GcNew<Iterator>();
  it->kind = IteratorNative;
  it->container = nullptr;
  it->index = 0;
  it->nativeCtx = w;
  it->nativeNext = LoopNativeIterNext;
  it->nativeDestroy = LoopNativeIterDestroy;
  // The returned slot holds the iterator's initial GC reference (matching the
  // list()/set()/dict() pattern; for-in / slot lifetime manages the rest).
  LangSlot result = {};
  result.type = LANG_SLOT_ITERATOR;
  result.value.ptrVal = it;
  GcRef(reinterpret_cast<GcHeader *>(it));
  NativeHeldRefsAdd(reinterpret_cast<GcHeader *>(it), "make-iterator");
  RegisterScopeHandout(result);
  return result;
}

// The plain-object arms of the container protocol delegate to the attribute
// store below; the entry points themselves left the public table when
// attribute access folded into Get/Set.
static LangSlot ApiGetAttr(LangModuleApi *api, void *objPtr, const char *attrName);
static void ApiSetAttr(LangModuleApi *api, void *objPtr, const char *attrName, LangSlot val);

static void ApiSet(LangModuleApi *api, LangSlot container, LangSlot key, LangSlot val, uint32_t flags) {
  auto *vm = ApiVm(api);
  if (container.type != LANG_SLOT_OBJECT || container.value.ptrVal == nullptr) {
    return;
  }
  auto *obj = static_cast<Object *>(container.value.ptrVal);
  // Borrow model: the container takes its own reference (the conversion
  // adds one); the caller's slot is never consumed and stays valid until
  // the call ends. Storing a raw borrow the module does not own (e.g. the
  // Receiver() slot) is safe - nobody's pin is dropped.
  // Same container-lock discipline as the interpreter's guarded ops: the
  // Insert may rehash the entry storage while a guarded for-in advance is
  // still reading it (recursive; no-op when not parallel).
  VM::ContainerGuard containerGuard(*vm);
  if (obj->listData != nullptr) {
    Slot vmVal = ConvertLangSlotToVmSlot(vm, val);
    Slot notifyVal = vmVal;
    if ((flags & LANG_SET_APPEND) != 0 || !(key.type == LANG_SLOT_INT)) {
      // Append (or a non-index key, which cannot address a slot): the key is
      // ignored, the value lands after the last element.
      if (obj->listData->intMode) {
        if (vmVal.IsInt()) {
          obj->listData->intElements.push_back(vmVal.GetInt());
        } else {
          obj->listData->FlushIntElements();
          obj->listData->elements.emplace_back(std::move(vmVal));
        }
      } else {
        obj->listData->elements.emplace_back(std::move(vmVal));
      }
      vm->NotifyContainerWrite(obj, "append", Slot::Int(static_cast<ssize_t>(obj->listData->Len() - 1)), notifyVal,
                               Slot::Void());
      return;
    }
    // Index store (same intMode branches as the interpreter's subscript
    // store): out of range is a no-op, matching the old ListGet tolerance.
    ssize_t idx = key.value.intVal;
    if (idx < 0 || static_cast<size_t>(idx) >= obj->listData->Len()) {
      return;
    }
    Slot oldValue = obj->listData->intMode ? Slot::Int(obj->listData->intElements[static_cast<size_t>(idx)])
                                           : obj->listData->elements[static_cast<size_t>(idx)];
    if (obj->listData->intMode) {
      if (vmVal.IsInt()) {
        obj->listData->intElements[static_cast<size_t>(idx)] = vmVal.GetInt();
      } else {
        obj->listData->FlushIntElements();
        obj->listData->elements[static_cast<size_t>(idx)] = std::move(vmVal);
      }
    } else {
      obj->listData->elements[static_cast<size_t>(idx)] = std::move(vmVal);
    }
    vm->NotifyContainerWrite(obj, "set", Slot::Int(idx), notifyVal, oldValue);
    return;
  }
  if (obj->dictData != nullptr) {
    Slot vmKey = ConvertLangSlotToVmSlot(vm, key);
    Slot vmVal = ConvertLangSlotToVmSlot(vm, val);
    Slot notifyVal = vmVal;
    Slot *oldEntry =
      vm->ContainerTracked(reinterpret_cast<GcHeader *>(obj)) ? obj->dictData->entries.Find(vmKey) : nullptr;
    Slot oldValue = oldEntry != nullptr ? *oldEntry : Slot::Void();
    obj->dictData->entries.Insert(vmKey, std::move(vmVal));
    vm->NotifyContainerWrite(obj, oldEntry != nullptr ? "set" : "add", vmKey, notifyVal, oldValue);
    return;
  }
  if (obj->setData != nullptr) {
    // For a set, key and value are both the member; the member is the value.
    Slot vmElem = ConvertLangSlotToVmSlot(vm, val);
    Slot notifyElem = vmElem;
    bool inserted = obj->setData->members.Insert(std::move(vmElem));
    if (inserted) {
      vm->NotifyContainerWrite(obj, "add", notifyElem, notifyElem, Slot::Void());
    }
    return;
  }
  // Plain object: attribute store (declared flat fields are authoritative,
  // dynamic attributes otherwise), the same path the removed attribute
  // entries took. Attr writes fire no observation events.
  if (key.type == LANG_SLOT_STRING && key.value.strVal != nullptr) {
    ApiSetAttr(api, obj, key.value.strVal, val);
  }
}

static int ApiLen(LangModuleApi *api, LangSlot container) {
  if (container.type != LANG_SLOT_OBJECT || container.value.ptrVal == nullptr) {
    return 0;
  }
  auto *obj = static_cast<Object *>(container.value.ptrVal);
  auto *vm = ApiVm(api);
  if (obj->listData != nullptr) {
    if (vm->ContainerTracked(reinterpret_cast<GcHeader *>(obj))) {
      VM::ContainerGuard containerGuard(*vm);
      vm->NotifyContainerLen(obj);
    }
    return static_cast<int>(obj->listData->Len());
  }
  if (obj->dictData != nullptr) {
    if (vm->ContainerTracked(reinterpret_cast<GcHeader *>(obj))) {
      VM::ContainerGuard containerGuard(*vm);
      vm->NotifyContainerLen(obj);
    }
    return static_cast<int>(obj->dictData->entries.Size());
  }
  if (obj->setData != nullptr) {
    if (vm->ContainerTracked(reinterpret_cast<GcHeader *>(obj))) {
      VM::ContainerGuard containerGuard(*vm);
      vm->NotifyContainerLen(obj);
    }
    return static_cast<int>(obj->setData->members.Size());
  }
  return 0;
}

static LangSlot ApiGet(LangModuleApi *api, LangSlot container, LangSlot key, uint32_t flags) {
  auto *vm = ApiVm(api);
  if (container.type != LANG_SLOT_OBJECT || container.value.ptrVal == nullptr) {
    return ApiMakeVoid(api);
  }
  auto *obj = static_cast<Object *>(container.value.ptrVal);
  bool handOut = (flags & LANG_READ_CONSUME) == 0;
  if (obj->listData != nullptr) {
    if (key.type != LANG_SLOT_INT) {
      return ApiMakeVoid(api);
    }
    ssize_t idx = static_cast<ssize_t>(key.value.intVal);
    if (idx < 0 || static_cast<size_t>(idx) >= obj->listData->Len()) {
      return ApiMakeVoid(api);
    }
    // Same lock discipline as the interpreter's subscript read: copy the
    // element out under the container lock (a concurrent append may realloc).
    VM::ContainerGuard containerGuard(*vm);
    if (vm->ContainerTracked(reinterpret_cast<GcHeader *>(obj))) {
      Slot keySlot = Slot::Int(idx);
      Slot elem = obj->listData->intMode ? Slot::Int(obj->listData->intElements[static_cast<size_t>(idx)])
                                         : obj->listData->elements[static_cast<size_t>(idx)];
      if (handOut) {
        vm->NotifyContainerElementRead(obj, keySlot, elem);
      } else {
        vm->NotifyContainerRead(obj, keySlot);
      }
      // The read callback runs user code, which may have shrunk the list.
      if (static_cast<size_t>(idx) >= obj->listData->Len()) {
        return ApiMakeVoid(api);
      }
      elem = obj->listData->intMode ? Slot::Int(obj->listData->intElements[static_cast<size_t>(idx)])
                                    : obj->listData->elements[static_cast<size_t>(idx)];
      return ConvertVmSlotToLangSlot(vm, elem);
    }
    if (obj->listData->intMode) {
      return ApiMakeInt(api, obj->listData->intElements[static_cast<size_t>(idx)]);
    }
    return ConvertVmSlotToLangSlot(vm, obj->listData->elements[static_cast<size_t>(idx)]);
  }
  if (obj->dictData != nullptr || obj->setData != nullptr) {
    Slot vmKey = ConvertLangSlotToVmSlot(vm, key);
    Slot *found = nullptr;
    {
      VM::ContainerGuard containerGuard(*vm);
      found = obj->dictData != nullptr ? obj->dictData->entries.Find(vmKey) : nullptr;
      if (found == nullptr && obj->setData != nullptr) {
        // Set membership read: the key is the member itself.
        if (obj->setData->members.Contains(vmKey)) {
          found = &vmKey;  // converted below from the caller's own key slot
        }
      }
      if (found == nullptr) {
        return ApiMakeVoid(api);
      }
      if (handOut && obj->dictData != nullptr) {
        Slot valueCopy = *found;
        vm->NotifyContainerElementRead(obj, vmKey, valueCopy);
        return ConvertVmSlotToLangSlot(vm, valueCopy);
      }
      if (obj->dictData != nullptr) {
        vm->NotifyContainerRead(obj, vmKey);
        return ConvertVmSlotToLangSlot(vm, *found);
      }
      // Set member: hand-out fires the element event, consume the plain one.
      Slot member = vmKey;
      if (handOut) {
        vm->NotifyContainerElementRead(obj, member, member);
      } else {
        vm->NotifyContainerRead(obj, member);
      }
      return ConvertVmSlotToLangSlot(vm, member);
    }
  }
  // Plain object: attribute read (declared flat fields, dynamic attrs and
  // dict-shaped storage all resolve here, the same as ApiGetAttr).
  if (key.type == LANG_SLOT_STRING && key.value.strVal != nullptr) {
    return ApiGetAttr(api, obj, key.value.strVal);
  }
  return ApiMakeVoid(api);
}

static LangStatus ApiPark(LangModuleApi *api, const LangParkOpts *opts, int *resumed) {
  auto *state = ModuleApiState::From(api);
  if (resumed != nullptr) {
    *resumed = LANG_RESUMED;
  }
  if (opts == nullptr || opts->structSize < sizeof(LangParkOpts) || opts->flags != 0 || opts->reserved != 0 ||
      resumed == nullptr) {
    return LANG_INVALID_ARG;
  }
  auto *hf = static_cast<HeapFrame *>(state->heapFrame);
  auto *vm = state->vm;
  if (hf == nullptr) {
    // Not in coroutine context - synchronous fallback. Caller retains
    // ownership of ioContext, so do NOT run the release callbacks here (the
    // caller frees the context via its normal synchronous error path).
    *resumed = LANG_RESUMED;
    return LANG_OK;
  }

  // Resume path: the VM re-entered the native function with the resume
  // context set to the raw ioContext (Wake unwraps the binding before
  // resuming). The native function takes ownership and frees it via its
  // normal resume path - running a release callback here would double-free.
  if (state->resumeContext != nullptr) {
    *resumed = LANG_RESUMED;
    return LANG_OK;
  }

  // First call: wrap (ioContext, cleanup, abandon) in a CoroNativeContextEntry
  // so VM shutdown can dispatch the release callbacks if this coroutine is
  // abandoned in CORO_WAITING state, and cancel-time abandons can revoke the
  // wake sources. Wake unwraps the entry on resume, passing the raw ioContext
  // back through the resume context - the native function then frees it via
  // its normal resume path (running a release callback there would
  // double-free).
  if (vm->nestedNativeDepth() > 0) {
    // Status-form report (the throw channel left the API in the
    // error-channel stage): a park inside a nested native call would corrupt
    // the pending wait of the outer call. The VM raises the equivalent
    // catchable RuntimeError at the call boundary.
    state->pendingErrorTypeNameOwned = "RuntimeError";
    state->pendingErrorMsgOwned =
      "cannot yield coroutine inside a nested native call: blocking in a callback invoked by a "
      "native function would corrupt the pending wait of the outer call";
    state->pendingErrorTypeName = state->pendingErrorTypeNameOwned.c_str();
    state->pendingErrorMsg = state->pendingErrorMsgOwned.c_str();
    state->pendingErrorAttrs.clear();
    return LANG_EXCEPTION_PENDING;
  }
  auto *entry = new CoroNativeContextEntry();
  entry->ctx = opts->ioContext;
  entry->ownerApi = api;
  entry->cleanup = opts->cleanup;
  entry->abandon = opts->abandon;
  // Release store: a wake scanner that observes the entry pointer pairs with
  // this publish and therefore also observes the field writes above (the
  // frame can already be listed in nativeParkedCoros_ from a previous park,
  // so the scanner is not ordered by the registration below).
  hf->coroNativeContext.store(entry, std::memory_order_release);
  hf->coroNativeContextWrapped.store(true, std::memory_order_relaxed);
  // Wait-slot install revocation: drop staged module wakes keyed to an older
  // context before the WAITING publish.
  vm->RevokeStaleModuleWakes(hf, opts->ioContext);
  // Arm the teardown flush BEFORE publishing WAITING (same ordering contract
  // as VM::CoroBlock).
  hf->parkTeardown.store(true, std::memory_order_seq_cst);
  hf->ForceState(CORO_WAITING);
  vm->ParkNativeCoro(hf);
  // Cancel-window re-check (same contract as VM::CoroBlock).
  if (hf->cancelRequested.load(std::memory_order_acquire)) {
    vm->CoroForceWake(hf);
  }
  *resumed = LANG_PARKED;
  return LANG_OK;
}

static LangStatus ApiWake(LangModuleApi *api, const LangWakeOpts *opts, int *delivered) {
  auto *vm = ApiVm(api);
  if (delivered != nullptr) {
    *delivered = LANG_WAKE_REJECTED;
  }
  if (opts == nullptr || opts->structSize < sizeof(LangWakeOpts) || opts->flags != 0 || opts->reserved != 0 ||
      opts->ioContext == nullptr || delivered == nullptr) {
    return LANG_INVALID_ARG;
  }
  if (opts->frame != nullptr) {
    auto *hf = static_cast<HeapFrame *>(opts->frame);
    if (hf == nullptr) {
      // A module context whose coroutine pointer was cleared (cancel-time
      // abandon): nobody to wake - report rejected so the caller drops it.
      return LANG_OK;
    }
    // 0 = delivered; 1 = rejected as a foreign/stale wakeup (the module must
    // re-post the wakeup or drop it when the operation is known finished).
    *delivered = vm->CoroUnblock(hf, opts->ioContext);
    return LANG_OK;
  }
  // Frame-free form: wake every coroutine parked on ioContext. Return value
  // mirrors the frame form's delivered result (close paths stage their
  // completion marker first and proceed either way - a not-yet-registered
  // park observes the marker via its own post-park check).
  vm->WakeCorosParkedOn(opts->ioContext);
  *delivered = LANG_WAKE_DELIVERED;
  return LANG_OK;
}

static LangStatus ApiCancelWake(LangModuleApi *api, void *frame, void *ioContext) {
  auto *vm = ApiVm(api);
  if (frame == nullptr || ioContext == nullptr) {
    return LANG_INVALID_ARG;
  }
  vm->CancelStagedNativeWake(static_cast<HeapFrame *>(frame), ioContext);
  return LANG_OK;
}

static LangSlot ApiGetAttr(LangModuleApi *api, void *objPtr, const char *attrName) {
  auto *obj = static_cast<Object *>(objPtr);
  auto *vm = ApiVm(api);

  // Declared class fields live in flatAttrs (positional) and are the
  // authoritative store for their names, so resolve them FIRST, whatever the
  // slot holds - a void field is a legitimate value the caller interprets as
  // absent. FlatFieldOn resolves through the class's interned symbol ids
  // (the same resolution the interpreter's attr inline cache uses on a
  // miss); weak-declared fields unwrap to their target here, matching the
  // interpreter's reflection readers, and read void once the target is
  // gone. The attrs hash only mirrors declared names as of the last
  // populate, so consulting it first could surface a snapshot captured
  // before a later store.
  Slot flatSlot;
  if (vm->FlatFieldOn(obj, attrName, flatSlot)) {
    // The unwrap gate is the class's weak declaration: a user-built weakref
    // stored in an ordinary attribute reads back the holder itself, the same
    // answer the interpreter's dot read gives.
    Slot upgraded = vm->WeakAttrOn(obj, vm->InternName(attrName)) ? vm->WeakAttrUnwrap(flatSlot) : flatSlot;
    return ConvertVmSlotToLangSlot(vm, upgraded);
  }

  // Dynamic attributes (declared names never land here - every store path
  // writes declared names to flatAttrs). Guarded: another worker's attr
  // Insert on the same shared object can Rehash and free the bucket buffer
  // between our Find and the found-slot read (same lock the interpreter's
  // attr ops hold).
  LangSlot attrResult;
  bool haveAttr = false;
  {
    VM::ContainerGuard containerGuard(*vm);
    uint32_t attrId = vm->InternName(attrName);
    auto *found = obj->attrs.Find(attrId);
    if (found != nullptr) {
      Slot upgraded = vm->WeakAttrOn(obj, attrId) ? vm->WeakAttrUnwrap(*found) : *found;
      attrResult = ConvertVmSlotToLangSlot(vm, upgraded);
      haveAttr = true;
    }
  }
  if (haveAttr) {
    return attrResult;
  }

  // Then check dictData entries (dict key access). Reader-side container
  // lock: the Find walks the entry storage and the returned slot must stay
  // valid through the conversion - both race a cross-worker Insert rehash.
  if (obj->dictData != nullptr) {
    VM::ContainerGuard containerGuard(*vm);
    GcString *gs = vm->InternString(attrName);
    Slot keySlot = Slot::String(gs);
    Slot *found = obj->dictData->entries.Find(keySlot);
    if (found != nullptr) {
      // The entry is copied before its read event: the callback is user code
      // that may change the dict and move the entry storage. A missing key
      // reads nothing and raises no event.
      Slot valueCopy = *found;
      vm->NotifyContainerElementRead(obj, keySlot, valueCopy);
      return ConvertVmSlotToLangSlot(vm, valueCopy);
    }
  }

  LangSlot result = {};
  result.type = LANG_SLOT_VOID;
  return result;
}

static void ApiSetAttr(LangModuleApi *api, void *objPtr, const char *attrName, LangSlot val) {
  auto *vm = ApiVm(api);
  auto *obj = static_cast<Object *>(objPtr);
  // Route through the interpreter's attribute store: declared names write
  // the authoritative flatAttrs slot (a hash-only write would be invisible
  // to ALang reads of the same name), dynamic names land in the attrs hash,
  // and the cycle insertion probe plus the attr GC note run like every
  // other store shape. Borrow model: the conversion gives the attribute its
  // own reference; the caller's slot is never consumed.
  vm->SetObjectAttr(obj, attrName, ConvertLangSlotToVmSlot(vm, val));
}

// Container kind of a slot: LANG_CONTAINER_NONE for a plain object and for
// every slot that is not an object.
static int ApiContainerKind(LangModuleApi *api, LangSlot container) {
  if (container.type != LANG_SLOT_OBJECT) {
    return LANG_CONTAINER_NONE;
  }
  auto *obj = static_cast<Object *>(LangSlotPtr(&container));
  if (obj == nullptr) {
    return LANG_CONTAINER_NONE;
  }
  if (obj->listData != nullptr) {
    return LANG_CONTAINER_LIST;
  }
  if (obj->dictData != nullptr) {
    return LANG_CONTAINER_DICT;
  }
  if (obj->setData != nullptr) {
    return LANG_CONTAINER_SET;
  }
  return LANG_CONTAINER_NONE;
}

static bool ApiHas(LangModuleApi *api, LangSlot container, LangSlot key) {
  auto *vm = ApiVm(api);
  if (container.type != LANG_SLOT_OBJECT || container.value.ptrVal == nullptr) {
    return false;
  }
  auto *obj = static_cast<Object *>(container.value.ptrVal);
  if (obj->listData != nullptr) {
    if (key.type != LANG_SLOT_INT) {
      return false;
    }
    ssize_t idx = static_cast<ssize_t>(key.value.intVal);
    return idx >= 0 && static_cast<size_t>(idx) < obj->listData->Len();
  }
  if (obj->dictData != nullptr || obj->setData != nullptr) {
    Slot vmKey = ConvertLangSlotToVmSlot(vm, key);
    VM::ContainerGuard containerGuard(*vm);
    if (obj->dictData != nullptr) {
      return obj->dictData->entries.Find(vmKey) != nullptr;
    }
    return obj->setData->members.Contains(vmKey);
  }
  // Plain object: an attribute is present when ApiGetAttr resolves it
  // (declared-void fields read as absent, matching the flat-slot comment).
  if (key.type == LANG_SLOT_STRING && key.value.strVal != nullptr) {
    LangSlot v = ApiGetAttr(api, obj, key.value.strVal);
    return v.type != LANG_SLOT_VOID;
  }
  return false;
}

static void ApiDelete(LangModuleApi *api, LangSlot container, LangSlot key) {
  auto *vm = ApiVm(api);
  if (container.type != LANG_SLOT_OBJECT || container.value.ptrVal == nullptr) {
    return;
  }
  auto *obj = static_cast<Object *>(container.value.ptrVal);
  VM::ContainerGuard containerGuard(*vm);
  if (obj->listData != nullptr) {
    if (key.type != LANG_SLOT_INT) {
      return;
    }
    ssize_t idx = static_cast<ssize_t>(key.value.intVal);
    if (idx < 0 || static_cast<size_t>(idx) >= obj->listData->Len()) {
      return;
    }
    obj->listData->FlushIntElements();
    Slot removed = obj->listData->elements[static_cast<size_t>(idx)];
    obj->listData->elements.erase(obj->listData->elements.begin() + idx);
    vm->NotifyContainerWrite(obj, "del", Slot::Int(idx), Slot::Void(), removed);
    return;
  }
  if (obj->dictData != nullptr) {
    Slot vmKey = ConvertLangSlotToVmSlot(vm, key);
    Slot *oldEntry =
      vm->ContainerTracked(reinterpret_cast<GcHeader *>(obj)) ? obj->dictData->entries.Find(vmKey) : nullptr;
    Slot oldValue = oldEntry != nullptr ? *oldEntry : Slot::Void();
    obj->dictData->entries.Erase(vmKey);
    vm->NotifyContainerWrite(obj, "del", vmKey, Slot::Void(), oldValue);
    return;
  }
  if (obj->setData != nullptr) {
    Slot vmKey = ConvertLangSlotToVmSlot(vm, key);
    bool removed = obj->setData->members.Erase(vmKey);
    if (removed) {
      vm->NotifyContainerWrite(obj, "del", vmKey, Slot::Void(), vmKey);
    }
    return;
  }
}

static LangSlot ApiIter(LangModuleApi *api, LangSlot container, uint32_t flags) {
  if (container.type != LANG_SLOT_OBJECT || container.value.ptrVal == nullptr) {
    return ApiMakeVoid(api);
  }
  auto *obj = static_cast<Object *>(container.value.ptrVal);
  IteratorKind kind = IteratorInvalid;
  if (obj->listData != nullptr) {
    kind = IteratorList;
  } else if (obj->dictData != nullptr) {
    kind = IteratorDict;
  } else if (obj->setData != nullptr) {
    kind = IteratorSet;
  } else {
    // Plain objects have no iterator in this protocol stage; use Get with
    // the attribute names a module tracks instead.
    return ApiMakeVoid(api);
  }
  // The iterator's container is the list/dict/set DATA header (the same
  // GcHeader the VM's iter() intrinsic passes); the object rides along as
  // ownerObj for the read events.
  GcHeader *dataHdr = nullptr;
  if (kind == IteratorList) {
    dataHdr = reinterpret_cast<GcHeader *>(obj->listData);
  } else if (kind == IteratorDict) {
    dataHdr = reinterpret_cast<GcHeader *>(obj->dictData);
  } else {
    dataHdr = reinterpret_cast<GcHeader *>(obj->setData);
  }
  Iterator *it = CreateIterator(kind, dataHdr, obj);
  it->consumeReads = (flags & LANG_READ_CONSUME) != 0;
  LangSlot result = {};
  result.type = LANG_SLOT_ITERATOR;
  result.value.ptrVal = it;
  GcRef(reinterpret_cast<GcHeader *>(it));
  // Recycled-address guard reset: a released iterator's freed-guard entry
  // must not keep naming this slab address, or the sweep skips the fresh
  // iterator's release (same rule as ApiMakeString).
  s_freedLangResources.erase(reinterpret_cast<void *>(it));
  NativeHeldRefsAdd(reinterpret_cast<GcHeader *>(it), "iter");
  RegisterScopeHandout(result);
  return result;
}

// Advance a container-backed iterator one pair. The element/key/value are
// copied before their read event (the same discipline the removed per-kind
// callbacks used), the events fire here per the iterator's consumeReads
// flag, and each Next releases the pair the previous call handed out - the
// handout pins stay valid until the next Next call, the call-end sweep, or
// iterator destruction (callback-scope discipline; a module that keeps a
// value longer must copy it or Retain it).
static bool ApiNextContainerPair(LangModuleApi *api, Iterator *it, LangSlot *key, LangSlot *val) {
  auto *vm = ApiVm(api);
  auto *obj = it->ownerObj;
  VM::ContainerGuard containerGuard(*vm);
  bool tracked = obj != nullptr && vm->ContainerTracked(reinterpret_cast<GcHeader *>(obj));
  if (it->kind == IteratorList) {
    auto *lst = reinterpret_cast<List *>(it->container);
    if (lst == nullptr || it->index < 0 || it->index >= it->bound || static_cast<size_t>(it->index) >= lst->Len()) {
      return false;
    }
    lst->FlushIntElements();
    if (static_cast<size_t>(it->index) >= lst->Len()) {
      return false;
    }
    ssize_t idx = static_cast<ssize_t>(it->index);
    Slot elem =
      lst->intMode ? Slot::Int(lst->intElements[static_cast<size_t>(idx)]) : lst->elements[static_cast<size_t>(idx)];
    if (tracked && !it->consumeReads) {
      vm->NotifyContainerElementRead(obj, Slot::Int(idx), elem);
    } else if (tracked) {
      vm->NotifyContainerRead(obj, Slot::Int(idx));
    }
    elem =
      lst->intMode ? Slot::Int(lst->intElements[static_cast<size_t>(idx)]) : lst->elements[static_cast<size_t>(idx)];
    *key = ApiMakeInt(api, idx);
    *val = ConvertVmSlotToLangSlot(vm, elem);
    ++it->index;
    return true;
  }
  if (it->kind == IteratorDict) {
    auto *dict = reinterpret_cast<Dict *>(it->container);
    if (dict == nullptr) {
      return false;
    }
    auto iter = dict->entries.OrdinalAt(static_cast<size_t>(it->index));
    if (it->index >= it->bound || !(iter != dict->entries.end())) {
      return false;
    }
    Slot keyCopy = iter.Key();
    Slot valCopy = iter.Value();
    if (tracked && !it->consumeReads) {
      vm->NotifyContainerElementRead(obj, keyCopy, valCopy);
    } else if (tracked) {
      vm->NotifyContainerRead(obj, keyCopy);
    }
    // The callback may have changed the dict; re-read the entry.
    iter = dict->entries.OrdinalAt(static_cast<size_t>(it->index));
    if (!(iter != dict->entries.end())) {
      return false;
    }
    *key = ConvertVmSlotToLangSlot(vm, iter.Key());
    *val = ConvertVmSlotToLangSlot(vm, iter.Value());
    ++it->index;
    return true;
  }
  if (it->kind == IteratorSet) {
    auto *set = reinterpret_cast<Set *>(it->container);
    if (set == nullptr) {
      return false;
    }
    auto iter = set->members.OrdinalAt(static_cast<size_t>(it->index));
    if (it->index >= it->bound || !(iter != set->members.end())) {
      return false;
    }
    Slot member = *iter;
    if (tracked && !it->consumeReads) {
      vm->NotifyContainerElementRead(obj, member, member);
    } else if (tracked) {
      vm->NotifyContainerRead(obj, member);
    }
    iter = set->members.OrdinalAt(static_cast<size_t>(it->index));
    if (!(iter != set->members.end())) {
      return false;
    }
    *key = ConvertVmSlotToLangSlot(vm, *iter);
    *val = ConvertVmSlotToLangSlot(vm, *iter);
    ++it->index;
    return true;
  }
  return false;
}

static bool ApiNext(LangModuleApi *api, LangSlot iter, LangSlot *key, LangSlot *val) {
  if (key != nullptr) {
    *key = LangSlot{};
    key->type = LANG_SLOT_VOID;
  }
  if (val != nullptr) {
    *val = LangSlot{};
    val->type = LANG_SLOT_VOID;
  }
  if (iter.type != LANG_SLOT_ITERATOR || iter.value.ptrVal == nullptr || key == nullptr || val == nullptr) {
    return false;
  }
  auto *it = static_cast<Iterator *>(iter.value.ptrVal);
  if (it->kind == IteratorNative) {
    if (it->nativeNext == nullptr) {
      return false;
    }
    // The adapter filled val only; the key stays void.
    return it->nativeNext(it->nativeCtx, val);
  }
  // Release the pair the previous Next handed out before producing the new
  // one (callback-scope handout discipline; see ApiNextContainerPair).
  ReleaseLangSlotHandout(it->pendingKey);
  ReleaseLangSlotHandout(it->pendingVal);
  it->pendingKey = LangSlot{};
  it->pendingVal = LangSlot{};
  if (!ApiNextContainerPair(api, it, key, val)) {
    return false;
  }
  it->pendingKey = *key;
  it->pendingVal = *val;
  return true;
}

// ========== Function Reference API ==========

static LangStatus ApiNewFunction(LangModuleApi *api, const LangFunctionReg *reg, LangSlot *out) {
  if (out != nullptr) {
    *out = LangSlot{};
    out->type = LANG_SLOT_VOID;
  }
  if (reg == nullptr || reg->structSize < sizeof(LangFunctionReg) || reg->func == nullptr) {
    return LANG_INVALID_ARG;
  }
  auto *ref = new LangFuncRef();
  // A fresh allocation can land on an address an earlier function ref freed
  // in this call scope; the freed-set must not keep naming the address for
  // the old (already deleted) owner, or the consuming sink misreads the new
  // ref as released and drops it (the same recycled-address rule the Make*
  // string entries follow).
  s_freedLangResources.erase(ref);
  ref->isNative = true;
  ref->nativeFunc = reg->func;
  ref->nativeApi = api;
  ref->nativeData = reg->data;
  ref->vm = ApiVm(api);
  ref->argCount = reg->argCount;
  ref->argNames = CopyArgNames(reg->argCount, reg->argNames);

  LangSlot result = {};
  result.type = LANG_SLOT_FUNCTION;
  result.value.ptrVal = ref;
  // The wrapper is a call-scope handout: the VM stores only the raw
  // native-func ext when the slot crosses into VM ownership (Set/return),
  // so nothing owns the wrapper after conversion. Registering it makes the
  // call-end sweep free it; a module that keeps calling the slot within the
  // call uses it before the sweep, and a module that needs it to outlive
  // the call must Retain it (which clones a persistent handle).
  RegisterScopeHandout(result);
  if (out != nullptr) {
    *out = result;
  }
  return LANG_OK;
}

// Shared auto-retainer for objects returned by ApiCall: prevents GC
// collection while the native caller still has a LangSlot pointing at the
// object. The set MUST be shared (mutex-protected), not thread_local: the
// barrier collector runs on ONE thread, and a thread_local set made every
// other thread's retained results invisible to GcMarkRoots - the sweep freed
// them while the native holder still used them (the downstream
// stale-receiver crash family; the same cross-thread blindness the
// temp-root registry fix closed for intrinsic temporaries).
static std::mutex gRetainerMutex;
// The module's persistent pins (Retain): true per-holder counting keyed by
// the value's resource pointer. kind selects the release shape; handle
// carries the persistent backing (a function slot's cloned ref; other kinds
// keep the original resource). Two holders retaining one value carry their
// own counts, and either one's release leaves the other's intact.
struct RetainedPin {
  size_t count;
  int kind;  // LangSlot type of the retained value
  LangSlot handle;
};
static std::unordered_map<const void *, RetainedPin> gRetainedPins;

// Stash a caught ALang exception as the current call's pending report (the
// module reads it through PendingError). A user-thrown exception instance
// carries its class name, message and attributes in the Slot::Exception
// payload - the C++ wrapper only records the ToString rendering - so the
// payload is read first; VM-raised internal errors fall back to the wrapper
// fields. The strings and attrs are copied into the state's owned storage
// (the exception object dies here).
static void StashExceptionAsPending(ModuleApiState *state, const Exception &e) {
  Slot value = e.value();
  if (value.Type() == SlotException) {
    auto *info = value.GetException();
    if (info != nullptr) {
      // SweepPhase frees non-string/bytes objects regardless of refcount, so
      // root the payload before the string copies below can allocate.
      GcCollector::TempRootGuard infoGuard(reinterpret_cast<GcHeader *>(info));
      state->pendingErrorTypeNameOwned = info->className.empty() ? std::string("RuntimeError") : info->className;
      state->pendingErrorMsgOwned = info->message;
      for (const auto &attr : info->extAttrs) {
        state->pendingErrorAttrs.emplace_back(attr.first, attr.second);
      }
    } else {
      state->pendingErrorTypeNameOwned = "RuntimeError";
      state->pendingErrorMsgOwned = e.what();
    }
  } else if (value.Type() != SlotVoid) {
    // A raw thrown value (throw "str" / 42 / a container): the report's msg
    // carries the rendering and the value itself rides the state's payload
    // slot, so the boundary re-raises it as the catchable value - the catch
    // binds the raw value exactly like an ALang throw. Sweepable payloads
    // are temp-rooted until the boundary consumes or clears the report.
    state->pendingErrorMsgOwned = e.what();
    state->pendingErrorPayload = value;
    switch (value.Type()) {
      case SlotFunction:
      case SlotGraph:
      case SlotClass:
      case SlotModule:
      case SlotObject:
      case SlotCoro: {
        GcCollector::instance().AddTempRoot(reinterpret_cast<GcHeader *>(value.GetPtr()));
        break;
      }
      default: {
        break;
      }
    }
  } else {
    state->pendingErrorTypeNameOwned = e.className().empty() ? std::string("RuntimeError") : e.className();
    state->pendingErrorMsgOwned = e.what();
    for (const auto &attr : e.extAttrs()) {
      state->pendingErrorAttrs.emplace_back(attr.first, attr.second);
    }
  }
  state->pendingErrorTypeName = state->pendingErrorTypeNameOwned.c_str();
  state->pendingErrorMsg = state->pendingErrorMsgOwned.c_str();
}

// Places every argument of a keyword call at its parameter (see LangCallOpts
// in lang/api/lang_module.h). A positional argument fills the parameter at
// its own index; a named argument fills the parameter of that name. An ALang
// callee receives its declared defaults for the parameters that stay
// unfilled; a native callee receives Void slots for them. A violation reports
// a TypeError through the pending-error slot and returns false.
static bool ResolveCallArguments(LangModuleApi *api, VM *vm, bool nativeCallee,
                                 const std::vector<std::string> &paramNames, size_t calleeCodeIndex,
                                 const LangSlot *args, int argc, const LangCallOpts *opts, std::vector<LangSlot> &out) {
  size_t paramsSize = paramNames.size();
  if (nativeCallee && static_cast<size_t>(argc) > paramsSize) {
    paramsSize = static_cast<size_t>(argc);
  }
  out.assign(paramsSize, api->MakeVoid(api));
  std::vector<char> filled(paramsSize, 0);
  auto reject = [api](const std::string &msg) {
    RaiseErr(api, "TypeError", msg.c_str());
    return false;
  };
  for (int i = 0; i < argc; ++i) {
    const char *name = i < opts->nameCount ? opts->argNames[i] : nullptr;
    size_t index = static_cast<size_t>(i);
    if (name != nullptr) {
      size_t found = paramsSize;
      for (size_t p = 0; p < paramNames.size(); ++p) {
        if (paramNames[p] == name) {
          found = p;
          break;
        }
      }
      if (found == paramsSize) {
        return reject("the called function has no parameter named '" + std::string(name) + "'");
      }
      index = found;
    } else if (index >= paramsSize) {
      return reject("too many positional arguments (" + std::to_string(argc) +
                    ") for the called function (max: " + std::to_string(paramNames.size()) + ")");
    }
    if (index < filled.size() && filled[index] != 0) {
      return reject("parameter '" + paramNames[index] + "' is filled twice in the call");
    }
    out[index] = args[i];
    filled[index] = 1;
  }
  if (nativeCallee) {
    return true;
  }
  for (size_t p = 0; p < paramNames.size(); ++p) {
    Slot fallback;
    if (filled[p] == 0 && vm->FunctionArgDefault(calleeCodeIndex, p, fallback)) {
      out[p] = ConvertVmSlotToLangSlot(vm, fallback);
      filled[p] = 1;
    }
  }
  for (size_t p = 0; p < paramNames.size(); ++p) {
    if (filled[p] == 0) {
      return reject("missing required argument '" + paramNames[p] + "'");
    }
  }
  return true;
}

// Restores the receiver of an api struct when the call it was set for ends.
struct ReceiverRestore {
  ModuleApiState *state;
  void *saved;
  ~ReceiverRestore() { state->receiver = saved; }
};

// Shared body of Call and CallEx (see lang/api/lang_module.h). opts is
// nullptr for Call.
static LangStatus CallImpl(LangModuleApi *api, LangSlot func, const LangSlot *args, int argc, const LangCallOpts *opts,
                           LangSlot *out) {
  if (out == nullptr) {
    return LANG_INVALID_ARG;
  }
  *out = api->MakeVoid(api);
  auto *ref = func.type == LANG_SLOT_FUNCTION ? static_cast<LangFuncRef *>(LangSlotPtr(&func)) : nullptr;
  if (ref == nullptr || argc < 0 || (argc > 0 && args == nullptr)) {
    return LANG_INVALID_ARG;
  }
  auto *vm = static_cast<VM *>(ref->vm);

  // Nested-call pending discipline: an error this call reported before the
  // nested ALang run must survive it, and an ALang exception escaping the
  // nested run lands here as the current call's pending report (the module
  // reads it through PendingError) instead of crossing the boundary as a
  // C++ exception.
  auto *state = ModuleApiState::From(api);
  const char *savedTypeName = state->pendingErrorTypeName;
  const char *savedMsg = state->pendingErrorMsg;
  auto savedAttrs = std::move(state->pendingErrorAttrs);
  std::string savedTypeNameOwned = std::move(state->pendingErrorTypeNameOwned);
  std::string savedMsgOwned = std::move(state->pendingErrorMsgOwned);
  const bool hadOuterPending = savedTypeName != nullptr || savedMsg != nullptr;
  state->ClearPendingError();
  struct PendingRestore {
    ModuleApiState *state;
    const char *typeName;
    const char *msg;
    std::vector<std::pair<std::string, ExceptionAttrValue>> attrs;
    std::string typeNameOwned;
    std::string msgOwned;
    bool had;
    bool failed;
    ~PendingRestore() {
      // A failure escaping the nested run supersedes the outer report (the
      // same mixed-mode rule as a throw at the boundary): the
      // exception-derived report stays current.
      if (!had || failed) {
        return;
      }
      state->pendingErrorTypeName = typeName;
      state->pendingErrorMsg = msg;
      state->pendingErrorTypeNameOwned = std::move(typeNameOwned);
      state->pendingErrorMsgOwned = std::move(msgOwned);
      state->pendingErrorAttrs = std::move(attrs);
    }
  } pendingRestore{state,
                   savedTypeName,
                   savedMsg,
                   std::move(savedAttrs),
                   std::move(savedTypeNameOwned),
                   std::move(savedMsgOwned),
                   hadOuterPending,
                   false};

  // Keyword arguments resolve against the parameter names of the callee.
  std::vector<LangSlot> resolved;
  const LangSlot *callArgs = args;
  int callArgc = argc;
  if (opts != nullptr && opts->argNames != nullptr && opts->nameCount > 0) {
    bool ok = false;
    if (ref->isNative) {
      ok = ResolveCallArguments(api, vm, true, ref->argNames, 0, args, argc, opts, resolved);
    } else {
      ok = ResolveCallArguments(api, vm, false, vm->FunctionArgNames(ref->codeIndex), ref->codeIndex, args, argc, opts,
                                resolved);
    }
    if (!ok) {
      pendingRestore.failed = true;
      return LANG_EXCEPTION_PENDING;
    }
    callArgs = resolved.data();
    callArgc = static_cast<int>(resolved.size());
  }

  // Nested-run scope: the nested boundary's sweep must release only this
  // call's own handouts - the caller's handouts (the function slot, the
  // argument slots) are saved on the scope stack and restored by the pop.
  Slot result;
  {
    LangSlotScopeGuard lsg;
    if (ref->isNative) {
      // Nested native call (a function of an imported module): the same
      // nested pending discipline wraps the boundary raise.
      LangNativeFunc nativeFunc = ref->nativeFunc;
      auto *apiStruct = static_cast<LangModuleApi *>(ref->nativeApi);
      // The nested boundary's argument conversion consumes string/bytes
      // staging: hand it deep copies so the caller's borrow array stays
      // intact (the copies register in this scope and release with it).
      std::vector<LangSlot> ownedArgs;
      ownedArgs.reserve(callArgc > 0 ? static_cast<size_t>(callArgc) : 0);
      for (int i = 0; i < callArgc; ++i) {
        ownedArgs.push_back(CloneLangSlotArg(callArgs[i]));
      }
      // The receiver of a nested native callee is the one CallEx names in
      // its options, and nothing for Call. CallNative reads the receiver
      // from the api struct it is given, so the call runs on the thread's
      // clone with that receiver set for its duration.
      auto *callState = ModuleApiState::From(vm->CloneApiForThread(apiStruct));
      ReceiverRestore receiverRestore{callState, callState->receiver};
      callState->receiver = nullptr;
      if (opts != nullptr && opts->receiver.type == LANG_SLOT_OBJECT) {
        callState->receiver = LangSlotPtr(&opts->receiver);
      }
      bool yielded = false;
      try {
        result =
          vm->CallNativePublic(nativeFunc, callState->Public(), ref->nativeData, ownedArgs.data(), callArgc, &yielded);
      } catch (const Exception &e) {
        pendingRestore.failed = true;
        StashExceptionAsPending(state, e);
        // The nested scope closes on this return: release the argument
        // clones it registered before the scope pops, otherwise their pins
        // and buffers outlive the call as native-held references.
        CleanupUnconsumedArgs(nullptr, 0);
        return LANG_EXCEPTION_PENDING;
      }
      if (yielded) {
        CleanupUnconsumedArgs(nullptr, 0);
        return LANG_OK;
      }
    } else {
      // Call the function through the VM
      std::vector<Slot> vmArgs(static_cast<size_t>(callArgc));
      for (int i = 0; i < callArgc; ++i) {
        vmArgs[static_cast<size_t>(i)] = ConvertLangSlotToVmSlot(vm, CloneLangSlotArg(callArgs[i]));
      }
      auto *moduleObj = static_cast<Object *>(ref->moduleObj);
      auto *upvalues = static_cast<Upvalue **>(ref->upvalues);
      // The ref owns a reference on the callable; the anchor copy retains
      // its own so a generator target keeps the closure (and its borrowed
      // upvalue array) alive for the suspended frame's lifetime.
      auto *anchorCallable = static_cast<CallableExt *>(ref->callable);
      if (anchorCallable != nullptr) {
        anchorCallable->retain();
      }
      Slot closureAnchor = Slot::Function(anchorCallable);
      try {
        result = vm->CallFunctionAndReturn(ref->codeIndex, moduleObj, upvalues, vmArgs, std::move(closureAnchor));
      } catch (const Exception &e) {
        // An ALang exception escaping the nested run becomes the current
        // call's pending report; the module checks PendingError after the
        // call.
        pendingRestore.failed = true;
        StashExceptionAsPending(state, e);
        // Same as the nested-native arm above: the scope pops on this
        // return, so the argument clones release here.
        CleanupUnconsumedArgs(nullptr, 0);
        return LANG_EXCEPTION_PENDING;
      }
    }
    // Release the nested run's own handouts before the scope pops; the
    // caller's handouts come back with the pop.
    CleanupUnconsumedArgs(nullptr, 0);
  }

  // Convert the result back to LangSlot OUTSIDE the nested scope: the
  // returned slot is a borrow of the CALLER's scope (the handout releases
  // with the module's call-end sweep; Retain keeps it longer).
  *out = ConvertVmSlotToLangSlot(vm, result);
  return LANG_OK;
}

static LangStatus ApiCall(LangModuleApi *api, LangSlot func, const LangSlot *args, int argc, LangSlot *out) {
  return CallImpl(api, func, args, argc, nullptr, out);
}

static LangStatus ApiCallEx(LangModuleApi *api, LangSlot func, const LangSlot *args, int argc, const LangCallOpts *opts,
                            LangSlot *out) {
  if (opts != nullptr && opts->structSize < sizeof(LangCallOpts)) {
    if (out != nullptr) {
      *out = api->MakeVoid(api);
    }
    return LANG_INVALID_ARG;
  }
  return CallImpl(api, func, args, argc, opts, out);
}

// Spawn a child coroutine on the parallel scheduler running `func(args...)`.
// The completion callback (optional) fires exactly once at CORO_DONE with
// the result slot, on the thread that ran the final slice.
static LangStatus ApiSpawn(LangModuleApi *api, LangSlot func, const LangSlot *args, int argc, void *onCompleteCtx,
                           void (*onComplete)(LangModuleApi *cbApi, void *ctx, LangSlot *result, bool faulted)) {
  auto *vm = ApiVm(api);
  auto *ref = static_cast<LangFuncRef *>(func.value.ptrVal);
  if (func.type != LANG_SLOT_FUNCTION || ref == nullptr) {
    RaiseErr(api, "TypeError", "Spawn requires a function slot");
    return LANG_TYPE_ERROR;
  }

  if (argc < 0) {
    RaiseErr(api, "TypeError", "Spawn: negative argument count");
    return LANG_INVALID_ARG;
  }

  // Borrow model: func and args are borrows (the conversion takes its own
  // references); the caller's slots stay valid. The deep copy mirrors Call:
  // the boundary's string/bytes conversion consumes staging, so the copies
  // own fresh resources and a reused argument slot survives the spawn.
  std::vector<Slot> vmArgs(static_cast<size_t>(argc));
  for (int i = 0; i < argc; ++i) {
    vmArgs[static_cast<size_t>(i)] = ConvertLangSlotToVmSlot(vm, CloneLangSlotArg(args[i]));
  }

  std::function<void(Slot &, bool)> doneFn = nullptr;
  if (onComplete != nullptr) {
    doneFn = [vm, api, onCompleteCtx, onComplete](Slot &result, bool faulted) {
      // The completion fires outside any native-call scope (at CORO_DONE, on
      // the thread that ran the final slice). Without a scope the strings
      // ConvertVmSlotToLangSlot registers stay in the thread-local tracking
      // set forever and leak. Wrap the callback like CallNative does: the
      // callback consumes the result synchronously, then the leftover
      // registrations are freed before the scope pops. The callback's api is
      // this thread's clone of the module table (CloneApiForThread caches
      // per thread), so api entries are safe to call from inside.
      LangSlotScopeGuard lsg;
      LangSlot langResult = ConvertVmSlotToLangSlot(vm, result);
      LangModuleApi *cbApi = vm->CloneApiForThread(api);
      onComplete(cbApi, onCompleteCtx, &langResult, faulted);
      CleanupUnconsumedArgs(nullptr, 0);
    };
  }

  auto *moduleObj = static_cast<Object *>(ref->moduleObj);
  auto *upvalues = static_cast<Upvalue **>(ref->upvalues);
  // The ref owns a reference on the callable; the frame anchor copy retains
  // its own so an own-name read inside the handler (LoadSelf) sees the
  // running closure.
  auto *anchorCallable = static_cast<CallableExt *>(ref->callable);
  if (anchorCallable != nullptr) {
    anchorCallable->retain();
  }
  Slot closureAnchor = Slot::Function(anchorCallable);
  vm->SpawnFunctionCoro(ref->codeIndex, moduleObj, upvalues, vmArgs, doneFn, std::move(closureAnchor));
  return LANG_OK;
}

// Add one module-owned reference to a GC-backed value (see lang_module.h
// Retain). Function slots get a persistent clone of the handout ref; string
// and bytes slots transfer their staged buffer out of the call-scope sweep.
// The out slot is the persistent handle: pass it to Release/ReleaseToBorrow/Call.
static LangStatus ApiRetain(LangModuleApi *api, LangSlot slot, LangSlot *out) {
  (void)api;
  if (out != nullptr) {
    *out = slot;
  }
  switch (slot.type) {
    case LANG_SLOT_OBJECT: {
      if (slot.value.ptrVal == nullptr) {
        return LANG_INVALID_ARG;
      }
      auto *h = reinterpret_cast<GcHeader *>(slot.value.ptrVal);
      GcRef(h);
      NativeHeldRefsAdd(h, "retain");
      std::lock_guard<std::mutex> lock(gRetainerMutex);
      ++gRetainedPins[slot.value.ptrVal].count;
      gRetainedPins[slot.value.ptrVal].kind = slot.type;
      gRetainedPins[slot.value.ptrVal].handle = slot;
      return LANG_OK;
    }
    case LANG_SLOT_ITERATOR: {
      if (slot.value.ptrVal == nullptr) {
        return LANG_INVALID_ARG;
      }
      auto *h = reinterpret_cast<GcHeader *>(slot.value.ptrVal);
      GcRef(h);
      NativeHeldRefsAdd(h, "retain");
      std::lock_guard<std::mutex> lock(gRetainerMutex);
      ++gRetainedPins[slot.value.ptrVal].count;
      gRetainedPins[slot.value.ptrVal].kind = slot.type;
      gRetainedPins[slot.value.ptrVal].handle = slot;
      return LANG_OK;
    }
    case LANG_SLOT_STRING: {
      if (slot.value.strVal == nullptr) {
        return LANG_INVALID_ARG;
      }
      {
        std::lock_guard<std::mutex> lock(gRetainerMutex);
        ++gRetainedPins[slot.value.strVal].count;
        gRetainedPins[slot.value.strVal].kind = slot.type;
        gRetainedPins[slot.value.strVal].handle = slot;
      }
      // The staged buffer leaves the call-scope sweep: the guard set marks
      // it handled, so the sweep's release skips it while the module owns
      // the buffer. Release frees it (and clears the guard).
      s_langSlotOwnedStrings.erase(slot.value.strVal);
      s_freedLangResources.insert(slot.value.strVal);
      return LANG_OK;
    }
    case LANG_SLOT_BYTES: {
      if (slot.value.ptrVal == nullptr) {
        return LANG_INVALID_ARG;
      }
      {
        std::lock_guard<std::mutex> lock(gRetainerMutex);
        ++gRetainedPins[slot.value.ptrVal].count;
        gRetainedPins[slot.value.ptrVal].kind = slot.type;
        gRetainedPins[slot.value.ptrVal].handle = slot;
      }
      s_langSlotOwnedStrings.erase(slot.value.ptrVal);
      s_freedLangResources.insert(slot.value.ptrVal);
      return LANG_OK;
    }
    case LANG_SLOT_CLASS:
    case LANG_SLOT_FUNCTION: {
      auto *ref = static_cast<LangFuncRef *>(slot.value.ptrVal);
      if (ref == nullptr || out == nullptr) {
        return LANG_INVALID_ARG;
      }
      // The persistent handle owns a fresh ref clone (its own callable
      // retain); the module's handout ref stays a call-scope borrow the
      // sweep releases.
      auto *clone = new LangFuncRef(*ref);
      s_freedLangResources.erase(clone);
      if (ref->callable != nullptr) {
        static_cast<CallableExt *>(ref->callable)->retain();
        NativeHeldCallablesAdd(static_cast<CallableExt *>(ref->callable));
      }
      LangSlot handle = slot;
      handle.value.ptrVal = clone;
      std::lock_guard<std::mutex> lock(gRetainerMutex);
      ++gRetainedPins[clone].count;
      gRetainedPins[clone].kind = slot.type;
      gRetainedPins[clone].handle = handle;
      *out = handle;
      return LANG_OK;
    }
    default: {
      // Non-GC primitives need no pin.
      return LANG_OK;
    }
  }
}

// Drop one module-owned reference (see lang_module.h Release). Releasing a
// value with no outstanding module reference is a safe no-op.
static LangStatus ApiRelease(LangModuleApi *api, LangSlot slot) {
  (void)api;
  const void *key = nullptr;
  switch (slot.type) {
    case LANG_SLOT_OBJECT: {
      key = slot.value.ptrVal;
      break;
    }
    case LANG_SLOT_ITERATOR:
    case LANG_SLOT_BYTES:
    case LANG_SLOT_FUNCTION:
    case LANG_SLOT_CLASS: {
      key = slot.value.ptrVal;
      break;
    }
    case LANG_SLOT_STRING: {
      key = slot.value.strVal;
      break;
    }
    default: {
      return LANG_OK;  // primitives carry no pin
    }
  }
  if (key == nullptr) {
    return LANG_INVALID_ARG;
  }
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::ModuleApiRelease);
  {
    std::lock_guard<std::mutex> lock(gRetainerMutex);
    auto it = gRetainedPins.find(key);
    if (it == gRetainedPins.end()) {
      return LANG_TYPE_ERROR;  // no outstanding module reference
    }
    if (--(it->second.count) != 0) {
      return LANG_OK;
    }
    LangSlot handle = it->second.handle;
    int kind = it->second.kind;
    gRetainedPins.erase(it);
    // Release the persistent backing outside the lock (it may run user
    // destructors / GC work).
    switch (kind) {
      case LANG_SLOT_OBJECT: {
        auto *h = reinterpret_cast<GcHeader *>(handle.value.ptrVal);
        NativeHeldRefsRemove(h);
        GcUnref(h);
        break;
      }
      case LANG_SLOT_ITERATOR: {
        auto *h = reinterpret_cast<GcHeader *>(handle.value.ptrVal);
        NativeHeldRefsRemove(h);
        GcUnref(h);
        break;
      }
      case LANG_SLOT_STRING: {
        s_freedLangResources.erase(handle.value.strVal);
        free((void *)handle.value.strVal);
        break;
      }
      case LANG_SLOT_BYTES: {
        s_freedLangResources.erase(handle.value.ptrVal);
        free(handle.value.ptrVal);
        break;
      }
      case LANG_SLOT_FUNCTION:
      case LANG_SLOT_CLASS: {
        LangFreeFunctionRef(static_cast<LangFuncRef *>(handle.value.ptrVal));
        break;
      }
      default: {
        break;
      }
    }
  }
  return LANG_OK;
}

// Give up one module-owned reference and take the same value back as a
// call-scope borrow (see the ReleaseToBorrow entry in lang/api/lang_module.h). The borrow is a fresh scope
// handout; the persistent backing releases when its count reaches zero.
static LangStatus ApiReleaseToBorrow(LangModuleApi *api, LangSlot slot, LangSlot *out) {
  (void)api;
  if (out == nullptr) {
    return LANG_INVALID_ARG;
  }
  *out = api->MakeVoid(api);
  const void *key = nullptr;
  switch (slot.type) {
    case LANG_SLOT_OBJECT: {
      key = slot.value.ptrVal;
      break;
    }
    case LANG_SLOT_ITERATOR:
    case LANG_SLOT_BYTES:
    case LANG_SLOT_FUNCTION:
    case LANG_SLOT_CLASS: {
      key = slot.value.ptrVal;
      break;
    }
    case LANG_SLOT_STRING: {
      key = slot.value.strVal;
      break;
    }
    default: {
      *out = slot;  // primitives: the value itself is the borrow
      return LANG_OK;
    }
  }
  if (key == nullptr) {
    return LANG_INVALID_ARG;
  }
  LangSlot handle;
  int kind = 0;
  size_t count = 0;
  {
    std::lock_guard<std::mutex> lock(gRetainerMutex);
    auto it = gRetainedPins.find(key);
    if (it == gRetainedPins.end()) {
      return LANG_TYPE_ERROR;
    }
    count = --(it->second.count);
    handle = it->second.handle;
    kind = it->second.kind;
    if (count == 0) {
      gRetainedPins.erase(it);
    }
  }
  // Build the fresh scope handout, then release the persistent backing at
  // zero (outside the lock).
  switch (slot.type) {
    case LANG_SLOT_OBJECT: {
      auto *h = reinterpret_cast<GcHeader *>(slot.value.ptrVal);
      GcRef(h);
      NativeHeldRefsAdd(h, "deref");
      *out = slot;
      RegisterScopeHandout(*out);
      break;
    }
    case LANG_SLOT_ITERATOR: {
      auto *h = reinterpret_cast<GcHeader *>(slot.value.ptrVal);
      GcRef(h);
      NativeHeldRefsAdd(h, "deref");
      *out = slot;
      RegisterScopeHandout(*out);
      break;
    }
    case LANG_SLOT_STRING: {
      size_t len = LangSlotStrLen(&handle);
      auto *buf = static_cast<char *>(malloc(len + 1));
      if (len > 0 && handle.value.strVal != nullptr) {
        memcpy(buf, handle.value.strVal, len);
      }
      buf[len] = '\0';
      out->type = LANG_SLOT_STRING;
      out->value.strVal = buf;
      out->strLen = len;
      s_freedLangResources.erase(buf);
      s_langSlotOwnedStrings.insert(buf);
      RegisterScopeHandout(*out);
      break;
    }
    case LANG_SLOT_BYTES: {
      auto *b = static_cast<LangBytesBuffer *>(handle.value.ptrVal);
      size_t blen = b != nullptr ? b->len : 0;
      auto *nb = static_cast<LangBytesBuffer *>(malloc(sizeof(LangBytesBuffer) + blen));
      nb->len = blen;
      if (blen > 0 && b != nullptr) {
        memcpy(nb->data, b->data, blen);
      }
      out->type = LANG_SLOT_BYTES;
      out->value.ptrVal = nb;
      s_freedLangResources.erase(nb);
      s_langSlotOwnedStrings.insert(nb);
      RegisterScopeHandout(*out);
      break;
    }
    case LANG_SLOT_CLASS:
    case LANG_SLOT_FUNCTION: {
      auto *ref = static_cast<LangFuncRef *>(handle.value.ptrVal);
      auto *fresh = new LangFuncRef(*ref);
      s_freedLangResources.erase(fresh);
      if (ref->callable != nullptr) {
        static_cast<CallableExt *>(ref->callable)->retain();
        NativeHeldCallablesAdd(static_cast<CallableExt *>(ref->callable));
      }
      out->type = slot.type;
      out->value.ptrVal = fresh;
      RegisterScopeHandout(*out);
      break;
    }
    default: {
      break;
    }
  }
  if (count == 0) {
    memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::ModuleApiRelease);
    switch (kind) {
      case LANG_SLOT_OBJECT:
      case LANG_SLOT_ITERATOR: {
        auto *h = reinterpret_cast<GcHeader *>(handle.value.ptrVal);
        NativeHeldRefsRemove(h);
        GcUnref(h);
        break;
      }
      case LANG_SLOT_STRING: {
        s_freedLangResources.erase(handle.value.strVal);
        free((void *)handle.value.strVal);
        break;
      }
      case LANG_SLOT_BYTES: {
        s_freedLangResources.erase(handle.value.ptrVal);
        free(handle.value.ptrVal);
        break;
      }
      case LANG_SLOT_CLASS:
      case LANG_SLOT_FUNCTION: {
        LangFreeFunctionRef(static_cast<LangFuncRef *>(handle.value.ptrVal));
        break;
      }
      default: {
        break;
      }
    }
  }
  return LANG_OK;
}

void SnapshotCallResultRetainers(std::vector<Object *> &out) {
  // Snapshot under the mutex: retained values are inserted/erased from
  // native threads that are NOT parked at the barrier.
  out.clear();
  std::lock_guard<std::mutex> lock(gRetainerMutex);
  out.reserve(gRetainedPins.size());
  for (const auto &entry : gRetainedPins) {
    if (entry.second.kind == LANG_SLOT_OBJECT) {
      out.push_back(static_cast<Object *>(const_cast<void *>(entry.first)));
    }
  }
}

void ClearCallResultRetainers() {
  std::lock_guard<std::mutex> lock(gRetainerMutex);
  gRetainedPins.clear();
}

// Open a release scope inside the current call (see lang_module.h
// OpenScope): values handed out after this point join the scope and
// CloseScope releases them in one batch instead of waiting for call end.
static LangStatus ApiOpenScope(LangModuleApi *api) {
  (void)api;
  s_scopeMarks.push_back(s_scopeHandouts.size());
  return LANG_OK;
}

// Close the innermost open scope and release its handouts.
static LangStatus ApiCloseScope(LangModuleApi *api) {
  (void)api;
  if (s_scopeMarks.empty()) {
    return LANG_INVALID_ARG;
  }
  size_t mark = s_scopeMarks.back();
  s_scopeMarks.pop_back();
  ReleaseScopeRange(mark);
  return LANG_OK;
}

// Load a module by name and hand out its namespace object as a call-scope
// borrow (see the Import entry in lang/api/lang_module.h). A native module
// and a VM-bound module load on demand; a source or precompiled module
// resolves to the namespace the VM already initialized. Load failures land
// as pending typed errors (the module reads them through PendingError) so
// no C++ exception crosses the module boundary.
static LangStatus ApiImport(LangModuleApi *api, const char *moduleName, LangSlot *out) {
  auto *vm = ApiVm(api);
  if (out == nullptr || moduleName == nullptr) {
    return LANG_INVALID_ARG;
  }
  *out = api->MakeVoid(api);
  if (moduleName[0] == '\0') {
    RaiseErr(api, "ImportError", "Import requires a module name");
    return LANG_EXCEPTION_PENDING;
  }
  Object *ns = vm->LoadedModuleNamespace(moduleName);
  if (ns == nullptr) {
    try {
      ns = vm->EnsureNativeModuleLoaded(moduleName);
    } catch (const Exception &e) {
      StashExceptionAsPending(ModuleApiState::From(api), e);
      return LANG_EXCEPTION_PENDING;
    }
  }
  if (ns == nullptr) {
    std::string msg = std::string("module '") + moduleName + "' is not loaded";
    RaiseErr(api, "ImportError", msg.c_str());
    return LANG_EXCEPTION_PENDING;
  }
  *out = ConvertVmSlotToLangSlot(vm, Slot::MakeObject(ns));
  return LANG_OK;
}

// Weak-registry probe support (AL_RAWHOLDER_PROBE): true when the object still
// has a native-held handout entry standing. Entries mirror real refcount
// bumps, so an object reaching rc==0 with an entry alive names a release
// side that consumed the reference without dropping its registry count.
bool GcNativeHeldRegistryContains(GcHeader *h) {
  if (h == nullptr) {
    return false;
  }
  std::lock_guard<std::mutex> lock(gNativeHeldMutex);
  return gNativeHeldRefs.find(h) != gNativeHeldRefs.end();
}

void SnapshotNativeHeldRefs(std::vector<GcHeader *> &out) {
  // Snapshot under the mutex: native threads register/release without
  // parking at the safepoint barrier. The stale/reused-entry guards run here
  // (they need the site map under the same mutex); every consumer of the
  // root set must skip an entry whose memory is no longer a registered GC
  // object.
  out.clear();
  std::vector<GcHeader *> snapshot;
  {
    std::lock_guard<std::mutex> lock(gNativeHeldMutex);
    snapshot.reserve(gNativeHeldRefs.size());
    for (const auto &entry : gNativeHeldRefs) {
      snapshot.push_back(entry.first);
    }
  }
  for (auto *h : snapshot) {
    // Stale/reused-entry guard: an entry whose memory is no longer a
    // REGISTERED GC object is either a raw buffer that wrongly entered the
    // registry or an object whose freed slot was REUSED (as another object
    // or as a container buffer). Consuming it makes the mark walk write
    // marked=true into live payload memory (the +1 slot corruption crash
    // family) and lets the census name freed memory. Skip and name it
    // (rate-limited); the site tag names the inserting path.
    uint64_t stampQword = 0;
    const bool readable = lang::vm::SafeReadQword(reinterpret_cast<uintptr_t>(h) + 8, &stampQword);
    const bool registered = readable && ((stampQword >> 8) & 0xff) == kRegisteredStamp;
    if (!registered) {
      static std::atomic<uint32_t> staleLogs{0};
      if (staleLogs.fetch_add(1, std::memory_order_relaxed) < 16) {
        std::lock_guard<std::mutex> lock(gNativeHeldMutex);
        auto it = gNativeHeldRefs.find(h);
        const char *site = it != gNativeHeldRefs.end() ? it->second.site : "?";
        size_t heldCount = it != gNativeHeldRefs.end() ? it->second.count : 0;
        std::fprintf(stderr,
                     "[NATIVEHELD] stale registry entry (freed-then-reused or foreign): h=%p site=%s count=%llu - "
                     "skipped\n",
                     reinterpret_cast<void *>(h), site, (unsigned long long)heldCount);
        std::fflush(stderr);
      }
      continue;
    }
    // A registered entry whose slot is already freed means the object was
    // rc-destroyed while a native handle still existed - the premature
    // release family. Consuming it would read freed memory; skip it and name
    // the dangle instead (rate-limited - the slabdead unref bust on the
    // same object carries the full forensics).
    if (GcCollector::instance().slab().AsanProbeRangePublic(reinterpret_cast<char *>(h) + 8, sizeof(uint64_t))) {
      static std::atomic<uint32_t> dangleLogs{0};
      if (dangleLogs.fetch_add(1, std::memory_order_relaxed) < 8) {
        std::fprintf(stderr,
                     "[NATIVEHELD] sweep-visibility entry outlived its object: h=%p (native handle never released?)\n",
                     reinterpret_cast<void *>(h));
        std::fflush(stderr);
      }
      continue;
    }
    out.push_back(h);
  }
}

void ClearNativeHeldRefs() {
  std::lock_guard<std::mutex> lock(gNativeHeldMutex);
  gNativeHeldRefs.clear();
}

// Leak-canary capture (see gc_canary.cc): (header, site) pairs with the same
// registered-stamp guard as SnapshotNativeHeldRefs - a stale entry must not
// reach the census walk. Site tags are static literals.
void SnapshotNativeHeldSites(std::vector<std::pair<GcHeader *, const char *>> &out) {
  out.clear();
  std::lock_guard<std::mutex> lock(gNativeHeldMutex);
  out.reserve(gNativeHeldRefs.size());
  for (const auto &entry : gNativeHeldRefs) {
    uint64_t stampQword = 0;
    const bool readable = lang::vm::SafeReadQword(reinterpret_cast<uintptr_t>(entry.first) + 8, &stampQword);
    if (!readable || ((stampQword >> 8) & 0xff) != kRegisteredStamp) {
      continue;
    }
    out.emplace_back(entry.first, entry.second.site);
  }
}

// ========== Error channel ==========

// Report the failure without a C++ exception crossing the module boundary:
// copy the description into the api state's owned storage (type name, msg
// and attrs - the caller's strings and arrays may be transient locals), and
// the VM's native-call boundary converts the stored report into the same
// equivalent typed exception, raised inside the VM's own
// frames. See lang_module.h RaiseError for the contract.
static void ApiRaiseError(LangModuleApi *api, const LangErrorInfo *info) {
  auto *state = ModuleApiState::From(api);
  if (info == nullptr) {
    state->ClearPendingError();
    return;
  }
  state->pendingErrorTypeNameOwned = info->typeName != nullptr ? info->typeName : "";
  state->pendingErrorMsgOwned = info->msg != nullptr ? info->msg : "";
  state->pendingErrorTypeName = info->typeName != nullptr ? state->pendingErrorTypeNameOwned.c_str() : nullptr;
  state->pendingErrorMsg = state->pendingErrorMsgOwned.c_str();
  state->pendingErrorAttrs.clear();
  if (info->attrCount <= 0) {
    return;
  }
  for (int i = 0; i < info->attrCount; ++i) {
    if (info->attrNames == nullptr || info->attrValues == nullptr || info->attrNames[i] == nullptr) {
      continue;
    }
    const LangSlot &v = info->attrValues[i];
    switch (v.type) {
      case LANG_SLOT_INT: {
        state->pendingErrorAttrs.emplace_back(info->attrNames[i], ExceptionAttrValue::FromInt(v.value.intVal));
        break;
      }
      case LANG_SLOT_FLOAT: {
        state->pendingErrorAttrs.emplace_back(info->attrNames[i], ExceptionAttrValue::FromFloat(v.value.floatVal));
        break;
      }
      case LANG_SLOT_STRING: {
        state->pendingErrorAttrs.emplace_back(
          info->attrNames[i],
          ExceptionAttrValue::FromStr(v.value.strVal != nullptr ? std::string(v.value.strVal) : std::string()));
        break;
      }
      default: {
        break;
      }
    }
  }
}

// Query and consume the pending report (see lang_module.h PendingError).
// The filled-out strings are thread_local copies and stay readable until
// the next PendingError call or VM call entry on this thread; the attr
// arrays follow the same window. Consuming clears the report even when
// out is nullptr, so a later PendingError call returns false.
static bool ApiPendingError(LangModuleApi *api, LangErrorInfo *out) {
  auto *state = ModuleApiState::From(api);
  if (state->pendingErrorMsg == nullptr && state->pendingErrorTypeName == nullptr) {
    return false;
  }
  if (out != nullptr) {
    out->structSize = sizeof(LangErrorInfo);
    // The consumed report's strings must stay readable after ClearPendingError
    // empties the state's owned storage: hand out copies held in thread_local
    // storage, alive until the next PendingError call or VM call entry on
    // this thread (same stability window as the attr arrays below).
    static thread_local std::string pendingTypeNameCopy;
    static thread_local std::string pendingMsgCopy;
    pendingTypeNameCopy = state->pendingErrorTypeNameOwned;
    pendingMsgCopy = state->pendingErrorMsgOwned;
    out->typeName = state->pendingErrorTypeName != nullptr ? pendingTypeNameCopy.c_str() : nullptr;
    out->msg = pendingMsgCopy.c_str();
    // Present the owned attr storage through borrowed parallel arrays. The
    // name strings are copies held in thread_local storage: the consumed
    // report's own storage is cleared below, and a pointer into it would
    // dangle for every name longer than the small-string buffer.
    static thread_local std::vector<std::string> pendingAttrNameCopies;
    static thread_local std::vector<const char *> pendingAttrNamePtrs;
    static thread_local std::vector<LangSlot> pendingAttrSlots;
    pendingAttrNameCopies.clear();
    pendingAttrNamePtrs.clear();
    pendingAttrSlots.clear();
    for (const auto &attr : state->pendingErrorAttrs) {
      pendingAttrNameCopies.push_back(attr.first);
      pendingAttrNamePtrs.push_back(pendingAttrNameCopies.back().c_str());
      const ExceptionAttrValue &v = attr.second;
      LangSlot slot = {};
      if (v.kind == ExceptionAttrValue::INT) {
        slot.type = LANG_SLOT_INT;
        slot.value.intVal = v.intVal;
      } else if (v.kind == ExceptionAttrValue::FLOAT) {
        slot.type = LANG_SLOT_FLOAT;
        slot.value.floatVal = v.floatVal;
      } else {
        // The attr string must outlive the consumer's read: hand out a
        // heap copy tracked in the call-scope string set, same lifetime
        // discipline as MakeString handouts.
        char *copy = static_cast<char *>(malloc(v.strVal.size() + 1));
        memcpy(copy, v.strVal.c_str(), v.strVal.size());
        copy[v.strVal.size()] = '\0';
        slot.type = LANG_SLOT_STRING;
        slot.value.strVal = copy;
        slot.strLen = v.strVal.size();
        s_langSlotOwnedStrings.insert(copy);
      }
      pendingAttrSlots.push_back(slot);
    }
    out->attrNames = pendingAttrNamePtrs.data();
    out->attrValues = pendingAttrSlots.data();
    out->attrCount = static_cast<int>(pendingAttrSlots.size());
  }
  state->ClearPendingError();
  return true;
}

// ========== Event loop handle layer (LangLoopApi) ==========

// All loop entries drive the VM-default loop; modules never pass a loop
// object around. The handle layer lives here, above lang::WatchFd and
// lang::AddTimer: each watched fd carries a list of listener handles while
// the loop sees a single registration per fd whose callback fans out to the
// listeners, and timer, activity and posted-callback handles wrap the
// loop-side objects so every module callback receives the api pointer
// captured at Open/Post time.

// Handle kinds of the event-loop layer: every handle starts with its kind so
// Close can route it. The kinds never mix because a module only closes what
// its own open entry returned.
enum LoopHandleKind { kLoopHandleTimer, kLoopHandleFd, kLoopHandleActivity };

// Readiness values of the event loop behind the handle layer, and the
// translation to and from the module-facing LANG_LOOP_* flags.
static constexpr uint32_t kLoopEvRead = 0x0001;
static constexpr uint32_t kLoopEvWrite = 0x0004;

static uint32_t ToLoopEvents(uint32_t moduleEvents) {
  uint32_t events = 0;
  if ((moduleEvents & LANG_LOOP_READ) != 0) {
    events |= kLoopEvRead;
  }
  if ((moduleEvents & LANG_LOOP_WRITE) != 0) {
    events |= kLoopEvWrite;
  }
  return events;
}

static uint32_t ToModuleEvents(uint32_t loopEvents) {
  uint32_t events = 0;
  if ((loopEvents & kLoopEvRead) != 0) {
    events |= LANG_LOOP_READ;
  }
  if ((loopEvents & kLoopEvWrite) != 0) {
    events |= LANG_LOOP_WRITE;
  }
  return events;
}

struct LoopPostedWrap {
  LangModuleApi *api;
  void (*cb)(LangModuleApi *api, void *ctx);
  void *ctx;
};

struct LoopTimerHandle {
  int kind;
  LangModuleApi *api;
  void (*cb)(LangModuleApi *api, void *ctx);
  void *ctx;
  void *inner;
};

struct LoopActivityHandle {
  int kind;
};

// Runs on the loop thread inside the posted-callback drain. The queue owns
// the wrapper; nothing after the user callback touches it (the callback may
// post again or close handles, but never reaches this wrapper).
void LoopPostedAdapter(void *wctx) {
  auto *w = static_cast<LoopPostedWrap *>(wctx);
  // The loop thread runs no native-call boundary of its own: wrap the
  // callback in a scope so its Make*/Get handouts release here instead of
  // accumulating on the thread for the process lifetime.
  LangSlotScopeGuard lsg;
  w->cb(w->api, w->ctx);
  CleanupUnconsumedArgs(nullptr, 0);
  delete w;
}

// Runs on the loop thread when the timer fires. One-shot timers are consumed
// by the loop; the wrapper stays owned by the module until Close, so a
// module context closes the handle when the context dies or earlier to
// cancel a pending fire. Nothing after the user callback touches the
// wrapper: the callback may Close it (the cancel-own-timeout pattern) and
// the wrapper is freed under its feet.
void LoopTimerAdapter(void *hctx, int, uint32_t) {
  auto *h = static_cast<LoopTimerHandle *>(hctx);
  // Scope wrap: see LoopPostedAdapter.
  LangSlotScopeGuard lsg;
  h->cb(h->api, h->ctx);
  CleanupUnconsumedArgs(nullptr, 0);
}

// fd listener handle. claim counts references on top of the
// linked-in-the-list ownership: Close unlinks and drops the list claim, a
// dispatch snapshots the listeners under the data lock with an extra claim
// each and releases after invoking, and the listener is deleted by whichever
// path drops the last claim. This makes Close safe against an in-flight
// dispatch of the same fd without waiting for it. All claim bookkeeping and
// every delete run under the data lock, which serializes them.
struct LoopFdListener {
  int kind;
  std::atomic<int> claim;
  LangModuleApi *api;
  void (*cb)(LangModuleApi *api, void *ctx, int fd, uint32_t events);
  void *ctx;
  int fd;
  uint32_t events;
  LoopFdListener *next;
};

// Per-fd state: the listener list plus the event mask currently registered
// with the loop (the union of the listener interests).
struct LoopFdWatch {
  int fd;
  LoopFdListener *head;
  uint32_t mask;
};

// Guards the fd map and the listener lists. Never held across kernel calls
// (lang::WatchFd/UnwatchFd) or callbacks: an UnwatchFd issued by a plain
// thread waits for an in-flight dispatch to finish, and that dispatch needs
// this lock to snapshot its listeners - holding it across the wait would
// deadlock the loop thread. There is deliberately no second lock: the mask
// advance inside the data lock already serializes same-fd registration
// bookkeeping, and a kernel call that a dispatched callback issues (a
// re-arm inside its own dispatch) must not find any mutex held by a
// canceller that is itself waiting for that dispatch to finish.
static std::mutex g_loopFdDataMutex;
static std::unordered_map<int, LoopFdWatch *> g_loopFdWatches;

// Union of the registered event interests of a watch's listeners.
static uint32_t LoopFdUnionMask(LoopFdWatch *watch) {
  uint32_t mask = 0;
  for (LoopFdListener *l = watch->head; l != nullptr; l = l->next) {
    mask |= l->events;
  }
  return mask;
}

// Unlink a listener from its watch's list. Returns the watch when it still
// exists (the caller re-checks the mask), nullptr when the watch was erased
// because the list emptied. Callers hold g_loopFdDataMutex.
static LoopFdWatch *LoopFdUnlink(LoopFdListener *listener) {
  auto it = g_loopFdWatches.find(listener->fd);
  if (it == g_loopFdWatches.end()) {
    return nullptr;
  }
  LoopFdWatch *watch = it->second;
  LoopFdListener **pp = &watch->head;
  while (*pp != nullptr && *pp != listener) {
    pp = &(*pp)->next;
  }
  if (*pp != nullptr) {
    *pp = listener->next;
  }
  if (watch->head == nullptr) {
    g_loopFdWatches.erase(it);
    return watch;  // caller unregisters the fd and frees the watch
  }
  return watch;
}

// Dispatch callback registered with the loop, one per watched fd. Phase 1
// snapshots the listeners under the data lock with a claim each; phase 2
// invokes them outside every lock (a listener callback may Close handles on
// this fd, including the one being dispatched); phase 3 releases the claims
// and deletes listeners whose last reference went away. The loop's dispatch
// machinery guards the invocation itself.
static void LoopFdDispatch(void *wctx, int fd, uint32_t events) {
  auto *watch = static_cast<LoopFdWatch *>(wctx);
  std::vector<LoopFdListener *> snapshot;
  {
    std::lock_guard<std::mutex> lock(g_loopFdDataMutex);
    for (LoopFdListener *l = watch->head; l != nullptr; l = l->next) {
      l->claim.fetch_add(1);
      snapshot.push_back(l);
    }
  }
  for (LoopFdListener *l : snapshot) {
    // Scope wrap: see LoopPostedAdapter (the loop thread has no native
    // boundary of its own).
    LangSlotScopeGuard lsg;
    l->cb(l->api, l->ctx, fd, ToModuleEvents(events));
    CleanupUnconsumedArgs(nullptr, 0);
  }
  {
    std::lock_guard<std::mutex> lock(g_loopFdDataMutex);
    for (LoopFdListener *l : snapshot) {
      if (l->claim.fetch_sub(1) == 1) {
        delete l;
      }
    }
  }
}

static void *ApiLoopOpenTimer(LangModuleApi *api, const LangLoopTimerOpts *opts) {
  if (opts == nullptr || opts->structSize < sizeof(LangLoopTimerOpts) || opts->cb == nullptr) {
    return nullptr;
  }
  auto *h = new LoopTimerHandle();
  h->kind = kLoopHandleTimer;
  h->api = api;
  h->cb = opts->cb;
  h->ctx = opts->ctx;
  h->inner = lang::AddTimer(lang::GetDefaultEventLoop(), opts->delayMs, LoopTimerAdapter, h);
  if (h->inner == nullptr) {
    delete h;
    return nullptr;
  }
  return h;
}

static void *ApiLoopOpenActivity(LangModuleApi *) {
  LangEventLoopAddActivitySource();
  auto *h = new LoopActivityHandle();
  h->kind = kLoopHandleActivity;
  return h;
}

static void *ApiLoopWatchFd(LangModuleApi *api, const LangLoopFdOpts *opts) {
  auto *loop = lang::GetDefaultEventLoop();
  if (opts == nullptr || opts->structSize < sizeof(LangLoopFdOpts) || opts->cb == nullptr || opts->fd < 0 ||
      (opts->events & (LANG_LOOP_READ | LANG_LOOP_WRITE)) == 0) {
    return nullptr;
  }
  auto *fo = opts;
  auto *listener = new LoopFdListener();
  listener->kind = kLoopHandleFd;
  listener->claim.store(1);
  listener->api = api;
  listener->cb = fo->cb;
  listener->ctx = fo->ctx;
  listener->fd = fo->fd;
  listener->events = ToLoopEvents(fo->events);
  listener->next = nullptr;
  uint32_t prevMask = 0;
  bool registered = false;
  {
    LoopFdWatch *watch = nullptr;
    {
      std::lock_guard<std::mutex> dataLock(g_loopFdDataMutex);
      auto it = g_loopFdWatches.find(fo->fd);
      if (it != g_loopFdWatches.end()) {
        watch = it->second;
      } else {
        watch = new LoopFdWatch();
        watch->fd = fo->fd;
        watch->head = nullptr;
        watch->mask = 0;
        g_loopFdWatches.emplace(fo->fd, watch);
      }
      listener->next = watch->head;
      watch->head = listener;
      prevMask = watch->mask;
      watch->mask = prevMask | listener->events;
    }
    // Kernel registration runs outside the data lock (see the data-lock
    // comment). The watch->mask was already advanced so a concurrent Open
    // sees the union; it is reverted below when the registration is
    // refused. A re-registration of a watched fd rebinds it (the kernel
    // path swaps the event set and restores the previous one itself when
    // the swap is refused).
    if (prevMask == 0 || watch->mask != prevMask) {
      registered = lang::WatchFd(loop, fo->fd, watch->mask, LoopFdDispatch, watch) == 0;
    } else {
      registered = true;
    }
    {
      std::lock_guard<std::mutex> dataLock(g_loopFdDataMutex);
      if (registered) {
        // watch->mask already holds the union.
      } else if (prevMask == 0) {
        // First registration refused: the fd rejects watches outright.
        // Nothing to restore; drop the watch (the listener sits at the
        // head, the list was empty before).
        watch->mask = 0;
        watch->head = listener->next;
        if (watch->head == nullptr) {
          g_loopFdWatches.erase(fo->fd);
          delete watch;
          watch = nullptr;
        }
      } else {
        // Rebind refused: the kernel restored the previous registration,
        // so only the mask field and the new listener are reverted.
        watch->mask = prevMask;
        watch->head = listener->next;
      }
      if (!registered && listener->claim.fetch_sub(1) == 1) {
        delete listener;
        listener = nullptr;
      }
    }
  }
  return registered ? static_cast<void *>(listener) : nullptr;
}

static void ApiLoopCloseFd(LoopFdListener *listener) {
  if (listener == nullptr) {
    return;
  }
  // No lock is held across the kernel calls below: a dispatched callback
  // may be closing another handle on this thread's behalf while a canceller
  // elsewhere waits for this very dispatch, and holding a mutex across the
  // wait would deadlock the two.
  LoopFdWatch *doomed = nullptr;
  LoopFdWatch *shrunk = nullptr;
  {
    std::lock_guard<std::mutex> dataLock(g_loopFdDataMutex);
    LoopFdWatch *watch = LoopFdUnlink(listener);
    if (watch != nullptr && watch->head == nullptr) {
      doomed = watch;
    } else if (watch != nullptr) {
      shrunk = watch;
    }
    if (listener->claim.fetch_sub(1) == 1) {
      delete listener;
    }
  }
  if (doomed != nullptr) {
    // The listener list emptied: unregister the fd. UnwatchFd waits for an
    // in-flight dispatch on a plain thread and returns immediately for a
    // dispatch on the calling thread (the cancel-own-watch pattern); either
    // way the dispatch no longer touches the watch, so freeing it here is
    // safe.
    lang::UnwatchFd(lang::GetDefaultEventLoop(), doomed->fd);
    delete doomed;
  } else if (shrunk != nullptr) {
    // Shrink the registration to the union of the remaining listeners. A
    // re-registration rebinds the watched fd; the kernel path restores the
    // previous event set itself when the rebind is refused.
    uint32_t want = 0;
    {
      std::lock_guard<std::mutex> dataLock(g_loopFdDataMutex);
      want = LoopFdUnionMask(shrunk);
    }
    if (want != shrunk->mask) {
      if (lang::WatchFd(lang::GetDefaultEventLoop(), shrunk->fd, want, LoopFdDispatch, shrunk) == 0) {
        std::lock_guard<std::mutex> dataLock(g_loopFdDataMutex);
        shrunk->mask = want;
      }
    }
  }
}

static void ApiLoopClose(LangModuleApi *, void *handle) {
  if (handle == nullptr) {
    return;
  }
  int kind = *static_cast<int *>(handle);
  if (kind == kLoopHandleTimer) {
    auto *h = static_cast<LoopTimerHandle *>(handle);
    // DelTimer waits out an in-flight fire issued by another thread; called
    // from inside the fire itself it returns immediately, and the adapter
    // touches nothing after the user callback, so freeing here is safe.
    lang::DelTimer(lang::GetDefaultEventLoop(), h->inner);
    delete h;
  } else if (kind == kLoopHandleFd) {
    ApiLoopCloseFd(static_cast<LoopFdListener *>(handle));
  } else if (kind == kLoopHandleActivity) {
    LangEventLoopRemoveActivitySource();
    delete static_cast<LoopActivityHandle *>(handle);
  }
}

static void ApiLoopPost(LangModuleApi *api, void (*cb)(LangModuleApi *api, void *ctx), void *ctx) {
  auto *w = new LoopPostedWrap();
  w->api = api;
  w->cb = cb;
  w->ctx = ctx;
  lang::PostCallback(lang::GetDefaultEventLoop(), LoopPostedAdapter, w);
}

static void ApiLoopRunOnce(LangModuleApi *) { ::LangEventLoopProcessPosts(lang::GetDefaultEventLoop()); }

static void ApiLoopStop(LangModuleApi *) { lang::StopEventLoop(lang::GetDefaultEventLoop()); }

// ========== Trace Hook API ==========

static void ApiSetTraceHook(LangModuleApi *api, LangSlot func) {
  auto *vm = ApiVm(api);
  Slot vmSlot = ConvertLangSlotToVmSlot(vm, func);
  vm->SetTraceHook(vmSlot);
}

// ========== Debug Module API ==========

static void ApiSetBreakPoint(LangModuleApi *api, const char *filename, int lineno) {
  auto *vm = ApiVm(api);
  vm->SetBreakPoint(filename, lineno);
}

static void ApiClearBreakPoint(LangModuleApi *api, const char *filename, int lineno) {
  auto *vm = ApiVm(api);
  vm->ClearBreakPoint(filename, lineno);
}

static void ApiClearAllBreakPoints(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  vm->ClearAllBreakPoints();
}

static int ApiGetBreakPointCount(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  return vm->GetBreakPointCount();
}

static LangSlot ApiGetBreakPointAt(LangModuleApi *api, int index) {
  auto *vm = ApiVm(api);
  Slot bpSlot = vm->GetBreakPointAt(index);
  return ConvertVmSlotToLangSlot(vm, bpSlot);
}

static int ApiGetFrameDepth(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  return static_cast<int>(vm->GetFrameDepth());
}

static int ApiGetPausedFrameDepth(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  return vm->GetPausedFrameDepth();
}

static LangSlot ApiGetFrameInfo(LangModuleApi *api, int depth) {
  auto *vm = ApiVm(api);
  Slot info = vm->GetFrameInfo(depth);
  return ConvertVmSlotToLangSlot(vm, info);
}

static LangSlot ApiEvalInFrame(LangModuleApi *api, int depth, const char *expr) {
  auto *vm = ApiVm(api);
  Slot result = vm->EvalInFrame(depth, expr);
  return ConvertVmSlotToLangSlot(vm, result);
}

static void ApiSetDebugStepMode(LangModuleApi *api, int mode) {
  auto *vm = ApiVm(api);
  vm->SetDebugStepMode(mode);
}

static void ApiSetDebugCallback(LangModuleApi *api, LangSlot func) {
  auto *vm = ApiVm(api);
  Slot vmSlot = ConvertLangSlotToVmSlot(vm, func);
  vm->SetDebugCallback(vmSlot);
}

static LangSlot ApiGetDebugCallback(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  Slot result = vm->GetDebugCallback();
  return ConvertVmSlotToLangSlot(vm, result);
}

static LangSlot ApiGetScriptArgv(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  LangSlot list = ApiNewContainer(api, LANG_CONTAINER_LIST);
  const std::string scriptFile = vm->GetScriptFilename();
  ApiSet(api, list, ApiMakeVoid(api), ApiMakeString(api, scriptFile.data(), scriptFile.size()), LANG_SET_APPEND);
  for (const auto &arg : vm->GetScriptOpts()) {
    ApiSet(api, list, ApiMakeVoid(api), ApiMakeString(api, arg.data(), arg.size()), LANG_SET_APPEND);
  }
  return list;
}

static LangSlot ApiGetScriptOpts(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  LangSlot dict = ApiNewContainer(api, LANG_CONTAINER_DICT);
  const auto &opts = vm->GetScriptOpts();
  for (size_t i = 0; i < opts.size(); ++i) {
    if (opts[i].size() >= 3 && opts[i][0] == '-' && opts[i][1] == '-') {
      if (opts[i] == "--") {
        continue;
      }
      std::string key;
      std::string value;
      size_t eqPos = opts[i].find('=');
      if (eqPos != std::string::npos) {
        key = opts[i].substr(2, eqPos - 2);
        value = opts[i].substr(eqPos + 1);
        ApiSet(api, dict, ApiMakeString(api, key.data(), key.size()), ApiMakeString(api, value.data(), value.size()),
               LANG_SET_PUT);
      } else {
        key = opts[i].substr(2);
        if (i + 1 < opts.size() && (opts[i + 1].empty() || opts[i + 1][0] != '-')) {
          value = opts[i + 1];
          ++i;
          ApiSet(api, dict, ApiMakeString(api, key.data(), key.size()), ApiMakeString(api, value.data(), value.size()),
                 LANG_SET_PUT);
        } else {
          ApiSet(api, dict, ApiMakeString(api, key.data(), key.size()), ApiMakeBool(api, 1), LANG_SET_PUT);
        }
      }
    }
  }
  return dict;
}

// ========== Built-in gc module (VM-internal, no shared library) ==========
//
// The memory-governance facade: the namespace is constructed by
// EnsureNativeModuleLoaded's built-in branch and these functions bind through
// the standard native-call machinery, so every call flows through
// CallNative's GcGuard and call-scope slot discipline exactly like a
// dlopen'd module's. collect() registers the explicit round on the barrier
// path (RequestExplicitCollect - registering inside the call's GcGuard is
// legal: the guard holder never reaches a safepoint until the call returns,
// so the quorum cannot form mid-call) and the loop-top safepoint hook forces
// the caller's arrival right after the call.

// The [GCSTATS]-named type buckets. Order matters: the "other" bucket is
// everything outside this list, matching EmitStatsTrace's classification.
struct GcTypeBucket {
  const char *name;
  GcType type;
};
static const GcTypeBucket kGcTypeBuckets[] = {
  {"object", GcType_Object},       {"list", GcType_List},
  {"dict", GcType_Dict},           {"set", GcType_Set},
  {"string", GcType_String},       {"bytes", GcType_Bytes},
  {"heapFrame", GcType_HeapFrame}, {"exceptionInfo", GcType_ExceptionInfo},
  {"iterator", GcType_Iterator},
};
static constexpr size_t kGcTypeBucketCount = sizeof(kGcTypeBuckets) / sizeof(kGcTypeBuckets[0]);

static GcTypeBucket GcBucketOf(const std::string &name) {
  for (size_t i = 0; i < kGcTypeBucketCount; ++i) {
    if (name == kGcTypeBuckets[i].name) {
      return kGcTypeBuckets[i];
    }
  }
  return GcTypeBucket{"", GcType_Count};
}

static GcRoundKind GcCollectModeArg(const LangSlot *args, int argc) {
  // Default mode "cycle": the break-a-cycle tool is the common case (the
  // full mark-sweep is the forensic oracle).
  if (argc == 0) {
    return GcRoundKind::kCycle;
  }
  if (args[0].type != LANG_SLOT_STRING || args[0].value.strVal == nullptr) {
    return GcRoundKind::kDiag;  // invalid - caller turns it into a TypeError
  }
  const std::string mode(args[0].value.strVal);
  if (mode == "cycle") {
    return GcRoundKind::kCycle;
  }
  if (mode == "full") {
    return GcRoundKind::kFull;
  }
  return GcRoundKind::kDiag;  // invalid - caller turns it into a TypeError
}

// Capability runtime API: map the capability name string onto
// the policy checks. Returns false for unknown capability names.
static bool CapabilityKindFromName(const std::string &name, CapabilityKind &out) {
  if (name == "fs.read") {
    out = CapabilityKind::FsRead;
  } else if (name == "fs.write") {
    out = CapabilityKind::FsWrite;
  } else if (name == "net.connect") {
    out = CapabilityKind::NetConnect;
  } else if (name == "net.listen") {
    out = CapabilityKind::NetListen;
  } else if (name == "env.read") {
    out = CapabilityKind::EnvRead;
  } else if (name == "env.write") {
    out = CapabilityKind::EnvWrite;
  } else if (name == "run.spawn") {
    out = CapabilityKind::Spawn;
  } else if (name == "native.load") {
    out = CapabilityKind::NativeLoad;
  } else if (name == "eval") {
    out = CapabilityKind::Eval;
  } else if (name == "signal") {
    out = CapabilityKind::Signal;
  } else if (name == "exit.handler") {
    out = CapabilityKind::ExitHandler;
  } else if (name == "terminal") {
    out = CapabilityKind::Terminal;
  } else if (name == "gc.collect") {
    out = CapabilityKind::GcCollect;
  } else {
    return false;
  }
  return true;
}

static bool CapabilityCheckGranted(VM *vm, const CapabilityKind kind, const std::string &resource) {
  CapabilityDecision decision = CapabilityDecision::Allow;
  switch (kind) {
    case CapabilityKind::FsRead:
      decision = vm->CheckFsPath(resource, false);
      break;
    case CapabilityKind::FsWrite:
      decision = vm->CheckFsPath(resource, true);
      break;
    case CapabilityKind::NetConnect:
      decision = vm->CheckNetHost(resource, false);
      break;
    case CapabilityKind::NetListen:
      decision = vm->CheckNetHost(resource, true);
      break;
    case CapabilityKind::EnvRead:
      decision = vm->CheckEnvName(resource, false);
      break;
    case CapabilityKind::EnvWrite:
      decision = vm->CheckEnvName(resource, true);
      break;
    case CapabilityKind::NativeLoad:
      decision = vm->CheckNativeModuleLoad(resource);
      break;
    case CapabilityKind::Spawn:
      decision = vm->CheckSpawn(resource);
      break;
    default:
      decision = vm->CheckToggle(kind);
      break;
  }
  return decision != CapabilityDecision::Deny;
}

static bool CapabilityArgsToStrings(LangModuleApi *api, const LangSlot *args, int argc, std::string &cap,
                                    std::string &resource) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "capability functions require (cap: str, resource: str = void)");
    return false;
  }
  cap = std::string(args[0].value.strVal, args[0].strLen);
  if (argc >= 2) {
    if (args[1].type != LANG_SLOT_STRING) {
      RaiseErr(api, "TypeError", "capability resource must be a string");
      return false;
    }
    resource = std::string(args[1].value.strVal, args[1].strLen);
  }
  return true;
}

static LangSlot CapabilityQueryFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  std::string cap;
  std::string resource;
  if (!CapabilityArgsToStrings(api, args, argc, cap, resource)) {
    return api->MakeVoid(api);
  }
  auto *vm = ApiVm(api);
  CapabilityKind kind;
  if (!CapabilityKindFromName(cap, kind)) {
    RaiseErr(api, "ValueError", ("capability.query: unknown capability '" + cap + "'").c_str());
    return api->MakeVoid(api);
  }
  return api->MakeBool(api, CapabilityCheckGranted(vm, kind, resource) ? 1 : 0);
}

static LangSlot CapabilityRequestFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  std::string cap;
  std::string resource;
  if (!CapabilityArgsToStrings(api, args, argc, cap, resource)) {
    return api->MakeVoid(api);
  }
  auto *vm = ApiVm(api);
  CapabilityKind kind;
  if (!CapabilityKindFromName(cap, kind)) {
    RaiseErr(api, "ValueError", ("capability.request: unknown capability '" + cap + "'").c_str());
    return api->MakeVoid(api);
  }
  const CapabilityPolicy policy = vm->SnapshotCapabilityPolicy();
  // Ungated runs grant everything that is not revoked (a revoke narrows
  // them too); gated non-interactive runs have no prompt channel (the
  // permission broker arrives with the host integration), so a request
  // fails closed there.
  if (!policy.enabled || policy.allowAll) {
    return api->MakeBool(api, CapabilityCheckGranted(vm, kind, resource) ? 1 : 0);
  }
  return api->MakeBool(api, 0);
}

static LangSlot CapabilityRevokeFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  std::string cap;
  std::string resource;
  if (!CapabilityArgsToStrings(api, args, argc, cap, resource)) {
    return api->MakeVoid(api);
  }
  auto *vm = ApiVm(api);
  CapabilityKind kind;
  if (!CapabilityKindFromName(cap, kind)) {
    RaiseErr(api, "ValueError", ("capability.revoke: unknown capability '" + cap + "'").c_str());
    return api->MakeVoid(api);
  }
  vm->RevokeCapability(kind, resource);
  vm->EmitEvent("policy_narrowed", std::string("{\"capability\":\"") + JsonEscape(cap) + "\",\"resource\":\"" +
                                     JsonEscape(resource) + "\",\"action\":\"revoke\"}");
  return api->MakeVoid(api);
}

// Runtime quota names for capability.setQuota / capability.quota: aligned
// with the BudgetExceededError kinds and the --max-* startup flags.
static bool RuntimeQuotaFromName(const std::string &name, RuntimeQuota &out) {
  if (name == "output") {
    out = RuntimeQuota::OutputBytes;
  } else if (name == "fs") {
    out = RuntimeQuota::FsWriteBytes;
  } else if (name == "coroutines") {
    out = RuntimeQuota::Coroutines;
  } else if (name == "heap") {
    out = RuntimeQuota::HeapBytes;
  } else {
    return false;
  }
  return true;
}

static LangSlot CapabilitySetQuotaFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  auto *vm = ApiVm(api);
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "capability.setQuota requires (kind: str, ceiling: int)");
    return api->MakeVoid(api);
  }
  const std::string kind = std::string(args[0].value.strVal, args[0].strLen);
  RuntimeQuota quota;
  if (!RuntimeQuotaFromName(kind, quota)) {
    RaiseErr(api, "ValueError",
             ("capability.setQuota: unknown quota '" + kind + "' (valid kinds: output, fs, coroutines, heap)").c_str());
    return api->MakeVoid(api);
  }
  const long long raw = args[1].value.intVal;
  if (raw < 1) {
    RaiseErr(api, "ValueError",
             "capability.setQuota: the ceiling must be >= 1; unlimited is the default, not a value "
             "this call accepts");
    return api->MakeVoid(api);
  }
  if (raw > static_cast<long long>(std::numeric_limits<long>::max())) {
    RaiseErr(api, "ValueError", "capability.setQuota: the ceiling is out of range");
    return api->MakeVoid(api);
  }
  if (!vm->NarrowQuota(quota, static_cast<long>(raw))) {
    RaiseErr(api, "ValueError",
             ("capability.setQuota: the ceiling can only be lowered, never raised or repeated (current " +
              std::to_string(vm->RuntimeQuotaCeiling(quota)) + ", 0 = unlimited)")
               .c_str());
    return api->MakeVoid(api);
  }
  vm->EmitEvent("quota_changed", std::string("{\"kind\":\"") + kind + "\",\"limit\":" +
                                   std::to_string(static_cast<long>(raw)) + ",\"action\":\"narrow\"}");
  return api->MakeVoid(api);
}

static LangSlot CapabilityQuotaFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  auto *vm = ApiVm(api);
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "capability.quota requires (kind: str)");
    return api->MakeVoid(api);
  }
  const std::string kind = std::string(args[0].value.strVal, args[0].strLen);
  RuntimeQuota quota;
  if (!RuntimeQuotaFromName(kind, quota)) {
    RaiseErr(api, "ValueError",
             ("capability.quota: unknown quota '" + kind + "' (valid kinds: output, fs, coroutines, heap)").c_str());
    return api->MakeVoid(api);
  }
  return api->MakeInt(api, vm->RuntimeQuotaCeiling(quota));
}

// ========== Module-side capability gate (CheckCapability/EnforceCapability) ==========

// Protected kill-switch signals: the host's termination/forensics channel.
// Gated runs can never re-arm or wait on them, even with --allow-signal.
static bool IsProtectedSignalName(const char *name) {
  static const char *const kProtected[] = {"SIGTERM", "SIGINT", "SIGQUIT", "SIGUSR1", "SIGUSR2"};
  if (name == nullptr) {
    return false;
  }
  for (const char *p : kProtected) {
    if (strcmp(name, p) == 0) {
      return true;
    }
  }
  return false;
}

// Shared verdict engine: 0 = proceed (audit already logged when the policy
// says audit), 1 = denied, 2 = protected kill-switch resource (signal only).
// Unknown capability names are ungated and proceed on the query side
// (CheckCapability allows allow/deny-list probing); the enforce side
// (EnforceCapability) rejects them with a TypeError before this engine runs.
static int CheckCapabilityVerdict(VM *vm, const char *capability, const char *resource) {
  if (vm == nullptr || capability == nullptr) {
    return 0;
  }
  CapabilityKind kind;
  if (!CapabilityKindFromName(capability, kind)) {
    return 0;
  }
  const std::string res = resource != nullptr ? resource : "";
  // Protected signals short-circuit before any grant: in audit mode the
  // verdict downgrades to the event line like every other denial, otherwise
  // the call is refused even when --allow-signal is granted. Doors-open mode
  // (--no-eval solo) keeps every resource door open, matching CheckToggle's
  // shape: the host opened all the doors but eval, so protected signals are
  // allowed there too.
  if (kind == CapabilityKind::Signal && IsProtectedSignalName(resource)) {
    const CapabilityPolicy policy = vm->SnapshotCapabilityPolicy();
    if (!policy.enabled || policy.allowAll || policy.doorsOpen) {
      return 0;
    }
    vm->EmitEvent("signal_protected", std::string("{\"capability\":\"signal\",\"resource\":\"") + JsonEscape(res) +
                                        "\",\"errorCode\":\"SIGNAL_PROTECTED\"}");
    if (policy.auditMode) {
      vm->AuditCapability(kind, res);
      return 0;
    }
    return 2;
  }
  CapabilityDecision decision;
  switch (kind) {
    case CapabilityKind::FsRead:
      decision = vm->CheckFsPath(res, false);
      break;
    case CapabilityKind::FsWrite:
      decision = vm->CheckFsPath(res, true);
      break;
    case CapabilityKind::NetConnect:
      decision = vm->CheckNetHost(res, false);
      break;
    case CapabilityKind::NetListen:
      decision = vm->CheckNetHost(res, true);
      break;
    case CapabilityKind::EnvRead:
      decision = vm->CheckEnvName(res, false);
      break;
    case CapabilityKind::EnvWrite:
      decision = vm->CheckEnvName(res, true);
      break;
    case CapabilityKind::NativeLoad:
      // The query must agree with the real load decision: the toggle-only
      // check ignores the allow-native whitelist and would report a denial
      // for a module the loader would happily load (the reverse too).
      decision = vm->CheckNativeModuleLoad(res);
      break;
    case CapabilityKind::Spawn:
      decision = vm->CheckSpawn(res);
      break;
    default:
      decision = vm->CheckToggle(kind);
      break;
  }
  if (decision == CapabilityDecision::Allow) {
    if (kind == CapabilityKind::Signal) {
      const int broker = vm->BrokerDecide("signal", res);
      if (broker == 1) {
        return 1;
      }
      if (broker == 2) {
        vm->AuditCapability(kind, res);
        return 0;
      }
    }
    return 0;
  }
  if (decision == CapabilityDecision::Audit) {
    vm->AuditCapability(kind, res);
    return 0;
  }
  return 1;
}

static int ApiCheckCapability(LangModuleApi *api, const char *capability, const char *resource) {
  return CheckCapabilityVerdict(ApiVm(api), capability, resource);
}

static LangStatus ApiEnforceCapability(LangModuleApi *api, const char *capability, const char *resource) {
  auto *vm = ApiVm(api);
  CapabilityKind kind;
  if (capability == nullptr || !CapabilityKindFromName(capability, kind)) {
    // The enforce side must never silently proceed: an unregistered
    // capability name means the module asks for a gate that does not exist
    // (a typo or a stale name), so the intended denial would never fire.
    // Fail loudly instead. The query side (CheckCapability) stays lenient
    // for allow/deny-list probing.
    const std::string name = capability != nullptr ? capability : "(null)";
    RaiseErr(api, "TypeError", ("EnforceCapability: unknown capability name '" + name + "'").c_str());
    return LANG_EXCEPTION_PENDING;
  }
  if (CheckCapabilityVerdict(vm, capability, resource) == 0) {
    return LANG_OK;
  }
  // The denial is raised inside the VM as a typed CapabilityError; it lands
  // in the pending-error slot as the report of this call.
  try {
    vm->EnforceCapability(CapabilityDecision::Deny, kind, resource != nullptr ? resource : "");
  } catch (const Exception &e) {
    StashExceptionAsPending(ModuleApiState::From(api), e);
    return LANG_EXCEPTION_PENDING;
  }
  return LANG_OK;
}

static int64_t ApiGetQuota(LangModuleApi *api, const char *kind) {
  auto *vm = ApiVm(api);
  if (vm == nullptr || kind == nullptr) {
    return 0;
  }
  RuntimeQuota quota;
  if (!RuntimeQuotaFromName(kind, quota)) {
    return 0;
  }
  return vm->RuntimeQuotaCeiling(quota);
}

static LangSlot ApiGetEntryDirectory(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  if (vm == nullptr) {
    return api->MakeString(api, "", 0);
  }
  // Refreshed per call: the import resolver owns the authoritative value
  // (set once at startup), and the fresh MakeString copy is handed to the
  // VM as the return value, so no shared buffer or lifetime is exposed.
  std::string entryDir = vm->EntryDirectory();
  return api->MakeString(api, entryDir.data(), entryDir.size());
}

static LangSlot CapabilityShortenTimeoutFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  auto *vm = ApiVm(api);
  if (argc < 1 || args[0].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "capability.shortenTimeout requires (ms: int)");
    return api->MakeVoid(api);
  }
  const long long raw = args[0].value.intVal;
  if (raw < 1 || raw > static_cast<long long>(std::numeric_limits<long>::max())) {
    RaiseErr(api, "ValueError", "capability.shortenTimeout: ms must be a positive duration");
    return api->MakeVoid(api);
  }
  vm->ShortenRunBudget(static_cast<long>(raw));
  vm->EmitEvent("quota_changed",
                std::string("{\"kind\":\"time\",\"limit\":") + std::to_string(raw) + ",\"action\":\"shorten\"}");
  return api->MakeVoid(api);
}

static LangSlot CapabilitySetSliceBudgetFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  auto *vm = ApiVm(api);
  if (argc < 1 || args[0].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "capability.setSliceBudget requires (ms: int)");
    return api->MakeVoid(api);
  }
  const int ms = static_cast<int>(args[0].value.intVal);
  if (!vm->LowerSliceBudget(ms)) {
    RaiseErr(api, "ValueError",
             ("capability.setSliceBudget: the slice budget can only be lowered, never raised or "
              "repeated (current " +
              std::to_string(vm->SliceBudgetMs()) + " ms, floor 1 ms)")
               .c_str());
    return api->MakeVoid(api);
  }
  vm->EmitEvent("quota_changed",
                std::string("{\"kind\":\"slice\",\"limit\":") + std::to_string(ms) + ",\"action\":\"narrow\"}");
  return api->MakeVoid(api);
}

static LangSlot CapabilitySliceBudgetFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  auto *vm = ApiVm(api);
  return api->MakeInt(api, vm->SliceBudgetMs());
}

static LangSlot GcCollectFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  auto *vm = ApiVm(api);
  const GcRoundKind kind = GcCollectModeArg(args, argc);
  if (kind == GcRoundKind::kDiag) {
    throw TypeError("gc.collect mode must be \"cycle\" or \"full\"", vm->GetCurrentFileName(), vm->GetCurrentLineno(),
                    vm->GetCurrentColStart(), vm->GetCurrentColLen());
  }
  if constexpr (!kGcCollectorsBuilt) {
    throw RuntimeError("gc.collect is unavailable: this build was compiled with ALANG_NO_COLLECTORS",
                       vm->GetCurrentFileName(), vm->GetCurrentLineno(), vm->GetCurrentColStart(),
                       vm->GetCurrentColLen());
  }
  vm->RequestExplicitCollect(kind);
  return api->MakeVoid(api);
}

static LangSlot GcStatsFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  auto &gc = GcCollector::instance();
  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
  uint64_t live = 0;
  uint64_t known = 0;
  for (size_t i = 0; i < kGcTypeBucketCount; ++i) {
    const uint64_t n = gc.LiveCountOfType(kGcTypeBuckets[i].type);
    known += n;
    api->Set(api, dict, MkStr(api, kGcTypeBuckets[i].name), api->MakeInt(api, static_cast<int64_t>(n)), LANG_SET_PUT);
  }
  uint64_t other = 0;
  for (int t = 0; t < GcType_Count; ++t) {
    other += gc.LiveCountOfType(static_cast<GcType>(t));
  }
  other -= known;
  live = known + other;
  api->Set(api, dict, MkStr(api, "other"), api->MakeInt(api, static_cast<int64_t>(other)), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "live"), api->MakeInt(api, static_cast<int64_t>(live)), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "slabPages"), api->MakeInt(api, static_cast<int64_t>(gc.slab().PageCount())),
           LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "mallocLive"),
           api->MakeInt(api, static_cast<int64_t>(gc.slab().MallocAllocBytes() - gc.slab().MallocFreeBytes())),
           LANG_SET_PUT);
  // Bookkeeping counters: intern pool occupancy, the prune's abandoned-newborn
  // running total, and the currently queued deferred data-child releases.
  auto *statsVm = ApiVm(api);
  api->Set(api, dict, MkStr(api, "internPoolSize"),
           api->MakeInt(api, static_cast<int64_t>(statsVm->InternedStringCount())), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "abandonedNewborns"),
           api->MakeInt(api, static_cast<int64_t>(gc.AbandonedNewbornCount())), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "pendingDataReleases"),
           api->MakeInt(api, static_cast<int64_t>(gc.PendingDataReleaseCount())), LANG_SET_PUT);
  switch (GcCollectorMode()) {
    case GcMode::kRc:
      api->Set(api, dict, MkStr(api, "mode"), MkStr(api, "rc"), LANG_SET_PUT);
      break;
    case GcMode::kCycle:
      api->Set(api, dict, MkStr(api, "mode"), MkStr(api, "cycle"), LANG_SET_PUT);
      break;
    case GcMode::kFull:
      api->Set(api, dict, MkStr(api, "mode"), MkStr(api, "full"), LANG_SET_PUT);
      break;
  }
  const GcLastCollect lc = gc.SnapshotLastCollect();
  LangSlot last = api->NewContainer(api, LANG_CONTAINER_DICT);
  api->Set(api, last, MkStr(api, "state"), MkStr(api, GcLastCollect::StateName(lc.state)), LANG_SET_PUT);
  const char *kindName = "drain";
  switch (lc.kind) {
    case GcRoundKind::kCycle:
      kindName = "cycle";
      break;
    case GcRoundKind::kFull:
      kindName = "full";
      break;
    case GcRoundKind::kDiag:
      kindName = "diag";
      break;
    case GcRoundKind::kDrain:
      kindName = "drain";
      break;
  }
  api->Set(api, last, MkStr(api, "kind"), MkStr(api, kindName), LANG_SET_PUT);
  api->Set(api, last, MkStr(api, "rounds"), api->MakeInt(api, lc.rounds), LANG_SET_PUT);
  api->Set(api, last, MkStr(api, "freed"), api->MakeInt(api, static_cast<int64_t>(lc.freed)), LANG_SET_PUT);
  api->Set(api, last, MkStr(api, "durationMs"), api->MakeInt(api, lc.durationMs), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "lastCollect"), last, LANG_SET_PUT);
  return dict;
}

static LangSlot GcLiveCountFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  auto &gc = GcCollector::instance();
  if (argc == 0 || args[0].type == LANG_SLOT_VOID) {
    return api->MakeInt(api, static_cast<int64_t>(gc.LiveObjectCount()));
  }
  if (args[0].type != LANG_SLOT_STRING || args[0].value.strVal == nullptr) {
    auto *vm = ApiVm(api);
    throw TypeError("gc.liveCount class name must be a string", vm->GetCurrentFileName(), vm->GetCurrentLineno(),
                    vm->GetCurrentColStart(), vm->GetCurrentColLen());
  }
  const std::string name(args[0].value.strVal);
  if (name == "live") {
    return api->MakeInt(api, static_cast<int64_t>(gc.LiveObjectCount()));
  }
  const GcTypeBucket bucket = GcBucketOf(name);
  if (bucket.type != GcType_Count) {
    return api->MakeInt(api, static_cast<int64_t>(gc.LiveCountOfType(bucket.type)));
  }
  if (name == "other") {
    uint64_t known = 0;
    for (size_t i = 0; i < kGcTypeBucketCount; ++i) {
      known += gc.LiveCountOfType(kGcTypeBuckets[i].type);
    }
    uint64_t all = 0;
    for (int t = 0; t < GcType_Count; ++t) {
      all += gc.LiveCountOfType(static_cast<GcType>(t));
    }
    return api->MakeInt(api, static_cast<int64_t>(all - known));
  }
  // User-defined class: resolve through the per-class counters (see
  // classCounterId on Object). Unresolved names keep the guiding TypeError.
  auto *clsVm = ApiVm(api);
  uint32_t clsId = 0;
  if (clsVm->ResolveClassCounterId(name, clsId)) {
    return api->MakeInt(api, static_cast<int64_t>(gc.ClassLiveCount(clsId)));
  }
  auto *vm = ApiVm(api);
  throw TypeError("unknown gc.liveCount class name: " + name, vm->GetCurrentFileName(), vm->GetCurrentLineno(),
                  vm->GetCurrentColStart(), vm->GetCurrentColLen());
}

static LangSlot GcModeFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  switch (GcCollectorMode()) {
    case GcMode::kRc:
      return MkStr(api, "rc");
    case GcMode::kCycle:
      return MkStr(api, "cycle");
    case GcMode::kFull:
      return MkStr(api, "full");
  }
  return MkStr(api, "rc");
}

// ---- Diagnostics (audit/findCycles/retainers/snapshot/diff/auditObject) ----
//
// Two-step by construction: the diagnostic op must run at the barrier (the
// root census and the island verdict need every mutator parked), and the
// calling thread is inside a native frame with an active GcGuard - it cannot
// arrive mid-call (a racing collect round would not see its unprotected C++
// locals). So the xxx() calls REGISTER the op and return void; the dispatch
// cadence hook arrives right after the statement (the explicit-collect
// marker) and the round reports into the collector's diag slot; gc.result()
// takes the finished report. The single-flight discipline (RequestDiag
// refuses while a request is pending or a report is unread) keeps concurrent
// issuers honest.

// Type-name helper shared with gc_diag.cc's classification.
static const char *GcDiagTypeName(int type) {
  switch (type) {
    case GcType_Object:
      return "object";
    case GcType_List:
      return "list";
    case GcType_Dict:
      return "dict";
    case GcType_Set:
      return "set";
    case GcType_String:
      return "string";
    case GcType_Bytes:
      return "bytes";
    case GcType_HeapFrame:
      return "heapFrame";
    case GcType_ExceptionInfo:
      return "exceptionInfo";
    case GcType_Iterator:
      return "iterator";
    default:
      return "other";
  }
}

// Builds the report dict from the finished diag result (the buckets render as
// {type, class, count}; islands nest one level deeper).
static LangSlot GcDiagReportToLang(LangModuleApi *api, const GcDiagResult &r) {
  const char *opName = "audit";
  switch (r.op) {
    case GcDiagOp::kNone:
      break;
    case GcDiagOp::kFindCycles:
      opName = "findCycles";
      break;
    case GcDiagOp::kRetainers:
      opName = "retainers";
      break;
    case GcDiagOp::kSnapshot:
      opName = "snapshot";
      break;
    case GcDiagOp::kDiff:
      opName = "diff";
      break;
    case GcDiagOp::kAuditObject:
      opName = "auditObject";
      break;
    case GcDiagOp::kRcAudit:
      opName = "rcAudit";
      break;
    case GcDiagOp::kAudit:
      opName = "audit";
      break;
  }
  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
  api->Set(api, dict, MkStr(api, "op"), MkStr(api, opName), LANG_SET_PUT);
  if (!r.ok) {
    api->Set(api, dict, MkStr(api, "error"), api->MakeString(api, r.error.data(), r.error.size()), LANG_SET_PUT);
    return dict;
  }
  if (r.op == GcDiagOp::kRetainers || r.op == GcDiagOp::kAuditObject) {
    api->Set(api, dict, MkStr(api, "refcount"), api->MakeInt(api, static_cast<int64_t>(r.refcount)), LANG_SET_PUT);
    api->Set(api, dict, MkStr(api, "expectedIn"), api->MakeInt(api, r.expectedIn), LANG_SET_PUT);
    LangSlot holders = api->NewContainer(api, LANG_CONTAINER_LIST);
    for (const auto &hd : r.holders) {
      LangSlot d = api->NewContainer(api, LANG_CONTAINER_DICT);
      api->Set(api, d, api->MakeString(api, hd.kind.data(), hd.kind.size()),
               api->MakeString(api, hd.detail.data(), hd.detail.size()), LANG_SET_PUT);
      api->Set(api, holders, api->MakeVoid(api), d, LANG_SET_APPEND);
    }
    api->Set(api, dict, MkStr(api, "holders"), holders, LANG_SET_PUT);
    return dict;
  }
  if (r.op == GcDiagOp::kFindCycles) {
    api->Set(api, dict, MkStr(api, "islandCount"), api->MakeInt(api, static_cast<int64_t>(r.islandCount)),
             LANG_SET_PUT);
    LangSlot islands = api->NewContainer(api, LANG_CONTAINER_LIST);
    for (const auto &is : r.islands) {
      LangSlot d = api->NewContainer(api, LANG_CONTAINER_DICT);
      api->Set(api, d, MkStr(api, "members"), api->MakeInt(api, static_cast<int64_t>(is.members)), LANG_SET_PUT);
      LangSlot buckets = api->NewContainer(api, LANG_CONTAINER_DICT);
      for (const auto &tc : is.byType) {
        const std::string key = std::string(GcDiagTypeName(tc.type)) + (tc.className.empty() ? "" : ":" + tc.className);
        api->Set(api, buckets, api->MakeString(api, key.data(), key.size()),
                 api->MakeInt(api, static_cast<int64_t>(tc.count)), LANG_SET_PUT);
      }
      api->Set(api, d, MkStr(api, "byType"), buckets, LANG_SET_PUT);
      api->Set(api, islands, api->MakeVoid(api), d, LANG_SET_APPEND);
    }
    api->Set(api, dict, MkStr(api, "islands"), islands, LANG_SET_PUT);
    return dict;
  }
  if (r.op == GcDiagOp::kRcAudit) {
    api->Set(api, dict, MkStr(api, "audited"), api->MakeInt(api, static_cast<int64_t>(r.rcAudited)), LANG_SET_PUT);
    api->Set(api, dict, MkStr(api, "unaccounted"), api->MakeInt(api, static_cast<int64_t>(r.rcUnaccounted)),
             LANG_SET_PUT);
    api->Set(api, dict, MkStr(api, "corrupt"), api->MakeInt(api, static_cast<int64_t>(r.rcCorrupt)), LANG_SET_PUT);
    api->Set(api, dict, MkStr(api, "edges"), api->MakeInt(api, static_cast<int64_t>(r.rcEdges)), LANG_SET_PUT);
    LangSlot buckets = api->NewContainer(api, LANG_CONTAINER_DICT);
    for (const auto &tc : r.histogram) {
      const std::string key = std::string(GcDiagTypeName(tc.type)) + (tc.className.empty() ? "" : ":" + tc.className);
      api->Set(api, buckets, api->MakeString(api, key.data(), key.size()),
               api->MakeInt(api, static_cast<int64_t>(tc.count)), LANG_SET_PUT);
    }
    api->Set(api, dict, MkStr(api, "unaccountedByType"), buckets, LANG_SET_PUT);
    LangSlot corrupt = api->NewContainer(api, LANG_CONTAINER_DICT);
    for (const auto &tc : r.rcCorruptHist) {
      const std::string key = std::string(GcDiagTypeName(tc.type)) + (tc.className.empty() ? "" : ":" + tc.className);
      api->Set(api, corrupt, api->MakeString(api, key.data(), key.size()),
               api->MakeInt(api, static_cast<int64_t>(tc.count)), LANG_SET_PUT);
    }
    api->Set(api, dict, MkStr(api, "corruptByType"), corrupt, LANG_SET_PUT);
    LangSlot samples = api->NewContainer(api, LANG_CONTAINER_LIST);
    for (const auto &s : r.rcUnaccountedSamples) {
      LangSlot d = api->NewContainer(api, LANG_CONTAINER_DICT);
      const std::string typeName = std::string(GcDiagTypeName(s.type)) + (s.className.empty() ? "" : ":" + s.className);
      api->Set(api, d, MkStr(api, "type"), api->MakeString(api, typeName.data(), typeName.size()), LANG_SET_PUT);
      api->Set(api, d, MkStr(api, "rc"), api->MakeInt(api, s.rc), LANG_SET_PUT);
      api->Set(api, d, MkStr(api, "expected"), api->MakeInt(api, s.expected), LANG_SET_PUT);
      api->Set(api, d, MkStr(api, "flags"), api->MakeInt(api, static_cast<int64_t>(s.flags & 0xFFFF)), LANG_SET_PUT);
      LangSlot holders = api->NewContainer(api, LANG_CONTAINER_LIST);
      for (const auto &hd : s.holders) {
        api->Set(api, holders, api->MakeVoid(api), api->MakeString(api, hd.data(), hd.size()), LANG_SET_APPEND);
      }
      api->Set(api, d, MkStr(api, "holders"), holders, LANG_SET_PUT);
      api->Set(api, samples, api->MakeVoid(api), d, LANG_SET_APPEND);
    }
    api->Set(api, dict, MkStr(api, "unaccountedSamples"), samples, LANG_SET_PUT);
    LangSlot corruptSamples = api->NewContainer(api, LANG_CONTAINER_LIST);
    for (const auto &s : r.rcCorruptSamples) {
      LangSlot d = api->NewContainer(api, LANG_CONTAINER_DICT);
      const std::string typeName = std::string(GcDiagTypeName(s.type)) + (s.className.empty() ? "" : ":" + s.className);
      api->Set(api, d, MkStr(api, "type"), api->MakeString(api, typeName.data(), typeName.size()), LANG_SET_PUT);
      api->Set(api, d, MkStr(api, "rc"), api->MakeInt(api, s.rc), LANG_SET_PUT);
      api->Set(api, d, MkStr(api, "expected"), api->MakeInt(api, s.expected), LANG_SET_PUT);
      LangSlot holders = api->NewContainer(api, LANG_CONTAINER_LIST);
      for (const auto &hd : s.holders) {
        api->Set(api, holders, api->MakeVoid(api), api->MakeString(api, hd.data(), hd.size()), LANG_SET_APPEND);
      }
      api->Set(api, d, MkStr(api, "holders"), holders, LANG_SET_PUT);
      api->Set(api, corruptSamples, api->MakeVoid(api), d, LANG_SET_APPEND);
    }
    api->Set(api, dict, MkStr(api, "corruptSamples"), corruptSamples, LANG_SET_PUT);
    return dict;
  }
  // audit / snapshot / diff: a histogram dict keyed by type[:class], plus the
  // audited/reachable total (and the snapshot id for snapshot).
  LangSlot buckets = api->NewContainer(api, LANG_CONTAINER_DICT);
  for (const auto &tc : r.histogram) {
    const std::string key = std::string(GcDiagTypeName(tc.type)) + (tc.className.empty() ? "" : ":" + tc.className);
    api->Set(api, buckets, api->MakeString(api, key.data(), key.size()),
             api->MakeInt(api, static_cast<int64_t>(tc.count)), LANG_SET_PUT);
  }
  api->Set(api, dict, MkStr(api, "total"), api->MakeInt(api, static_cast<int64_t>(r.unreachable)), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "byType"), buckets, LANG_SET_PUT);
  if (r.op == GcDiagOp::kSnapshot) {
    api->Set(api, dict, MkStr(api, "id"), api->MakeInt(api, static_cast<int64_t>(r.snapshotId)), LANG_SET_PUT);
  }
  return dict;
}

// Takes the finished diagnostic report; refuses when nothing is pending.
static LangSlot GcResultFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  auto *vm = ApiVm(api);
  GcDiagResult r = GcCollector::instance().TakeDiagResult();
  if (!r.ok) {
    if (!r.error.empty()) {
      // The round ran and failed (unknown snapshot id, collector-less
      // findCycles): the report slot is consumed - surface the error.
      throw RuntimeError(r.error, vm->GetCurrentFileName(), vm->GetCurrentLineno(), vm->GetCurrentColStart(),
                         vm->GetCurrentColLen());
    }
    // The round has not run yet (the cadence window is still a few
    // instructions ahead): void - the caller re-issues gc.result().
    return api->MakeVoid(api);
  }
  return GcDiagReportToLang(api, r);
}
// Issues one diagnostic op: registers it on the collector, triggers the
// barrier round and returns void. The round runs at the issuing thread's
// next dispatch cadence window (the explicit-collect arrival marker), which
// is within the following few statements; gc.result() then delivers the
// report dict. The two-step shape is forced by the barrier physics: the
// calling thread is inside a native frame with an active GcGuard, so it
// cannot arrive mid-call (MnEnterSafepointIfRequested defers under the
// guard), and a synchronous in-call round would need an arrival.
static LangSlot GcDiagIssue(LangModuleApi *api, GcDiagOp op, GcHeader *target, uint64_t arg) {
  auto *vm = ApiVm(api);
  std::string err;
  if (!GcCollector::instance().RequestDiag(op, target, arg, &err)) {
    throw RuntimeError(err, vm->GetCurrentFileName(), vm->GetCurrentLineno(), vm->GetCurrentColStart(),
                       vm->GetCurrentColLen());
  }
  vm->RequestDiagRound();
  return api->MakeVoid(api);
}

// The argument object for retainers/auditObject: an object-typed slot, its
// header pinned by the call-scope handout (the diag round reads it there).
static GcHeader *GcDiagTargetArg(LangModuleApi *api, const LangSlot *args, int argc) {
  auto *vm = ApiVm(api);
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT || args[0].value.ptrVal == nullptr) {
    throw TypeError("gc diagnostics need an object argument", vm->GetCurrentFileName(), vm->GetCurrentLineno(),
                    vm->GetCurrentColStart(), vm->GetCurrentColLen());
  }
  return &static_cast<Object *>(args[0].value.ptrVal)->header;
}

static LangSlot GcAuditFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  return GcDiagIssue(api, GcDiagOp::kAudit, nullptr, 0);
}

static LangSlot GcFindCyclesFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  return GcDiagIssue(api, GcDiagOp::kFindCycles, nullptr, 0);
}

static LangSlot GcRetainersFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // args: [target, depth?] - depth is accepted and reserved for transitive
  // chains; v1 reports direct holders (one level).
  GcHeader *target = GcDiagTargetArg(api, args, argc);
  return GcDiagIssue(api, GcDiagOp::kRetainers, target, 1);
}

static LangSlot GcSnapshotFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  return GcDiagIssue(api, GcDiagOp::kSnapshot, nullptr, 0);
}

static LangSlot GcDiffFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  auto *vm = ApiVm(api);
  if (argc < 1 || args[0].type != LANG_SLOT_INT) {
    throw TypeError("gc.diff needs a snapshot id (from gc.snapshot)", vm->GetCurrentFileName(), vm->GetCurrentLineno(),
                    vm->GetCurrentColStart(), vm->GetCurrentColLen());
  }
  return GcDiagIssue(api, GcDiagOp::kDiff, nullptr, static_cast<uint64_t>(args[0].value.intVal));
}

static LangSlot GcAuditObjectFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  GcHeader *target = GcDiagTargetArg(api, args, argc);
  return GcDiagIssue(api, GcDiagOp::kAuditObject, target, 0);
}

static LangSlot GcRcAuditFn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  return GcDiagIssue(api, GcDiagOp::kRcAudit, nullptr, 0);
}

static const LangFunctionReg kGcModuleFunctions[] = {
  LANG_FUNC("collect", GcCollectFn, nullptr, 1, nullptr),
  LANG_FUNC("stats", GcStatsFn, nullptr, 0, nullptr),
  LANG_FUNC("liveCount", GcLiveCountFn, nullptr, 1, nullptr),
  LANG_FUNC("mode", GcModeFn, nullptr, 0, nullptr),
  LANG_FUNC("audit", GcAuditFn, nullptr, 0, nullptr),
  LANG_FUNC("findCycles", GcFindCyclesFn, nullptr, 0, nullptr),
  LANG_FUNC("retainers", GcRetainersFn, nullptr, 2, nullptr),
  LANG_FUNC("snapshot", GcSnapshotFn, nullptr, 0, nullptr),
  LANG_FUNC("diff", GcDiffFn, nullptr, 1, nullptr),
  LANG_FUNC("auditObject", GcAuditObjectFn, nullptr, 1, nullptr),
  LANG_FUNC("rcAudit", GcRcAuditFn, nullptr, 0, nullptr),
  LANG_FUNC("result", GcResultFn, nullptr, 0, nullptr),
  LANG_FUNC_END,
};

// Capability runtime API: query reports the current policy verdict, request
// reports what a host prompt would grant (false in non-interactive gated
// runs), revoke irreversibly narrows the policy, and the quota/budget setters
// lower ceilings only (narrow-only runtime governance; widening throws).
static const LangFunctionReg kCapabilityModuleFunctions[] = {
  LANG_FUNC("query", CapabilityQueryFn, nullptr, -1, nullptr),
  LANG_FUNC("request", CapabilityRequestFn, nullptr, -1, nullptr),
  LANG_FUNC("revoke", CapabilityRevokeFn, nullptr, -1, nullptr),
  LANG_FUNC("setQuota", CapabilitySetQuotaFn, nullptr, 2, nullptr),
  LANG_FUNC("quota", CapabilityQuotaFn, nullptr, 1, nullptr),
  LANG_FUNC("shortenTimeout", CapabilityShortenTimeoutFn, nullptr, 1, nullptr),
  LANG_FUNC("setSliceBudget", CapabilitySetSliceBudgetFn, nullptr, 1, nullptr),
  LANG_FUNC("sliceBudget", CapabilitySliceBudgetFn, nullptr, 0, nullptr),
  LANG_FUNC_END,
};

// Registers the function table of a VM-bound module; a rejected table is a
// build defect, so it is reported and nothing else runs.
static void RegisterBuiltinFunctions(LangModuleApi *api, const LangFunctionReg *regs, const char *moduleName) {
  if (LANG_REGISTER_FUNCTIONS(api, regs)) {
    LOG_E << "the function table of the built-in module " << moduleName << " was rejected";
  }
}

void InitBuiltinNativeModule(const std::string &moduleName, LangModuleApi *api) {
  if (moduleName == "gc") {
    RegisterBuiltinFunctions(api, kGcModuleFunctions, "gc");
    return;
  }
  if (moduleName == "capability") {
    RegisterBuiltinFunctions(api, kCapabilityModuleFunctions, "capability");
    return;
  }
  // Unreachable through EnsureNativeModuleLoaded (the builtin-name check
  // gates it); kept as the classification single point of truth.
  auto *vm = ApiVm(api);
  throw RuntimeError("unknown built-in native module '" + moduleName + "'", vm->GetCurrentFileName(),
                     vm->GetCurrentLineno(), vm->GetCurrentColStart(), vm->GetCurrentColLen());
}

// ========== Domain tables and call-context accessors ==========

// The domain tables are shared by every api struct of the process: they hold
// function pointers only, and the entries read per-call state through the
// api pointer they are given.
static LangSlot ApiGetLoadedModules(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  if (vm != nullptr) {
    // ALang source modules
    for (const auto &kv : vm->GetModuleRegistry()) {
      api->Set(api, list, api->MakeVoid(api), api->MakeString(api, kv.first.data(), kv.first.size()), LANG_SET_APPEND);
    }
    // Native .so modules
    for (const auto &kv : vm->GetNativeModuleCache()) {
      api->Set(api, list, api->MakeVoid(api), api->MakeString(api, kv.first.data(), kv.first.size()), LANG_SET_APPEND);
    }
  }
  return list;
}

// Coroutine id for log correlation (0 outside a coroutine). Reads the same
// thread_local the native logger stamps into Full-format lines.
static uint64_t ApiGetCoroutineId(LangModuleApi *api) {
  (void)api;
  return lang::log::GetCoroutineId();
}

// Per-process-stable thread id (same hash the native logger stamps into
// Full-format lines: the 32-bit truncation keeps every value a positive
// int64, while the full 64-bit hash reads as a negative int on platforms
// whose hash sets the top bit).
static uint64_t ApiGetThreadId(LangModuleApi *api) {
  (void)api;
  return static_cast<uint32_t>(std::hash<std::thread::id>{}(std::this_thread::get_id()));
}

// Native wait-point protocol: the thunks resolve the calling thread's VM
// through its executor binding (not the api's VM) - a work-queue thread or
// unbound embedder thread must no-op even when holding an api captured from
// another thread.
static void ApiBeginNativeWait(LangModuleApi *) { ExecutorNativeWaitBegin(); }
static void ApiEndNativeWait(LangModuleApi *) { ExecutorNativeWaitEnd(); }

static void *ApiCoroFrame(LangModuleApi *api) { return ModuleApiState::From(api)->heapFrame; }

static void *ApiCoroResumeContext(LangModuleApi *api) { return ModuleApiState::From(api)->resumeContext; }

static void ApiSetResumeContext(LangModuleApi *api, void *ioContext) {
  ModuleApiState::From(api)->resumeContext = ioContext;
}

// The receiver and the module namespace are handed out as object slots that
// borrow the objects: both live as long as the call they belong to.
static LangSlot ApiReceiver(LangModuleApi *api) {
  void *receiver = ModuleApiState::From(api)->receiver;
  return receiver != nullptr ? LangSlotObject(receiver) : api->MakeVoid(api);
}

static LangSlot ApiModule(LangModuleApi *api) { return LangSlotObject(ModuleApiState::From(api)->moduleNamespace); }

static const LangCoroApi kCoroApi = {
  sizeof(LangCoroApi), ApiCoroFrame, ApiCoroResumeContext, ApiSetResumeContext, ApiPark, ApiWake, ApiCancelWake,
};

static const LangDebugApi kDebugApi = {
  sizeof(LangDebugApi),  ApiSetTraceHook,     ApiSetBreakPoint,    ApiClearBreakPoint,     ApiClearAllBreakPoints,
  ApiGetBreakPointCount, ApiGetBreakPointAt,  ApiGetFrameDepth,    ApiGetPausedFrameDepth, ApiGetFrameInfo,
  ApiEvalInFrame,        ApiSetDebugStepMode, ApiSetDebugCallback, ApiGetDebugCallback,
};

static int64_t ApiWallNowNs(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  return vm != nullptr ? vm->WallNowNs() : 0;
}

static int64_t ApiMonotonicNowNs(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  return vm != nullptr ? vm->MonotonicNowNs() : 0;
}

static int ApiIsVirtualClock(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  return vm != nullptr && vm->VirtualClockEnabled() ? 1 : 0;
}

static uint64_t ApiNextRandomU64(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  return vm != nullptr ? vm->NextRandomU64() : 0;
}

static void ApiSeedRandom(LangModuleApi *api, uint64_t seed) {
  auto *vm = ApiVm(api);
  if (vm != nullptr) {
    vm->SetRandomSeed(seed);
  }
}

static const char *ApiGetTempRoot(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  return vm != nullptr ? vm->TempRootCStr() : "";
}

static const char *ApiGetCacheRoot(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  return vm != nullptr ? vm->CacheRootCStr() : "";
}

static void ApiEmitEvent(LangModuleApi *api, const char *type, const char *detailsJson) {
  auto *vm = ApiVm(api);
  if (vm != nullptr && type != nullptr) {
    vm->EmitEvent(type, detailsJson != nullptr ? detailsJson : "null");
  }
}

static int ApiFaultCheck(LangModuleApi *api, const char *operation, const char *target) {
  auto *vm = ApiVm(api);
  if (vm == nullptr || operation == nullptr) {
    return 0;
  }
  return vm->FaultCheck(operation, target != nullptr ? target : "");
}

static void ApiWaitVirtualMs(LangModuleApi *api, uint64_t delayMs) {
  auto *vm = ApiVm(api);
  if (vm != nullptr && vm->VirtualClockEnabled()) {
    vm->WaitVirtualTime(vm->MonotonicNowNs() + static_cast<int64_t>(delayMs) * 1000000LL);
  }
}

static void ApiRegisterManagedProcess(LangModuleApi *api, long pid, long pgid) {
  auto *vm = ApiVm(api);
  if (vm != nullptr) {
    vm->RegisterManagedProcess(pid, pgid);
  }
}

static void ApiUnregisterManagedProcess(LangModuleApi *api, long pid) {
  auto *vm = ApiVm(api);
  if (vm != nullptr) {
    vm->UnregisterManagedProcess(pid);
  }
}

static int ApiIsManagedProcess(LangModuleApi *api, long pid) {
  auto *vm = ApiVm(api);
  return vm != nullptr && vm->IsManagedProcess(pid) ? 1 : 0;
}

static int ApiMayInheritEnv(LangModuleApi *api, const char *name) {
  auto *vm = ApiVm(api);
  if (vm == nullptr || name == nullptr) {
    return 1;
  }
  return vm->MayInheritEnv(name) ? 1 : 0;
}

static int ApiIsGovernedRun(LangModuleApi *api) {
  auto *vm = ApiVm(api);
  if (vm == nullptr) {
    return 0;
  }
  const CapabilityPolicy policy = vm->SnapshotCapabilityPolicy();
  return policy.enabled && !policy.allowAll && !policy.doorsOpen ? 1 : 0;
}

static void ApiOnShutdown(LangModuleApi *api, void (*cb)(LangModuleApi *api, void *ctx), void *ctx) {
  auto *vm = ApiVm(api);
  if (vm != nullptr) {
    vm->AddShutdownCallback(api, cb, ctx);
  }
}

// Class code index of a LANG_SLOT_CLASS slot (see BindMethod), or SIZE_MAX
// when the slot is not an ALang class this VM compiled.
static size_t ClassCodeIndex(LangSlot cls) {
  if (cls.type != LANG_SLOT_CLASS) {
    return SIZE_MAX;
  }
  auto *ref = static_cast<LangFuncRef *>(LangSlotPtr(&cls));
  if (ref == nullptr || ref->callable == nullptr) {
    return SIZE_MAX;
  }
  return static_cast<size_t>(static_cast<CallableExt *>(ref->callable)->codeIndex);
}

static LangStatus ApiBindMethod(LangModuleApi *api, LangSlot cls, const LangFunctionReg *reg) {
  auto *state = ModuleApiState::From(api);
  auto *vm = state->vm;
  if (vm == nullptr || reg == nullptr || !FunctionRegIsValid(reg)) {
    return LANG_INVALID_ARG;
  }
  const size_t codeIndex = ClassCodeIndex(cls);
  if (codeIndex == SIZE_MAX) {
    return LANG_INVALID_ARG;
  }
  Slot value = MakeNativeFuncSlot(api, state->moduleNamespace, reg);
  return vm->BindNativeMethod(codeIndex, reg->name, vm->InternName(reg->name), std::move(value));
}

static LangStatus ApiBindConstructor(LangModuleApi *api, LangSlot cls, const LangFunctionReg *reg) {
  auto *state = ModuleApiState::From(api);
  auto *vm = state->vm;
  if (vm == nullptr || reg == nullptr || !FunctionRegIsValid(reg)) {
    return LANG_INVALID_ARG;
  }
  const size_t codeIndex = ClassCodeIndex(cls);
  if (codeIndex == SIZE_MAX) {
    return LANG_INVALID_ARG;
  }
  Slot value = MakeNativeFuncSlot(api, state->moduleNamespace, reg);
  return vm->BindNativeConstructor(codeIndex, std::move(value));
}

static const LangVmApi kVmApi = {
  sizeof(LangVmApi),   ApiGetScriptArgv, ApiGetScriptOpts,   ApiGetEntryDirectory, ApiGetLoadedModules,
  ApiGetCoroutineId,   ApiGetThreadId,   ApiBeginNativeWait, ApiEndNativeWait,     ApiSetWindowResizeHook,
  ApiIsVmShuttingDown, ApiImport,        ApiOnShutdown,
};

static const LangLoopApi kLoopApi = {
  sizeof(LangLoopApi), ApiLoopOpenTimer, ApiLoopWatchFd, ApiLoopOpenActivity,
  ApiLoopClose,        ApiLoopPost,      ApiLoopRunOnce, ApiLoopStop,
};

static const LangObjectApi kObjectApi = {
  sizeof(LangObjectApi), ApiWrap, ApiUnwrap, ApiRemoveWrap, ApiBindMethod, ApiBindConstructor,
};

static const LangPolicyApi kPolicyApi = {
  sizeof(LangPolicyApi),
  ApiCheckCapability,
  ApiEnforceCapability,
  ApiGetQuota,
  ApiIsGovernedRun,
  ApiMayInheritEnv,
  ApiRegisterManagedProcess,
  ApiUnregisterManagedProcess,
  ApiIsManagedProcess,
  ApiWallNowNs,
  ApiMonotonicNowNs,
  ApiIsVirtualClock,
  ApiNextRandomU64,
  ApiSeedRandom,
  ApiGetTempRoot,
  ApiGetCacheRoot,
  ApiEmitEvent,
  ApiFaultCheck,
  ApiWaitVirtualMs,
};

// ========== PopulateModuleApi ==========

void PopulateModuleApi(ModuleApiState *state, VM *vm, Object *namespaceObj) {
  LangModuleApi *api = state->Public();
  api->structSize = sizeof(LangModuleApi);
  api->version = LANG_MODULE_API_VERSION;
  api->RegisterFunctions = ApiRegisterFunctions;
  api->NewFunction = ApiNewFunction;
  api->MakeInt = ApiMakeInt;
  api->MakeFloat = ApiMakeFloat;
  api->MakeBool = ApiMakeBool;
  api->MakeString = ApiMakeString;
  api->MakeVoid = ApiMakeVoid;
  api->MakeBytes = ApiMakeBytes;
  api->NewContainer = ApiNewContainer;
  api->ContainerKind = ApiContainerKind;
  api->Len = ApiLen;
  api->Get = ApiGet;
  api->Set = ApiSet;
  api->Has = ApiHas;
  api->Delete = ApiDelete;
  api->Iter = ApiIter;
  api->Next = ApiNext;
  api->NewIterator = ApiNewIterator;
  api->Call = ApiCall;
  api->CallEx = ApiCallEx;
  api->Spawn = ApiSpawn;
  api->Retain = ApiRetain;
  api->Release = ApiRelease;
  api->ReleaseToBorrow = ApiReleaseToBorrow;
  api->OpenScope = ApiOpenScope;
  api->CloseScope = ApiCloseScope;
  api->RaiseError = ApiRaiseError;
  api->PendingError = ApiPendingError;
  api->Receiver = ApiReceiver;
  api->Module = ApiModule;
  // The tables are shared by every api struct of the VM and never change.
  api->coro = &kCoroApi;
  api->debug = &kDebugApi;
  api->loop = &kLoopApi;
  api->vm = &kVmApi;
  api->object = &kObjectApi;
  api->policy = &kPolicyApi;
  state->vm = vm;
  state->moduleNamespace = namespaceObj;
  state->receiver = namespaceObj;
  state->heapFrame = nullptr;
  state->resumeContext = nullptr;
  state->ClearPendingError();
}

}  // namespace vm
}  // namespace lang
