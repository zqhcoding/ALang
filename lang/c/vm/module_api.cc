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
#include <mutex>
#include <unordered_map>
#include "common/logger.h"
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

// VM-internal layout of the function reference declared opaque in
// lang_module.h. Native modules only carry the pointer inside
// LANG_SLOT_FUNCTION slots; this file is the only place that constructs,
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
// (ConvertVmSlotToLangSlot's function arm, the arg-copy duplicate,
// ApiMakeFunction), LangFreeFunctionRef drops it. Snapshotted under the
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
// the three release helpers (CleanupLangSlotArgs / ConsumeLangSlotGCRef /
// ApiReleaseObject): a struct-copied LangSlot shares one handout pin across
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

// Thread-local list of iterator slots created during the current native call
// (api->Iter / api->NewIterator). A module usually walks the iterator inside
// the creating call and drops the local; without a sweep the iterator's
// handout pin would keep the iterator, its container and its owner object
// alive forever (the registry entry can never reach refcount 0). At call end
// every unconsumed iterator releases its pending Next handouts and its own
// pin; iterators returned to the VM were consumed by ConsumeLangSlotGCRef
// first and are skipped via the shared freed-guard set. Iterators kept
// longer by a module must be RetainObject'd before the call ends.
static thread_local std::vector<LangSlot> s_callScopeIterators;

// Thread-local stack to scope tracking sets across nested native calls.
// Inner calls must not free strings owned by outer calls' ConvertVmSlotToLangSlot.
// PushLangSlotScope saves current state; PopLangSlotScope restores it after inner cleanup.
struct LangSlotScope {
  std::unordered_set<const void *> savedStrings;
  std::unordered_set<const void *> savedFreed;
};
static thread_local std::vector<LangSlotScope> s_langSlotScopeStack;

// Shared sweep-visibility registry for GC references handed to native code.
// The refcount bump at each handout (ConvertVmSlotToLangSlot / ApiMake*) is
// invisible to GcMarkRoots - the holder lives in C++ memory no root walk can
// see - and SweepPhase frees unmarked non-string objects regardless of
// refcount, so a native-held object was swept under its holder (the
// dead-object unref / stale-receiver crash family). Every site that takes a
// native-side GC reference registers here; the entry clears when that
// reference is released (ConsumeLangSlotGCRef / ReleaseObject) or at VM
// teardown. Counts mirror the refcount bumps so objects held through
// several handles stay marked until the last one releases.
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
  s_langSlotScopeStack.push_back(LangSlotScope{std::move(s_langSlotOwnedStrings), std::move(s_freedLangResources)});
  // Moved-from sets are valid but unspecified; clear() guarantees the inner
  // scope starts with empty tracking sets.
  s_langSlotOwnedStrings.clear();
  s_freedLangResources.clear();
}

void PopLangSlotScope() {
  if (s_langSlotScopeStack.empty()) {
    return;
  }
  LangSlotScope scope = std::move(s_langSlotScopeStack.back());
  s_langSlotScopeStack.pop_back();
  s_langSlotOwnedStrings = std::move(scope.savedStrings);
  s_freedLangResources = std::move(scope.savedFreed);
}

// Mutable on purpose: the array is the VM-side staging buffer (never the
// module-facing const args), and consumed entries are nulled in place so a
// later sweep pass cannot release them twice.
void CleanupLangSlotArgs(LangSlot *args, size_t count) {
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::ModuleApiRelease);
  for (size_t i = 0; i < count; ++i) {
    if (args[i].type == LANG_SLOT_STRING && args[i].value.strVal != nullptr) {
      s_langSlotOwnedStrings.erase(args[i].value.strVal);
      if (s_freedLangResources.find(args[i].value.strVal) == s_freedLangResources.end()) {
        free((void *)args[i].value.strVal);
      }
      args[i].value.strVal = nullptr;
    } else if (args[i].type == LANG_SLOT_FUNCTION && args[i].value.ptrVal != nullptr) {
      if (s_freedLangResources.find(args[i].value.ptrVal) == s_freedLangResources.end()) {
        LangFreeFunctionRef(static_cast<LangFuncRef *>(args[i].value.ptrVal));
      }
      args[i].value.ptrVal = nullptr;
    } else if (args[i].type == LANG_SLOT_BYTES && args[i].value.ptrVal != nullptr) {
      if (s_freedLangResources.find(args[i].value.ptrVal) == s_freedLangResources.end()) {
        free(args[i].value.ptrVal);
      }
      s_freedLangResources.insert(args[i].value.ptrVal);
      s_langSlotOwnedStrings.erase(args[i].value.ptrVal);
      args[i].value.ptrVal = nullptr;
    } else if (args[i].type == LANG_SLOT_OBJECT && args[i].value.objVal != nullptr) {
      if (s_freedLangResources.find(args[i].value.objVal) == s_freedLangResources.end()) {
        NativeHeldRefsRemove(reinterpret_cast<GcHeader *>(args[i].value.objVal));
        GcUnref(reinterpret_cast<GcHeader *>(args[i].value.objVal));
        // Mark the pointer released so the other release helpers skip it: a
        // struct-copied LangSlot shares this one pin across copies.
        s_freedLangResources.insert(args[i].value.objVal);
      }
      args[i].value.objVal = nullptr;
    }
  }
}

void FreeLangSlotString(const char *str) {
  if (str != nullptr) {
    s_langSlotOwnedStrings.erase(str);
    free(const_cast<char *>(str));
  }
}

void ReleaseLangSlotHandout(const LangSlot &s) {
  if (s.type == LANG_SLOT_STRING && s.value.strVal != nullptr) {
    s_langSlotOwnedStrings.erase(s.value.strVal);
    if (s_freedLangResources.find(s.value.strVal) == s_freedLangResources.end()) {
      free((void *)s.value.strVal);
    }
  } else if (s.type == LANG_SLOT_OBJECT && s.value.objVal != nullptr) {
    if (s_freedLangResources.find(s.value.objVal) == s_freedLangResources.end()) {
      GcUnref(reinterpret_cast<GcHeader *>(s.value.objVal));
      NativeHeldRefsRemove(reinterpret_cast<GcHeader *>(s.value.objVal));
    }
  }
}

// Releases the pins of every iterator created in the current call scope and
// not consumed by a return (see s_callScopeIterators). Pending Next handouts
// go first: their string entries must leave the tracking set while it is
// still current, before CleanupUnconsumedArgs' bulk string free runs. The
// iterator pin release happens last - refcount zero frees the iterator, and
// its destructor sees zeroed pending slots.
static void ReleaseCallScopeIterators() {
  for (const LangSlot &s : s_callScopeIterators) {
    if (s.type != LANG_SLOT_ITERATOR || s.value.ptrVal == nullptr) {
      continue;
    }
    auto *it = static_cast<Iterator *>(s.value.ptrVal);
    ReleaseLangSlotHandout(it->pendingKey);
    ReleaseLangSlotHandout(it->pendingVal);
    it->pendingKey = LangSlot{};
    it->pendingVal = LangSlot{};
    if (s_freedLangResources.find(s.value.ptrVal) == s_freedLangResources.end()) {
      NativeHeldRefsRemove(reinterpret_cast<GcHeader *>(s.value.ptrVal));
      GcUnref(reinterpret_cast<GcHeader *>(s.value.ptrVal));
    }
  }
  s_callScopeIterators.clear();
}

void CleanupUnconsumedArgs(LangSlot *args, size_t count) {
  CleanupLangSlotArgs(args, count);
  // Release unconsumed call-scope iterators before the string sweep: their
  // pending Next handouts hold string buffers tracked in this scope's set
  // (see ReleaseCallScopeIterators).
  ReleaseCallScopeIterators();
  // Also free any strdup'd strings created during the call that were not consumed
  for (auto *ptr : s_langSlotOwnedStrings) {
    if (s_freedLangResources.find(ptr) == s_freedLangResources.end()) {
      free(const_cast<void *>(ptr));
    }
  }
  s_langSlotOwnedStrings.clear();
  s_freedLangResources.clear();
}

// Consume a native-iterator produced value's handout (the advance engine's
// CallNative-equivalent: the value crossed into VM ownership, so the
// creation pin and its sweep-visibility entry drop here). This must NOT
// touch the call-scoped freed-guard set: the advance runs outside any call
// scope, so an insert there would outlive its scope and - once the slab
// reuses the address - suppress a legitimate release of an unrelated later
// object.
// Deep-copy one argument slot for CallModuleFunction: the call path
// consumes its argument slots at call end (CleanupUnconsumedArgs), so the
// copies must own fresh resources and the caller's array stays a borrow it
// can reuse across calls - strings get a fresh buffer, bytes a fresh
// payload, function refs a fresh wrapper holding its own CallableExt
// retain, objects their own handout pin.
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
      s_langSlotOwnedStrings.insert(buf);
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
      }
      break;
    }
    case LANG_SLOT_OBJECT: {
      if (src.value.objVal != nullptr) {
        auto *h = reinterpret_cast<GcHeader *>(src.value.objVal);
        GcRef(h);
        NativeHeldRefsAdd(h, "call-module-arg");
      }
      break;
    }
    default:
      break;
  }
  return copy;
}

void ConsumeIteratorProducedRef(const LangSlot &out) {
  if (out.type == LANG_SLOT_OBJECT && out.value.objVal != nullptr) {
    NativeHeldRefsRemove(reinterpret_cast<GcHeader *>(out.value.objVal));
    GcUnref(reinterpret_cast<GcHeader *>(out.value.objVal));
  } else if (out.type == LANG_SLOT_ITERATOR && out.value.ptrVal != nullptr) {
    NativeHeldRefsRemove(reinterpret_cast<GcHeader *>(out.value.ptrVal));
    GcUnref(reinterpret_cast<GcHeader *>(out.value.ptrVal));
  }
}

void ConsumeLangSlotGCRef(const LangSlot &resultSlot, const LangSlot *langArgs, size_t argsSize) {
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::ModuleApiRelease);
  if (resultSlot.type == LANG_SLOT_OBJECT && resultSlot.value.objVal != nullptr) {
    bool isNewObject = true;
    for (size_t ai = 0; ai < argsSize; ++ai) {
      if (langArgs[ai].type == LANG_SLOT_OBJECT && langArgs[ai].value.objVal == resultSlot.value.objVal) {
        isNewObject = false;
        break;
      }
    }
    // Shared freed-guard set instead of a consume-private one: a pointer
    // released by CleanupLangSlotArgs or ApiReleaseObject earlier in this
    // scope must not be released again here (the insert below also marks it
    // for the other helpers).
    if (isNewObject && s_freedLangResources.insert(resultSlot.value.objVal).second) {
      NativeHeldRefsRemove(reinterpret_cast<GcHeader *>(resultSlot.value.objVal));
      GcUnref(reinterpret_cast<GcHeader *>(resultSlot.value.objVal));
    }
  }
  if (resultSlot.type == LANG_SLOT_ITERATOR && resultSlot.value.ptrVal != nullptr) {
    // MakeNativeIterator pinned the iterator with the initial GC reference;
    // ConvertLangSlotToVmSlot added the VM value's own reference. Release the
    // api-side pin here, mirroring the OBJECT case above - without it the
    // iterator can never reach refcount 0 and only a full sweep reclaims it.
    // Identity check mirrors OBJECT: an iterator handed back verbatim from
    // the arguments is still owned by the caller's slot, not by us.
    bool isNewIterator = true;
    for (size_t ai = 0; ai < argsSize; ++ai) {
      if (langArgs[ai].type == LANG_SLOT_ITERATOR && langArgs[ai].value.ptrVal == resultSlot.value.ptrVal) {
        isNewIterator = false;
        break;
      }
    }
    // Same shared freed-guard set as the OBJECT branch above.
    if (isNewIterator && s_freedLangResources.insert(resultSlot.value.ptrVal).second) {
      NativeHeldRefsRemove(reinterpret_cast<GcHeader *>(resultSlot.value.ptrVal));
      GcUnref(reinterpret_cast<GcHeader *>(resultSlot.value.ptrVal));
    }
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
      s_langSlotOwnedStrings.insert(result.value.strVal);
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
      break;
    }
    case SlotPtr: {
      result.type = LANG_SLOT_PTR;
      result.value.ptrVal = slot.GetPtr();
      break;
    }
    case SlotObject: {
      result.type = LANG_SLOT_OBJECT;
      result.value.objVal = slot.GetObject();
      // The reference crosses into native ownership: pin the refcount AND
      // set the native-retained flag - the sweep frees unmarked non-string
      // objects regardless of refcount, and the holder lives in C++ memory
      // GcMarkRoots cannot see. Cleared when the reference is released
      // (ConsumeLangSlotGCRef / ReleaseObject) or at VM teardown; the sweep
      // keeps the object alive via the native-held registry.
      GcRef(reinterpret_cast<GcHeader *>(slot.GetObject()));
      NativeHeldRefsAdd(reinterpret_cast<GcHeader *>(slot.GetObject()), "pin-arg");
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
      // Copy before free: route through MakeDataString so large runtime
      // strings stay GC-reclaimable instead of interning permanently.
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
      if (buf != nullptr && s_freedLangResources.find(buf) == s_freedLangResources.end()) {
        s_freedLangResources.insert(buf);
        s_langSlotOwnedStrings.erase(buf);
        free(buf);
      }
      return result;
    }
    case LANG_SLOT_PTR: {
      return Slot::Ptr(aslot.value.ptrVal);
    }
    case LANG_SLOT_OBJECT: {
      auto *obj = static_cast<Object *>(aslot.value.objVal);
      // Borrow semantics: the native caller may hold and REUSE the same
      // LangSlot across calls (Set stores, CallFunction arguments), so
      // the native-retained flag MUST survive this conversion - clearing it
      // here would strip the sweep keep-alive from an object the native
      // still references (observed as the TerminalBackend stale-receiver
      // SIGSEGV). The flag clears on ReleaseObject / VM teardown only.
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
      // Consuming sink with the freed-set guard (same shape as the string
      // arm): a ref another helper already released must not be released a
      // second time.
      if (s_freedLangResources.find(ref) != s_freedLangResources.end()) {
        return Slot::Void();
      }
      if (ref->isNative) {
        // Native function value (NewFunction or a SlotNativeFunc handout):
        // rebuild the NativeFuncExt slot; no callable or registry entry
        // exists behind it. The ext carries the api pointer saved with the
        // ref (the master table pointer, same as RegisterFunctions rows -
        // per-thread clones happen at dispatch like every native call).
        s_freedLangResources.insert(ref);
        void *fnPtr = reinterpret_cast<void *>(ref->nativeFunc);
        void *fnApi = ref->nativeApi;
        void *fnData = ref->nativeData;
        int fnArgCount = ref->argCount;
        std::vector<std::string> fnArgNames = ref->argNames;
        LangFreeFunctionRef(ref);
        return Slot::NativeFunc(fnPtr, fnApi, fnData, fnArgCount, std::move(fnArgNames));
      }
      auto *c = new CallableExt();
      if (ref->callable != nullptr) {
        delete c;
        c = static_cast<CallableExt *>(ref->callable);
        c->retain();
        s_freedLangResources.insert(ref);
        LangFreeFunctionRef(ref);
        return Slot::MakeCallable(c, Slot::kTagFunction);
      }
      c->codeIndex = ref->codeIndex;
      c->module = static_cast<Object *>(ref->moduleObj);
      c->upvalues = static_cast<Upvalue **>(ref->upvalues);
      // Derive upvalueCount from the authoritative Code (freeVarNames size)
      // rather than trusting a count carried through the opaque LangFuncRef,
      // so a malformed/externally-constructed ref cannot desync the GC walk.
      c->upvalueCount = static_cast<int>(vm->GetFreeVarCount(ref->codeIndex));
      s_freedLangResources.insert(ref);
      LangFreeFunctionRef(ref);
      return Slot::MakeCallable(c, Slot::kTagFunction);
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

// Registers one module-level function into the module namespace (see
// LangFunctionReg for the argument contract).
static void RegisterModuleFunction(LangModuleApi *api, const char *name, LangNativeFunc func, void *data, int argCount,
                                   const char *const *argNames) {
  auto *state = ModuleApiState::From(api);
  auto *namespaceObj = state->moduleNamespace;
  auto *vm = state->vm;

  if (name == nullptr || name[0] == '\0') {
    throw RuntimeError("RegisterFunctions: empty function name", vm->GetCurrentFileName(), vm->GetCurrentLineno(),
                       vm->GetCurrentColStart(), vm->GetCurrentColLen());
  }
  uint32_t nameId = vm->InternName(name);
  {
    VM::ContainerGuard containerGuard(*vm);
    if (namespaceObj->attrs.Find(nameId) != nullptr) {
      throw RuntimeError("RegisterFunctions: function already registered: " + std::string(name),
                         vm->GetCurrentFileName(), vm->GetCurrentLineno(), vm->GetCurrentColStart(),
                         vm->GetCurrentColLen());
    }
  }

  std::vector<std::string> names;
  if (argNames != nullptr && argCount > 0) {
    names.reserve(static_cast<size_t>(argCount));
    for (int i = 0; i < argCount; ++i) {
      names.emplace_back(argNames[i] != nullptr ? argNames[i] : "");
    }
  }
  Slot nativeSlot = Slot::NativeFunc(reinterpret_cast<void *>(func), api, data, argCount, std::move(names));
  if (auto *ext = nativeSlot.GetNativeFunc()) {
    ext->capModule = namespaceObj->className;
    ext->capFunc = name;
  }
  namespaceObj->attrs.Insert(nameId, std::move(nativeSlot));
}

static void ApiRegisterFunctions(LangModuleApi *api, const LangFunctionReg *regs) {
  if (regs == nullptr) {
    return;
  }
  for (const LangFunctionReg *reg = regs; reg->name != nullptr; ++reg) {
    RegisterModuleFunction(api, reg->name, reg->func, reg->data, reg->argCount, reg->argNames);
  }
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
  return result;
}

static LangSlot ApiMakeVoid(LangModuleApi *api) {
  (void)api;
  LangSlot result = {};
  result.type = LANG_SLOT_VOID;
  return result;
}

static LangSlot ApiMakePtr(LangModuleApi *api, void *ptr) {
  (void)api;
  LangSlot result = {};
  result.type = LANG_SLOT_PTR;
  result.value.ptrVal = ptr;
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
    result.value.objVal = obj;
    GcRef(reinterpret_cast<GcHeader *>(obj));
    NativeHeldRefsAdd(reinterpret_cast<GcHeader *>(obj), "make");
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
  result.value.objVal = obj;
  GcRef(reinterpret_cast<GcHeader *>(obj));
  NativeHeldRefsAdd(reinterpret_cast<GcHeader *>(obj), "make");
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
  s_callScopeIterators.push_back(result);
  return result;
}

// The plain-object arms of the container protocol delegate to the attribute
// store below; the entry points themselves left the public table when
// attribute access folded into Get/Set.
static LangSlot ApiGetAttr(LangModuleApi *api, void *objPtr, const char *attrName);
static void ApiSetAttr(LangModuleApi *api, void *objPtr, const char *attrName, LangSlot val);
static void ApiSetAttrBorrow(LangModuleApi *api, void *objPtr, const char *attrName, LangSlot val);

static void ApiSet(LangModuleApi *api, LangSlot container, LangSlot key, LangSlot val, uint32_t flags) {
  auto *vm = ApiVm(api);
  if (container.type != LANG_SLOT_OBJECT || container.value.objVal == nullptr) {
    return;
  }
  auto *obj = static_cast<Object *>(container.value.objVal);
  bool borrow = (flags & LANG_SET_BORROW) != 0;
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
      if (!borrow) {
        ConsumeLangSlotGCRef(val, nullptr, 0);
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
    if (!borrow) {
      ConsumeLangSlotGCRef(val, nullptr, 0);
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
    if (!borrow) {
      ConsumeLangSlotGCRef(val, nullptr, 0);
    }
    vm->NotifyContainerWrite(obj, oldEntry != nullptr ? "set" : "add", vmKey, notifyVal, oldValue);
    return;
  }
  if (obj->setData != nullptr) {
    // For a set, key and value are both the member; the member is the value.
    Slot vmElem = ConvertLangSlotToVmSlot(vm, val);
    Slot notifyElem = vmElem;
    bool inserted = obj->setData->members.Insert(std::move(vmElem));
    if (!borrow) {
      ConsumeLangSlotGCRef(val, nullptr, 0);
    }
    if (inserted) {
      vm->NotifyContainerWrite(obj, "add", notifyElem, notifyElem, Slot::Void());
    }
    return;
  }
  // Plain object: attribute store (declared flat fields are authoritative,
  // dynamic attributes otherwise), the same path the removed attribute
  // entries took. Attr writes fire no observation events.
  if (key.type == LANG_SLOT_STRING && key.value.strVal != nullptr) {
    if (borrow) {
      ApiSetAttrBorrow(api, obj, key.value.strVal, val);
    } else {
      ApiSetAttr(api, obj, key.value.strVal, val);
    }
  }
}

static int ApiLen(LangModuleApi *api, LangSlot container) {
  if (container.type != LANG_SLOT_OBJECT || container.value.objVal == nullptr) {
    return 0;
  }
  auto *obj = static_cast<Object *>(container.value.objVal);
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
  if (container.type != LANG_SLOT_OBJECT || container.value.objVal == nullptr) {
    return ApiMakeVoid(api);
  }
  auto *obj = static_cast<Object *>(container.value.objVal);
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

static int ApiCoroBlockWithCleanup(LangModuleApi *api, void *ioContext, void (*cleanup)(void *ctx)) {
  auto *state = ModuleApiState::From(api);
  auto *hf = static_cast<HeapFrame *>(state->heapFrame);
  auto *vm = state->vm;
  if (hf == nullptr) {
    // Not in coroutine context — synchronous fallback. Caller retains
    // ownership of ioContext, so do NOT call cleanup here (caller will free
    // it via its normal synchronous error path).
    return 1;
  }

  // Resume path: VM has re-entered the native function with the resume context
  // set to the raw ioContext (CoroUnblock unwraps the entry before resuming).
  // The native function takes ownership and frees it via its normal resume path.
  if (state->resumeContext != nullptr) {
    return 1;
  }

  // First call: wrap (ioContext, cleanup) in a CoroNativeContextEntry so VM
  // shutdown can dispatch the correct cleanup if this coroutine is abandoned
  // in CORO_WAITING state. CoroUnblock unwraps the entry on resume, passing
  // the raw ioContext back through the resume context - the native function
  // then frees it via its normal resume path (calling cleanup would
  // double-free).
  if (vm->nestedNativeDepth() > 0) {
    throw RuntimeError(
      "cannot yield coroutine inside a nested native call: blocking in a callback invoked by a "
      "native function would corrupt the pending wait of the outer call",
      vm->GetCurrentFileName(), vm->GetCurrentLineno(), vm->GetCurrentColStart(), vm->GetCurrentColLen());
  }
  auto *entry = new CoroNativeContextEntry();
  entry->ctx = ioContext;
  entry->cleanup = cleanup;
  // Release store: a wake scanner that observes the entry pointer pairs with
  // this publish and therefore also observes the field writes above (the
  // frame can already be listed in nativeParkedCoros_ from a previous park,
  // so the scanner is not ordered by the registration below).
  hf->coroNativeContext.store(entry, std::memory_order_release);
  hf->coroNativeContextWrapped.store(true, std::memory_order_relaxed);
  // Wait-slot install revocation: drop staged module wakes keyed to an older
  // context before the WAITING publish.
  vm->RevokeStaleModuleWakes(hf, ioContext);
  // Arm the teardown flush BEFORE publishing WAITING (same ordering contract
  // as VM::CoroBlock).
  hf->parkTeardown.store(true, std::memory_order_seq_cst);
  hf->ForceState(CORO_WAITING);
  vm->ParkNativeCoro(hf);
  // Cancel-window re-check (same contract as VM::CoroBlock).
  if (hf->cancelRequested.load(std::memory_order_acquire)) {
    vm->CoroForceWake(hf);
  }
  return 0;
}

static int ApiCoroBlockWithAbandon(LangModuleApi *api, void *ioContext, void (*cleanup)(void *ctx),
                                   void (*abandon)(void *ctx)) {
  auto *state = ModuleApiState::From(api);
  auto *hf = static_cast<HeapFrame *>(state->heapFrame);
  auto *vm = state->vm;
  if (hf == nullptr) {
    return 1;
  }
  if (state->resumeContext != nullptr) {
    return 1;
  }
  if (vm->nestedNativeDepth() > 0) {
    throw RuntimeError(
      "cannot yield coroutine inside a nested native call: blocking in a callback invoked by a "
      "native function would corrupt the pending wait of the outer call",
      vm->GetCurrentFileName(), vm->GetCurrentLineno(), vm->GetCurrentColStart(), vm->GetCurrentColLen());
  }
  auto *entry = new CoroNativeContextEntry();
  entry->ctx = ioContext;
  entry->cleanup = cleanup;
  entry->abandon = abandon;
  // Release store: see ApiCoroBlockWithCleanup - the wake scanner may read
  // this frame's entry without any lock edge from this park.
  hf->coroNativeContext.store(entry, std::memory_order_release);
  hf->coroNativeContextWrapped.store(true, std::memory_order_relaxed);
  // Wait-slot install revocation: drop staged module wakes keyed to an older
  // context before the WAITING publish.
  vm->RevokeStaleModuleWakes(hf, ioContext);
  hf->parkTeardown.store(true, std::memory_order_seq_cst);
  hf->ForceState(CORO_WAITING);
  vm->ParkNativeCoro(hf);
  // Cancel-window re-check (same contract as VM::CoroBlock).
  if (hf->cancelRequested.load(std::memory_order_acquire)) {
    vm->CoroForceWake(hf);
  }
  return 0;
}

static int ApiCoroUnblock(LangModuleApi *api, void *hfPtr, void *ioContext) {
  auto *vm = ApiVm(api);
  auto *hf = static_cast<HeapFrame *>(hfPtr);
  if (hf == nullptr) {
    // A module context whose coroutine pointer was cleared (cancel-time
    // abandon): nobody to wake - report rejected so the caller drops it.
    return 1;
  }
  // 0 = delivered; 1 = rejected as a foreign/stale wakeup (the module must
  // re-post the wakeup or drop it when the operation is known finished).
  return vm->CoroUnblock(hf, ioContext);
}

static int ApiCoroUnblockByContext(LangModuleApi *api, void *ioContext) {
  auto *vm = ApiVm(api);
  // Return value unused today (close paths stage their completion marker
  // first and ignore whether a park was found - a not-yet-registered park
  // observes the marker via its own post-park check).
  vm->WakeCorosParkedOn(ioContext);
  return 0;
}

static void ApiCancelStagedNativeWake(LangModuleApi *api, void *hfPtr, void *ioContext) {
  auto *vm = ApiVm(api);
  vm->CancelStagedNativeWake(static_cast<HeapFrame *>(hfPtr), ioContext);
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
  // other store shape.
  vm->SetObjectAttr(obj, attrName, ConvertLangSlotToVmSlot(vm, val));
  // Consuming sink (see ApiDictPut): the stored attribute slot owns its
  // reference, so the Make*-handout pin must be released here or attr-set
  // objects keep their pin and sweep-visibility entry until teardown.
  ConsumeLangSlotGCRef(val, nullptr, 0);
}

static void ApiSetAttrBorrow(LangModuleApi *api, void *objPtr, const char *attrName, LangSlot val) {
  auto *vm = ApiVm(api);
  auto *obj = static_cast<Object *>(objPtr);
  // Non-consuming sink: the stored attribute slot takes its own reference
  // via ConvertLangSlotToVmSlot (objects +1 GcRef), but `val` is a raw
  // borrow the caller does not own - releasing a "handout pin" here would
  // steal a reference from the object's legitimate owners and drift the
  // refcount toward a premature free (see ApiSetAttr for the consuming
  // counterpart and lang_module.h for the contract).
  // Same store discipline as ApiSetAttr: declared names are authoritative
  // in flatAttrs, dynamic names in the attrs hash.
  vm->SetObjectAttr(obj, attrName, ConvertLangSlotToVmSlot(vm, val));
}

// Container-kind introspection: 0=plain, 1=list, 2=dict, 3=set
static int ApiContainerKind(LangModuleApi *api, void *objPtr) {
  (void)api;
  auto *obj = static_cast<Object *>(objPtr);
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
  if (container.type != LANG_SLOT_OBJECT || container.value.objVal == nullptr) {
    return false;
  }
  auto *obj = static_cast<Object *>(container.value.objVal);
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
  if (container.type != LANG_SLOT_OBJECT || container.value.objVal == nullptr) {
    return;
  }
  auto *obj = static_cast<Object *>(container.value.objVal);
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
  if (container.type != LANG_SLOT_OBJECT || container.value.objVal == nullptr) {
    return ApiMakeVoid(api);
  }
  auto *obj = static_cast<Object *>(container.value.objVal);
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
  NativeHeldRefsAdd(reinterpret_cast<GcHeader *>(it), "iter");
  s_callScopeIterators.push_back(result);
  return result;
}

// Advance a container-backed iterator one pair. The element/key/value are
// copied before their read event (the same discipline the removed per-kind
// callbacks used), the events fire here per the iterator's consumeReads
// flag, and each Next releases the pair the previous call handed out - the
// handout pins stay valid until the next Next call, the call-end sweep, or
// iterator destruction (callback-scope discipline; a module that keeps a
// value longer must copy it or RetainObject it).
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

static LangStatus ApiNewFunction(LangModuleApi *api, LangNativeFunc func, void *data, int argCount,
                                 const char *const *argNames, LangSlot *out) {
  if (out != nullptr) {
    *out = LangSlot{};
    out->type = LANG_SLOT_VOID;
  }
  if (func == nullptr) {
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
  ref->nativeFunc = func;
  ref->nativeApi = api;
  ref->nativeData = data;
  ref->vm = ApiVm(api);
  ref->argCount = argCount;
  if (argNames != nullptr && argCount > 0) {
    ref->argNames.reserve(static_cast<size_t>(argCount));
    for (int i = 0; i < argCount; ++i) {
      ref->argNames.emplace_back(argNames[i] != nullptr ? argNames[i] : "");
    }
  }

  LangSlot result = {};
  result.type = LANG_SLOT_FUNCTION;
  result.value.ptrVal = ref;
  if (out != nullptr) {
    *out = result;
  }
  return LANG_OK;
}

static LangStatus ApiMakeFunction(LangModuleApi *api, LangSlot funcSlot, LangSlot *out) {
  if (out != nullptr) {
    *out = LangSlot{};
    out->type = LANG_SLOT_VOID;
  }
  if (funcSlot.type != LANG_SLOT_FUNCTION) {
    return LANG_TYPE_ERROR;
  }
  // The funcSlot already contains a LangFuncRef* in ptrVal.
  // We need to create a new copy so the caller owns it.
  auto *srcRef = static_cast<LangFuncRef *>(funcSlot.value.ptrVal);
  auto *newRef = new LangFuncRef();
  newRef->codeIndex = srcRef->codeIndex;
  newRef->moduleObj = srcRef->moduleObj;
  newRef->upvalues = srcRef->upvalues;
  newRef->vm = srcRef->vm;
  newRef->callable = srcRef->callable;
  if (newRef->callable != nullptr) {
    static_cast<CallableExt *>(newRef->callable)->retain();
    NativeHeldCallablesAdd(static_cast<CallableExt *>(newRef->callable));
  }

  LangSlot result = {};
  result.type = LANG_SLOT_FUNCTION;
  result.value.ptrVal = newRef;
  if (out != nullptr) {
    *out = result;
  }
  return LANG_OK;
}

// Shared auto-retainer for objects returned by ApiCallFunction: prevents GC
// collection while the native caller still has a LangSlot pointing at the
// object. The set MUST be shared (mutex-protected), not thread_local: the
// barrier collector runs on ONE thread, and a thread_local set made every
// other thread's retained results invisible to GcMarkRoots - the sweep freed
// them while the native holder still used them (the downstream
// stale-receiver crash family; the same cross-thread blindness the
// temp-root registry fix closed for intrinsic temporaries).
static std::mutex gRetainerMutex;
// True per-holder counting: RetainObject/CallFunction each own one reference
// and ReleaseObject drops exactly the references its own retains added. The
// former set semantics made a second retain of one object a no-op, so the
// first holder's release dropped the only reference while the second holder
// still used it (the dangling-iterator family).
static std::unordered_map<Object *, size_t> gRetainedCallResults;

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

static LangSlot ApiCallFunction(LangModuleApi *api, LangSlot func, const LangSlot *args, int argc) {
  if (func.type != LANG_SLOT_FUNCTION) {
    auto *vm = ApiVm(api);
    throw TypeError("CallFunction requires a LANG_SLOT_FUNCTION", vm->GetCurrentFileName(), vm->GetCurrentLineno(),
                    vm->GetCurrentColStart(), vm->GetCurrentColLen());
  }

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
      // A failure escaping the nested run supersedes the outer report (same
      // mixed-mode rule as a throw at the boundary): the exception-derived
      // report the catch wrote stays current.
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

  auto *ref = static_cast<LangFuncRef *>(func.value.ptrVal);
  if (ref == nullptr) {
    auto *vm = ApiVm(api);
    throw RuntimeError("CallFunction: null function reference", vm->GetCurrentFileName(), vm->GetCurrentLineno(),
                       vm->GetCurrentColStart(), vm->GetCurrentColLen());
  }

  auto *vm = static_cast<VM *>(ref->vm);

  if (argc < 0) {
    throw TypeError("CallFunction: negative argument count", vm->GetCurrentFileName(), vm->GetCurrentLineno(),
                    vm->GetCurrentColStart(), vm->GetCurrentColLen());
  }

  // Convert LangSlot arguments to internal Slot arguments
  std::vector<Slot> vmArgs(static_cast<size_t>(argc));
  for (int i = 0; i < argc; ++i) {
    vmArgs[static_cast<size_t>(i)] = ConvertLangSlotToVmSlot(vm, args[i]);
  }

  // Call the function through the VM
  auto *moduleObj = static_cast<Object *>(ref->moduleObj);
  auto *upvalues = static_cast<Upvalue **>(ref->upvalues);
  // The ref owns a reference on the callable; the anchor copy retains its own
  // so a generator target keeps the closure (and its borrowed upvalue array)
  // alive for the suspended frame's lifetime.
  auto *anchorCallable = static_cast<CallableExt *>(ref->callable);
  if (anchorCallable != nullptr) {
    anchorCallable->retain();
  }
  Slot closureAnchor = Slot::Function(anchorCallable);
  Slot result;
  try {
    result = vm->CallFunctionAndReturn(ref->codeIndex, moduleObj, upvalues, vmArgs, std::move(closureAnchor));
  } catch (const Exception &e) {
    // An ALang exception escaping the nested run becomes the current call's
    // pending report; the module checks PendingError after the call.
    pendingRestore.failed = true;
    StashExceptionAsPending(state, e);
    return api->MakeVoid(api);
  }

  // Convert result back to LangSlot
  LangSlot langResult = ConvertVmSlotToLangSlot(vm, result);

  // ConvertVmSlotToLangSlot transfers one GC reference to the returned
  // LangSlot. Keep that reference rooted until the native caller releases it.
  if (result.Type() == SlotObject) {
    Object *obj = result.GetObject();
    std::lock_guard<std::mutex> lock(gRetainerMutex);
    ++gRetainedCallResults[obj];
  }

  return langResult;
}

// Spawn a child coroutine on the parallel scheduler running `func(args...)`.
// The completion callback (optional) fires exactly once at CORO_DONE with
// the result slot, on the thread that ran the final slice.
static LangSlot ApiSpawnFunctionCoro(LangModuleApi *api, LangSlot func, const LangSlot *args, int argc,
                                     void *onCompleteCtx,
                                     void (*onComplete)(void *ctx, LangSlot *result, bool faulted)) {
  auto *vm = ApiVm(api);
  auto *ref = static_cast<LangFuncRef *>(func.value.ptrVal);
  if (func.type != LANG_SLOT_FUNCTION || ref == nullptr) {
    throw TypeError("SpawnFunctionCoro requires a LANG_SLOT_FUNCTION", vm->GetCurrentFileName(), vm->GetCurrentLineno(),
                    vm->GetCurrentColStart(), vm->GetCurrentColLen());
  }

  if (argc < 0) {
    throw TypeError("SpawnFunctionCoro: negative argument count", vm->GetCurrentFileName(), vm->GetCurrentLineno(),
                    vm->GetCurrentColStart(), vm->GetCurrentColLen());
  }

  std::vector<Slot> vmArgs(static_cast<size_t>(argc));
  for (int i = 0; i < argc; ++i) {
    vmArgs[static_cast<size_t>(i)] = ConvertLangSlotToVmSlot(vm, args[i]);
  }

  std::function<void(Slot &, bool)> doneFn = nullptr;
  if (onComplete != nullptr) {
    doneFn = [vm, onCompleteCtx, onComplete](Slot &result, bool faulted) {
      // The completion fires outside any native-call scope (at CORO_DONE, on
      // the thread that ran the final slice). Without a scope the strings
      // ConvertVmSlotToLangSlot registers stay in the thread-local tracking
      // set forever and leak. Wrap the callback like CallNative does: the
      // callback consumes the result synchronously, then the leftover
      // registrations are freed before the scope pops.
      LangSlotScopeGuard lsg;
      LangSlot langResult = ConvertVmSlotToLangSlot(vm, result);
      onComplete(onCompleteCtx, &langResult, faulted);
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
  Slot handle = vm->SpawnFunctionCoro(ref->codeIndex, moduleObj, upvalues, vmArgs, doneFn, std::move(closureAnchor));
  return ConvertVmSlotToLangSlot(vm, handle);
}

static void ApiFreeFunction(LangModuleApi *api, LangSlot func) {
  (void)api;
  if (func.type == LANG_SLOT_FUNCTION) {
    auto *ref = static_cast<LangFuncRef *>(func.value.ptrVal);
    if (ref != nullptr && s_freedLangResources.find(ref) == s_freedLangResources.end()) {
      s_freedLangResources.insert(ref);
      LangFreeFunctionRef(ref);
    }
  }
}

static void ApiRetainObject(LangModuleApi *api, void *objPtr) {
  if (objPtr == nullptr) {
    return;
  }
  (void)api;
  auto *obj = static_cast<Object *>(objPtr);
  // One reference per holder: two iterators retaining one regex each carry
  // their own count, and either one's release leaves the other's intact.
  std::lock_guard<std::mutex> lock(gRetainerMutex);
  ++gRetainedCallResults[obj];
  GcRef(reinterpret_cast<GcHeader *>(obj));
  NativeHeldRefsAdd(reinterpret_cast<GcHeader *>(obj), "retain-object");
}

static void ApiReleaseObject(LangModuleApi *api, void *objPtr) {
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::ModuleApiRelease);
  if (objPtr == nullptr) {
    return;
  }
  (void)api;
  auto *obj = static_cast<Object *>(objPtr);
  {
    std::lock_guard<std::mutex> lock(gRetainerMutex);
    auto it = gRetainedCallResults.find(obj);
    if (it != gRetainedCallResults.end()) {
      // A retain is its own reference, independent of the creation handout:
      // a consuming sink (ListAppend/SetAttr) may already have dropped the
      // handout pin and marked the freed-guard set, which must not suppress
      // this release - the walk builder's retain/release pairs would leak
      // one list per retained intermediate otherwise.
      if (--(it->second) == 0) {
        gRetainedCallResults.erase(it);
        GcUnref(reinterpret_cast<GcHeader *>(obj));
      }
      NativeHeldRefsRemove(reinterpret_cast<GcHeader *>(obj));
      return;
    }
  }
  // Borrow-style handle (no retainer entry): a pointer another helper
  // (CleanupLangSlotArgs / ConsumeLangSlotGCRef) already released in this
  // scope must not be released again here - a struct-copied LangSlot shares
  // one handout pin.
  if (s_freedLangResources.find(obj) != s_freedLangResources.end()) {
    return;
  }
  // Drop one sweep-visibility entry per release call (balanced with the
  // per-retain adds) even when no unref happens (a GetAttr-style handle
  // never unref'd anything): the native side no longer holds the object, so
  // the registry must not keep it marked.
  NativeHeldRefsRemove(reinterpret_cast<GcHeader *>(obj));
}

void FreeLangSlotFunction(LangSlot &slot) {
  if (slot.type == LANG_SLOT_FUNCTION && slot.value.ptrVal != nullptr) {
    auto *ref = static_cast<LangFuncRef *>(slot.value.ptrVal);
    if (s_freedLangResources.find(ref) == s_freedLangResources.end()) {
      LangFreeFunctionRef(ref);
    }
    slot.value.ptrVal = nullptr;
  }
}

void SnapshotCallResultRetainers(std::vector<Object *> &out) {
  // Snapshot under the mutex: retained results are inserted/erased from
  // native threads that are NOT parked at the barrier (CallFunction quorum
  // members park only inside the call, not while releasing its result).
  out.clear();
  std::lock_guard<std::mutex> lock(gRetainerMutex);
  out.reserve(gRetainedCallResults.size());
  for (const auto &entry : gRetainedCallResults) {
    out.push_back(entry.first);
  }
}

void ClearCallResultRetainers() {
  std::lock_guard<std::mutex> lock(gRetainerMutex);
  gRetainedCallResults.clear();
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
// typed exception the old throw form produced, raised inside the VM's own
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
    // Present the owned attr storage through borrowed parallel arrays; the
    // static vectors keep the names alive until the next call entry.
    static thread_local std::vector<const char *> pendingAttrNamePtrs;
    static thread_local std::vector<LangSlot> pendingAttrSlots;
    pendingAttrNamePtrs.clear();
    pendingAttrSlots.clear();
    for (const auto &attr : state->pendingErrorAttrs) {
      pendingAttrNamePtrs.push_back(attr.first.c_str());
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

// Every handle starts with its kind so Close can route it; the kinds never
// mix because a module only closes what its own Open returned.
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
  w->cb(w->api, w->ctx);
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
  h->cb(h->api, h->ctx);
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
    l->cb(l->api, l->ctx, fd, events);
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

static void *ApiLoopOpen(LangModuleApi *api, int kind, const void *opts) {
  auto *loop = lang::GetDefaultEventLoop();
  if (kind == LANG_LOOP_TIMER) {
    auto *to = static_cast<const LangLoopTimerOpts *>(opts);
    if (to == nullptr || to->structSize < sizeof(LangLoopTimerOpts) || to->cb == nullptr) {
      return nullptr;
    }
    auto *h = new LoopTimerHandle();
    h->kind = LANG_LOOP_TIMER;
    h->api = api;
    h->cb = to->cb;
    h->ctx = to->ctx;
    h->inner = lang::AddTimer(loop, to->delayMs, LoopTimerAdapter, h);
    if (h->inner == nullptr) {
      delete h;
      return nullptr;
    }
    return h;
  }
  if (kind == LANG_LOOP_ACTIVITY) {
    auto *ao = static_cast<const LangLoopActivityOpts *>(opts);
    if (ao == nullptr || ao->structSize < sizeof(LangLoopActivityOpts)) {
      return nullptr;
    }
    LangEventLoopAddActivitySource();
    auto *h = new LoopActivityHandle();
    h->kind = LANG_LOOP_ACTIVITY;
    return h;
  }
  if (kind == LANG_LOOP_FD) {
    auto *fo = static_cast<const LangLoopFdOpts *>(opts);
    if (fo == nullptr || fo->structSize < sizeof(LangLoopFdOpts) || fo->cb == nullptr || fo->fd < 0 ||
        (fo->events & (LANG_EVENT_READ | LANG_EVENT_WRITE)) == 0) {
      return nullptr;
    }
    auto *listener = new LoopFdListener();
    listener->kind = LANG_LOOP_FD;
    listener->claim.store(1);
    listener->api = api;
    listener->cb = fo->cb;
    listener->ctx = fo->ctx;
    listener->fd = fo->fd;
    listener->events = fo->events;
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
        watch->mask = prevMask | fo->events;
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
  return nullptr;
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
  if (kind == LANG_LOOP_TIMER) {
    auto *h = static_cast<LoopTimerHandle *>(handle);
    // DelTimer waits out an in-flight fire issued by another thread; called
    // from inside the fire itself it returns immediately, and the adapter
    // touches nothing after the user callback, so freeing here is safe.
    lang::DelTimer(lang::GetDefaultEventLoop(), h->inner);
    delete h;
  } else if (kind == LANG_LOOP_FD) {
    ApiLoopCloseFd(static_cast<LoopFdListener *>(handle));
  } else if (kind == LANG_LOOP_ACTIVITY) {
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
// the standard RegisterFunction machinery, so every call flows through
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
    default:
      decision = vm->CheckToggle(kind);
      break;
  }
  if (decision == CapabilityDecision::Allow) {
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

static void ApiEnforceCapability(LangModuleApi *api, const char *capability, const char *resource) {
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
    return;
  }
  if (CheckCapabilityVerdict(vm, capability, resource) == 0) {
    return;
  }
  vm->EnforceCapability(CapabilityDecision::Deny, kind, resource != nullptr ? resource : "");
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
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT || args[0].value.objVal == nullptr) {
    throw TypeError("gc diagnostics need an object argument", vm->GetCurrentFileName(), vm->GetCurrentLineno(),
                    vm->GetCurrentColStart(), vm->GetCurrentColLen());
  }
  return &static_cast<Object *>(args[0].value.objVal)->header;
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
  {"collect", GcCollectFn, nullptr, 1, nullptr},     {"stats", GcStatsFn, nullptr, 0, nullptr},
  {"liveCount", GcLiveCountFn, nullptr, 1, nullptr}, {"mode", GcModeFn, nullptr, 0, nullptr},
  {"audit", GcAuditFn, nullptr, 0, nullptr},         {"findCycles", GcFindCyclesFn, nullptr, 0, nullptr},
  {"retainers", GcRetainersFn, nullptr, 2, nullptr}, {"snapshot", GcSnapshotFn, nullptr, 0, nullptr},
  {"diff", GcDiffFn, nullptr, 1, nullptr},           {"auditObject", GcAuditObjectFn, nullptr, 1, nullptr},
  {"rcAudit", GcRcAuditFn, nullptr, 0, nullptr},     {"result", GcResultFn, nullptr, 0, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

// Capability runtime API: query reports the current policy verdict, request
// reports what a host prompt would grant (false in non-interactive gated
// runs), revoke irreversibly narrows the policy, and the quota/budget setters
// lower ceilings only (narrow-only runtime governance; widening throws).
static const LangFunctionReg kCapabilityModuleFunctions[] = {
  {"query", CapabilityQueryFn, nullptr, -1, nullptr},
  {"request", CapabilityRequestFn, nullptr, -1, nullptr},
  {"revoke", CapabilityRevokeFn, nullptr, -1, nullptr},
  {"setQuota", CapabilitySetQuotaFn, nullptr, 2, nullptr},
  {"quota", CapabilityQuotaFn, nullptr, 1, nullptr},
  {"shortenTimeout", CapabilityShortenTimeoutFn, nullptr, 1, nullptr},
  {"setSliceBudget", CapabilitySetSliceBudgetFn, nullptr, 1, nullptr},
  {"sliceBudget", CapabilitySliceBudgetFn, nullptr, 0, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

void InitBuiltinNativeModule(const std::string &moduleName, LangModuleApi *api) {
  if (moduleName == "gc") {
    api->RegisterFunctions(api, kGcModuleFunctions);
    return;
  }
  if (moduleName == "capability") {
    api->RegisterFunctions(api, kCapabilityModuleFunctions);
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

// Per-process-stable thread id (same hash the native logger uses).
static uint64_t ApiGetThreadId(LangModuleApi *api) {
  (void)api;
  return static_cast<uint64_t>(std::hash<std::thread::id>{}(std::this_thread::get_id()));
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

static void *ApiReceiver(LangModuleApi *api) { return ModuleApiState::From(api)->receiver; }

static void *ApiModule(LangModuleApi *api) { return ModuleApiState::From(api)->moduleNamespace; }

static const LangCoroApi kCoroApi = {
  sizeof(LangCoroApi),     ApiCoroFrame,   ApiCoroResumeContext,    ApiSetResumeContext,       ApiCoroBlockWithCleanup,
  ApiCoroBlockWithAbandon, ApiCoroUnblock, ApiCoroUnblockByContext, ApiCancelStagedNativeWake,
};

static const LangDebugApi kDebugApi = {
  sizeof(LangDebugApi),  ApiSetTraceHook,     ApiSetBreakPoint,    ApiClearBreakPoint,     ApiClearAllBreakPoints,
  ApiGetBreakPointCount, ApiGetBreakPointAt,  ApiGetFrameDepth,    ApiGetPausedFrameDepth, ApiGetFrameInfo,
  ApiEvalInFrame,        ApiSetDebugStepMode, ApiSetDebugCallback, ApiGetDebugCallback,
};

static const LangVmApi kVmApi = {
  sizeof(LangVmApi), ApiGetScriptArgv, ApiGetScriptOpts,   ApiGetEntryDirectory, ApiGetLoadedModules,
  ApiGetCoroutineId, ApiGetThreadId,   ApiBeginNativeWait, ApiEndNativeWait,     ApiSetWindowResizeHook,
};

static const LangLoopApi kLoopApi = {
  sizeof(LangLoopApi), ApiLoopOpen, ApiLoopClose, ApiLoopPost, ApiLoopRunOnce, ApiLoopStop,
};

static const LangCoroApi *ApiGetCoro(LangModuleApi *) { return &kCoroApi; }
static const LangDebugApi *ApiGetDebug(LangModuleApi *) { return &kDebugApi; }
static const LangVmApi *ApiGetVm(LangModuleApi *) { return &kVmApi; }
static const LangLoopApi *ApiGetLoop(LangModuleApi *) { return &kLoopApi; }

// ========== PopulateModuleApi ==========

void PopulateModuleApi(ModuleApiState *state, VM *vm, Object *namespaceObj) {
  LangModuleApi *api = state->Public();
  api->structSize = sizeof(LangModuleApi);
  api->version = LANG_MODULE_API_VERSION;
  api->RegisterFunctions = ApiRegisterFunctions;
  api->MakeInt = ApiMakeInt;
  api->MakeFloat = ApiMakeFloat;
  api->MakeBool = ApiMakeBool;
  api->MakeString = ApiMakeString;
  api->MakeVoid = ApiMakeVoid;
  api->MakeBytes = ApiMakeBytes;
  api->MakePtr = ApiMakePtr;
  api->NewContainer = ApiNewContainer;
  api->NewIterator = ApiNewIterator;
  api->Set = ApiSet;
  api->Len = ApiLen;
  api->Get = ApiGet;
  api->IsVmShuttingDown = ApiIsVmShuttingDown;
  api->NewFunction = ApiNewFunction;
  api->RaiseError = ApiRaiseError;
  api->PendingError = ApiPendingError;
  api->Iter = ApiIter;
  api->Next = ApiNext;
  api->Has = ApiHas;
  api->Delete = ApiDelete;
  api->MakeFunction = ApiMakeFunction;
  api->CallFunction = ApiCallFunction;
  api->SpawnFunctionCoro = ApiSpawnFunctionCoro;
  api->RetainObject = ApiRetainObject;
  api->ReleaseObject = ApiReleaseObject;
  api->FreeFunction = ApiFreeFunction;
  api->ContainerKind = ApiContainerKind;
  api->CallModuleFunction = [](LangModuleApi *api, const char *moduleName, const char *funcName, const LangSlot *args,
                               int argc) -> LangSlot {
    auto *vm = ApiVm(api);
    if (vm == nullptr || moduleName == nullptr || funcName == nullptr) {
      return api->MakeVoid(api);
    }
    auto &cache = vm->GetNativeModuleCache();
    auto it = cache.find(moduleName);
    if (it == cache.end()) {
      return api->MakeVoid(api);
    }
    Object *ns = it->second.namespaceObj;
    if (ns == nullptr) {
      return api->MakeVoid(api);
    }
    uint32_t nameId = vm->FindNameId(funcName);
    auto *slotPtr = ns->attrs.Find(nameId);
    if (slotPtr == nullptr || slotPtr->Type() != SlotNativeFunc) {
      return api->MakeVoid(api);
    }
    auto *nf = slotPtr->GetNativeFunc();
    LangNativeFunc nativeFunc = reinterpret_cast<LangNativeFunc>(nf->func);
    auto *apiStruct = static_cast<LangModuleApi *>(nf->api);
    bool yielded = false;
    // Nested-call pending discipline, same as ApiCallFunction: an error the
    // module reported before this call must survive it (the nested call's
    // entry reset would otherwise swallow it), and a failure escaping the
    // nested call lands as the current call's pending report.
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
    // The call consumes its argument slots at call end; hand it deep copies
    // so the caller's array stays intact for reuse across calls.
    std::vector<LangSlot> ownedArgs;
    ownedArgs.reserve(argc > 0 ? static_cast<size_t>(argc) : 0);
    for (int i = 0; i < argc; ++i) {
      ownedArgs.push_back(CloneLangSlotArg(args[i]));
    }
    Slot result;
    try {
      result = vm->CallNativePublic(nativeFunc, apiStruct, nf->data, ownedArgs.data(), argc, &yielded);
    } catch (const Exception &e) {
      // The nested native call's failure (its boundary raised the report or
      // the module threw) becomes the current call's pending report; the
      // module checks PendingError after the call.
      pendingRestore.failed = true;
      StashExceptionAsPending(state, e);
      return api->MakeVoid(api);
    }
    if (yielded) {
      return api->MakeVoid(api);
    }
    return vm::ConvertVmSlotToLangSlot(vm, result);
  };
  // Load a native module on demand (cache hit = no-op) so a module can
  // depend on another module without the user importing it first.
  api->EnsureNativeModuleLoaded = [](LangModuleApi *api, const char *moduleName) -> void {
    auto *vm = ApiVm(api);
    if (vm == nullptr || moduleName == nullptr) {
      return;
    }
    // Throws ImportError (catchable in ALang) when the module cannot load.
    // The loader hands back the creation-owned reference; this wrapper is
    // content with success/failure, so it releases immediately.
    Object *ns = vm->EnsureNativeModuleLoaded(moduleName);
    (void)ns;
    GcUnref(reinterpret_cast<GcHeader *>(ns));
  };
  api->CheckCapability = ApiCheckCapability;
  api->EnforceCapability = ApiEnforceCapability;
  api->GetQuota = ApiGetQuota;
  api->Receiver = ApiReceiver;
  api->Module = ApiModule;
  api->Coro = ApiGetCoro;
  api->Debug = ApiGetDebug;
  api->Vm = ApiGetVm;
  api->Loop = ApiGetLoop;
  state->vm = vm;
  state->moduleNamespace = namespaceObj;
  state->receiver = namespaceObj;
  state->heapFrame = nullptr;
  state->resumeContext = nullptr;
  state->ClearPendingError();
}

}  // namespace vm
}  // namespace lang
