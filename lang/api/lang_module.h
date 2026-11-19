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

#ifndef __LANG_MODULE_H__
#define __LANG_MODULE_H__

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// AL_API visibility macro: export symbol from .so with default visibility
#if (defined(_WIN32) || defined(__WIN32__) || defined(WIN32) || defined(__CYGWIN__))
#define AL_API __declspec(dllexport)
#else
#define AL_API __attribute__((visibility("default")))
#endif

// POSIX name compat for MSVC (same-arity renames only)
#ifdef _WIN32
#define strdup _strdup
#define getcwd _getcwd
#define chdir _chdir
#define rmdir _rmdir
#define getpid _getpid
#define popen _popen
#define pclose _pclose
#endif

// Event loop event flags (for WatchFd)
#define LANG_EVENT_READ 0x001
#define LANG_EVENT_WRITE 0x004
#define LANG_EVENT_ERROR 0x008

#ifdef __cplusplus
extern "C" {
#endif

// ---------- Slot value types ----------
typedef enum {
  LANG_SLOT_INVALID = 0,
  LANG_SLOT_BOOL = 1,
  LANG_SLOT_INT = 2,
  LANG_SLOT_FLOAT = 3,
  LANG_SLOT_STRING = 4,
  LANG_SLOT_PTR = 5,
  LANG_SLOT_OBJECT = 6,
  LANG_SLOT_VOID = 7,
  LANG_SLOT_FUNCTION = 8,
  LANG_SLOT_BYTES = 9,
  LANG_SLOT_ITERATOR = 10,
} LangSlotType;

// ---------- Slot value struct ----------
typedef struct {
  LangSlotType type;
  union {
    int boolVal;
    int64_t intVal;
    double floatVal;
    const char *strVal;
    void *ptrVal;
    void *objVal;
  } value;
  // Byte length of a LANG_SLOT_STRING payload that may contain embedded
  // NULs (ALang strings are length-carried, SPEC sec.10.1). The VM records
  // the true byte length when staging native-call arguments and in
  // MakeString (strlen there: the input is C-string bounded). A zero length
  // with a non-NULL strVal means NUL-terminated text - consumers fall back
  // to strlen (same convention as the compiler's Constant::strLen). Read it
  // with LangSlotStrLen below; authoritative only on VM-staged argument
  // slots (modules hand-building LANG_SLOT_STRING slots cannot set it).
  size_t strLen;
} LangSlot;

// Byte length of a string slot's payload: strLen when set, strlen fallback
// otherwise (empty string -> 0 either way). The (ptr, len) pair stages
// payloads with embedded NULs intact; strlen-based consumers keep working
// unchanged because the VM's staged buffer stays NUL-terminated.
static inline size_t LangSlotStrLen(const LangSlot *s) {
  if (s->strLen != 0) {
    return s->strLen;
  }
  return s->value.strVal != nullptr ? strlen(s->value.strVal) : 0;
}

// Heap-allocated bytes payload for LANG_SLOT_BYTES slots.
// Created by MakeBytes and freed by the VM's ConvertLangSlotToVmSlot.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4200)  // nonstandard extension: zero-sized array
#endif
typedef struct LangBytesBuffer {
  size_t len;
  char data[];
} LangBytesBuffer;
#ifdef _MSC_VER
#pragma warning(pop)
#endif

// ---------- ALang function reference (opaque to native modules) ----------
// Stores the info needed to call an ALang function from native code.
typedef struct LangFuncRef {
  size_t codeIndex;
  void *moduleObj;
  void *upvalues;
  void *vm;
  void *callable;
} LangFuncRef;

#ifdef __cplusplus
extern "C" {
#endif
AL_API void LangFreeFunctionRef(LangFuncRef *ref);
#ifdef __cplusplus
}
#endif

// ---------- Native function signature ----------
// Receives: api pointer, argument array, argument count.
// Returns a LangSlot value.
typedef LangSlot (*LangNativeFunc)(struct LangModuleApi *api, LangSlot *args, int argc);

// ---------- Module API struct ----------
// Passed to LangModuleInit. Contains function pointers for
// registering functions, creating values, and coroutine yield.
typedef struct LangModuleApi LangModuleApi;

struct LangModuleApi {
  // API version, validated on module load
  int version;

  // Register a native function into the current module namespace.
  void (*RegisterFunction)(LangModuleApi *api, const char *name, LangNativeFunc func, int argCount);

  // Register a native function with parameter names (enables keyword arguments
  // at call sites, e.g. foo(x=1)). argNames is an array of argCount C-strings in
  // declaration order. On keyword calls, absent optional parameters are delivered
  // as MakeVoid() slots so the native can detect them by type/argc.
  void (*RegisterFunctionN)(LangModuleApi *api, const char *name, LangNativeFunc func, int argCount,
                            const char *const *argNames);

  // Create LangSlot values from primitive types
  LangSlot (*MakeInt)(int64_t val);
  LangSlot (*MakeFloat)(double val);
  LangSlot (*MakeBool)(int val);
  LangSlot (*MakeString)(const char *str);
  LangSlot (*MakeVoid)(void);

  // Create container objects (list/dict/set)
  LangSlot (*MakeList)(LangModuleApi *api);
  LangSlot (*MakeDict)(LangModuleApi *api);
  LangSlot (*MakeSet)(LangModuleApi *api);

  // Create a lazy, callback-driven iterator consumable by for-in (SPEC
  // iterator semantics for fs.walk / re.findIter / file f.iter). The module
  // owns nativeCtx; the VM invokes next once per element (out filled with the
  // produced value; return false when exhausted) and invokes destroy exactly
  // once when the iterator object is garbage collected. Contract: values
  // produced by next must be freshly created GC objects or value slots —
  // nativeCtx must NOT hold GC references (the VM does not trace through it).
  LangSlot (*MakeNativeIterator)(LangModuleApi *api, void *nativeCtx, bool (*next)(void *nativeCtx, LangSlot *out),
                                 void (*destroy)(void *nativeCtx));

  // Container manipulation
  void (*ListAppend)(LangModuleApi *api, LangSlot *list, LangSlot elem);
  void (*DictPut)(LangModuleApi *api, LangSlot *dict, LangSlot key, LangSlot val);
  void (*SetAdd)(LangModuleApi *api, LangSlot *set, LangSlot elem);

  // Coroutine yield for I/O blocking (Go-style automatic yield).
  // Call from a native function when it needs to wait for I/O.
  // ioContext: opaque pointer saved for resume — native func can store state here.
  // Returns: 0 on first call (yield happened), 1 on resume (I/O ready).
  // On first call: native func should save state in ioContext and return MakeVoid().
  // On resume: the native func is re-called, and api->resumeContext contains
  //   the previously saved ioContext. The func should check this to continue.
  // Note: ioContext is stored as a raw pointer. If it is heap-allocated and
  //   would leak when the coroutine is abandoned in CORO_WAITING at process
  //   exit, use CoroBlockWithCleanup instead.
  int (*CoroBlock)(LangModuleApi *api, void *ioContext);

  // Like CoroBlock, but pairs ioContext with a per-call cleanup function. The
  // VM stores (ctx, cleanup) and invokes cleanup(ctx) on shutdown if the
  // coroutine is abandoned in CORO_WAITING state. Use this when ioContext is
  // heap-allocated and owned by the module (otherwise it leaks at process
  // exit). Modules that only borrow ioContext (no alloc) can use CoroBlock.
  int (*CoroBlockWithCleanup)(LangModuleApi *api, void *ioContext, void (*cleanup)(void *ctx));

  // Like CoroBlockWithCleanup, plus a cancel-time hook: abandon runs when
  // the parked coroutine is cancelled (the resume will never come), letting
  // the module cancel its wake sources (timers / fd watchers) and drop its
  // park reference immediately. Runs on any thread; must not throw. Pass
  // nullptr when the module cannot safely release mid-run (the shutdown
  // cleanup then applies, and the context stays alive until then). The
  // entry is consumed either way - it is never reinterpreted as a resume
  // context by a later native call.
  int (*CoroBlockWithCleanup2)(LangModuleApi *api, void *ioContext, void (*cleanup)(void *ctx),
                               void (*abandon)(void *ctx));

  // Process-wide VM teardown latch for detached background threads: a
  // module's bg thread (async connect, DNS, work-queue completion) outlives
  // the VM and must not dereference the api struct or post to the event
  // loop after destruction began. Capture this pointer into the task at
  // submit time (the function itself is always safe to call - it ignores
  // its argument); a true return means "do not touch anything VM-owned".
  bool (*IsVmShuttingDown)(LangModuleApi *api);

  // === Event loop integration (OPTIONAL — only registered by native modules like net.so) ===
  // All default to nullptr in PopulateModuleApi. Only set during LangModuleInit.
  // If never set, VM has zero net-related behavior.

  // Register a blocking pump function. When all coroutines are I/O-waiting,
  // RunCoroUntilDone calls this function instead of throwing a stall error.
  // The pump should block until at least one coroutine resumes (e.g., run hloop
  // until an I/O callback fires and calls CoroUnblock).
  void (*RegisterBlockingPump)(LangModuleApi *api, void (*pump)(void *ctx), void *ctx);

  // Unblock(Resume) a coroutine from I/O-waiting state.
  // Called inside the blocking pump when an I/O event completes.
  // Sets hf->state = CORO_READY, adds hf back to readyQueue_.
  // Returns 0 when the wakeup was delivered, 1 when it was REJECTED as a
  // foreign/stale wakeup: the coroutine is not in CORO_WAITING, or its
  // pending native wait (coroNativeContext) does not match ioContext (it is
  // parked on a different wait, e.g. an inner cooperative-stdout park inside
  // a callback invoked by an earlier resume). A rejected wakeup MUST be
  // re-posted by the module (or dropped when the operation is known
  // finished) - otherwise the chunk/event it announces is lost.
  int (*CoroUnblock)(LangModuleApi *api, void *hf, void *ioContext);

  // Frame-pointer-free wake: unblock every coroutine whose registered native
  // park (CoroBlockWithCleanup) holds ioContext. Use this instead of caching
  // a frame pointer in module memory when the wake fires long after the park
  // (close vs parked recv): a cached frame pointer has no lifetime guarantee
  // once the parked coroutine resumed and completed. The close path stages
  // its completion marker on the context FIRST, then calls this - a park
  // that is not yet registered observes the marker via its own post-park
  // check. Requires the park to have used CoroBlockWithCleanup.
  int (*CoroUnblockByContext)(LangModuleApi *api, void *ioContext);

  // Object attribute access (for creating connection objects with methods)
  LangSlot (*GetAttr)(LangModuleApi *api, void *obj, const char *attrName);
  void (*SetAttr)(LangModuleApi *api, void *obj, const char *attrName, LangSlot val);

  // Register a native function as a method on an arbitrary object.
  // Similar to RegisterFunction but for any object, not just the module namespace.
  // When called as obj.method(args...), api->namespaceObj is set to obj.
  void (*RegisterObjectMethod)(LangModuleApi *api, void *obj, const char *name, LangNativeFunc func, int argCount);

  // Dict iteration — calls callback for each key-value pair in a dict object.
  // Callback receives (api, key, value, userCtx) for each entry. Return 0 to continue, non-zero to stop.
  void (*DictIter)(LangModuleApi *api, LangSlot *dict,
                   int (*callback)(LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx), void *userCtx);

  // Opaque VM pointer (for future extensions)
  void *vm;

  // Module namespace Object being populated
  void *namespaceObj;

  // Current coroutine HeapFrame (nullptr if not in coroutine context)
  void *heapFrame;

  // Resume context: set by VM on coroutine resume (nullptr on first call)
  void *resumeContext;

  // Create a plain object (no array/dict/set data).
  // The returned object has an empty attrs map. Use SetAttr to add attributes.
  LangSlot (*MakeObject)(LangModuleApi *api);

  // Create an opaque pointer slot — stores a raw void* without GC management.
  LangSlot (*MakePtr)(void *ptr);

  // List iteration — calls callback for each element in a list/array object.
  // Callback receives (api, elem, userCtx) for each entry. Return 0 to continue, non-zero to stop.
  void (*ListIter)(LangModuleApi *api, LangSlot *list,
                   int (*callback)(LangModuleApi *api, LangSlot *elem, void *userCtx), void *userCtx);

  // Set iteration — calls callback for each element in a set object.
  // Callback receives (api, elem, userCtx) for each entry. Return 0 to continue, non-zero to stop.
  void (*SetIter)(LangModuleApi *api, LangSlot *set, int (*callback)(LangModuleApi *api, LangSlot *elem, void *userCtx),
                  void *userCtx);

  // Create a function reference from a LangSlot obtained from arguments.
  // Returns a new LangSlot with type LANG_SLOT_FUNCTION.
  // The reference remains valid until freed.
  LangSlot (*MakeFunction)(LangModuleApi *api, LangSlot funcSlot);

  // Call an ALang function and return its result.
  // 'func' must be a LANG_SLOT_FUNCTION obtained from MakeFunction.
  // 'args' is an array of LangSlot arguments.
  // Must be called on the main VM thread (not from libhv worker threads).
  LangSlot (*CallFunction)(LangModuleApi *api, LangSlot func, LangSlot *args, int argc);

  // Free a function reference created by MakeFunction.
  void (*FreeFunction)(LangModuleApi *api, LangSlot func);

  // Report an error from a native function.
  // Throws a catchable RuntimeError with the current source location.
  void (*ThrowError)(LangModuleApi *api, const char *msg);

  // Report a typed error from a native function.
  // Throws a catchable exception with className set to typeName (e.g.
  // "FileNotFoundError", "DnsError"), carrying the current source location.
  // The exception supports MRO-based catch matching (catch e : FileNotFoundError).
  void (*ThrowTypedError)(LangModuleApi *api, const char *typeName, const char *msg);

  // === lang::EventLoop integration (set by VM, always available) ===
  // Modules use these to post completions and add timers for CoroBlock resume.
  // No dlsym needed — the VM sets these during PopulateModuleApi.

  // Get the default lang::EventLoop instance (always non-null after VM init)
  void *(*GetEventLoop)(void);

  // Post a callback into the event loop (thread-safe). Fires inside RunEventLoop.
  void (*PostEventLoopCallback)(void *loop, void (*callback)(void *ctx), void *ctx);

  // Add a one-shot timer (returns handle for DelEventLoopTimer)
  void *(*AddEventLoopTimer)(void *loop, uint32_t delayMs, void (*cb)(void *ctx, int, uint32_t), void *ctx);

  // Delete a previously added timer
  void (*DelEventLoopTimer)(void *loop, void *handle);

  // Stop the event loop so blocking pump returns to RunCoroUntilDone
  void (*StopEventLoop)(void *loop);

  // Watch a file descriptor on the event loop (must be non-blocking)
  // events: bitmask of kEventRead/kEventWrite/kEventError
  int (*WatchFd)(void *loop, int fd, uint32_t events, void (*cb)(void *ctx, int fd, uint32_t events), void *ctx);

  // Unwatch a previously watched file descriptor
  void (*UnwatchFd)(void *loop, int fd);

  // === Trace hook API (for sys.setTrace / debug module) ===
  // Install or clear a trace hook function. When active, the VM calls
  // the hook at call/line/return/exception events.
  // Pass a LANG_SLOT_FUNCTION to install, or LANG_SLOT_VOID to clear.
  void (*SetTraceHook)(struct LangModuleApi *api, LangSlot func);
  // Get the currently installed trace hook (LANG_SLOT_FUNCTION or LANG_SLOT_VOID).
  LangSlot (*GetTraceHook)(struct LangModuleApi *api);

  // === Debug module API (for breakpoint, stepping, frame inspection) ===
  // Set breakpoint at file:line (adds to VM breakpoint table)
  void (*SetBreakPoint)(struct LangModuleApi *api, const char *filename, int lineno);
  // Remove breakpoint at file:line
  void (*ClearBreakPoint)(struct LangModuleApi *api, const char *filename, int lineno);
  // Remove all breakpoints
  void (*ClearAllBreakPoints)(struct LangModuleApi *api);
  // Get number of active breakpoints
  int (*GetBreakPointCount)(struct LangModuleApi *api);
  // Get breakpoint at index (returns LANG_SLOT_OBJECT dict with "file" and "lineno" keys)
  LangSlot (*GetBreakPointAt)(struct LangModuleApi *api, int index);
  // Get current frame depth (call stack size)
  int (*GetFrameDepth)(struct LangModuleApi *api);
  // Get paused frame depth (frame depth at breakpoint/step trigger, excluding callback frames)
  int (*GetPausedFrameDepth)(struct LangModuleApi *api);
  // Get frame info dict at depth (contains filename, lineno, codeName, codeType, locals dict)
  LangSlot (*GetFrameInfo)(struct LangModuleApi *api, int depth);
  // Evaluate expression string in context of frame at depth
  LangSlot (*EvalInFrame)(struct LangModuleApi *api, int depth, const char *expr);
  // Set debug stepping mode: 0=continue, 1=step into, 2=step over
  void (*SetDebugStepMode)(struct LangModuleApi *api, int mode);
  // Set the debug callback function (called when breakpoint/step triggers)
  // Pass LANG_SLOT_FUNCTION to install, LANG_SLOT_VOID to clear.
  void (*SetDebugCallback)(struct LangModuleApi *api, LangSlot func);
  // Get the currently installed debug callback
  LangSlot (*GetDebugCallback)(struct LangModuleApi *api);

  // Get script argv as a list (argv[0] = script filename, argv[1..] = script options)
  LangSlot (*GetScriptArgv)(LangModuleApi *api);
  // Get script named opts as a dict (--key value / --key=value pairs)
  LangSlot (*GetScriptOpts)(LangModuleApi *api);

  // Retain an object returned by CallFunction to prevent GC from collecting it.
  // CallFunction returns a LangSlot whose underlying GC object has refcount=1
  // (a caller-owned ref added by ConvertVmSlotToLangSlot) AND is registered
  // in a thread-local retainer set used as a GC trace root, so the object is
  // safe to use immediately without calling RetainObject.
  //
  // RetainObject/ReleaseObject provide balanced reference management:
  //   - For an object that is NOT from CallFunction (e.g., MakeObject held
  //     across GC sweeps): RetainObject adds a ref via GcRef, ReleaseObject
  //     removes it via GcUnref. Standard add/remove pattern.
  //   - For a CallFunction result: the object is already in the retainer
  //     set (registered by CallFunction), so RetainObject is a no-op
  //     (insert returns false, no GcRef). ReleaseObject removes the object
  //     from the retainer set AND calls GcUnref once, releasing the
  //     caller-owned ref that ConvertVmSlotToLangSlot added. After
  //     ReleaseObject, result.value.objVal MUST NOT be dereferenced again
  //     — the underlying object may be freed immediately (refcount=0) or
  //     collected by the next GC sweep.
  // Pass LANG_SLOT_OBJECT to retain, other types are no-ops.
  void (*RetainObject)(LangModuleApi *api, void *objPtr);
  // Release a previously retained object. Safe to call on objects that were
  // not retained (no-op if the object is not in the retainer set).
  void (*ReleaseObject)(LangModuleApi *api, void *objPtr);

  // === Coroutine native-context cleanup ===
  // No-op. Cleanup for a coroutine native context is supplied per-call to
  // CoroBlockWithCleanup instead of being registered globally here.
  void (*RegisterCoroContextCleanup)(LangModuleApi *api, void (*cleanup)(void *ctx));

  // Process currently-posted event loop callbacks without blocking. Appended
  // at the struct tail so it does not shift the offset of any existing member
  // (keeps the module ABI stable).
  // Modules use this to collect orphaned wakeups after completing an async
  // operation (e.g. a stream whose final wakeup was posted around the same
  // time the completion resumed and stopped the loop).
  void (*ProcessPosts)(void *loop);

  // Run an ALang function to completion as a fresh child coroutine and return
  // its result. Unlike CallFunction (which executes on the caller's stack with
  // a local dispatch loop and cannot handle coroutine yields), this spawns a
  // dedicated HeapFrame coroutine and drives it with RunCoroUntilDone, so the
  // function may use async I/O (blocking natives like fs.readFile) that yields
  // and resumes through the event loop.
  // 'func' must be a LANG_SLOT_FUNCTION obtained from MakeFunction.
  // 'args' is an array of LangSlot arguments.
  // Must be called on the main VM thread (not from libhv worker threads).
  // Appended at the struct tail so it does not shift the offset of any
  // existing member (keeps the module ABI stable).
  LangSlot (*RunFunctionToCompletion)(LangModuleApi *api, LangSlot func, LangSlot *args, int argc);
  // Spawn a child coroutine on the parallel scheduler (v3). The completion
  // callback fires exactly once at CORO_DONE with the result slot; 'faulted'
  // is true when the coroutine ended with an uncaught exception (the result
  // slot is then meaningless and must not be used as a value).
  LangSlot (*SpawnFunctionCoro)(LangModuleApi *api, LangSlot func, LangSlot *args, int argc, void *onCompleteCtx,
                                void (*onComplete)(void *ctx, LangSlot *result, bool faulted));

  // Create a bytes slot from raw data (may contain embedded NULs).
  // data is copied into a LangBytesBuffer; the VM frees it when converting.
  // Appended at the struct tail so it does not shift the offset of any
  // existing member (keeps the module ABI stable).
  LangSlot (*MakeBytes)(LangModuleApi *api, const char *data, size_t len);

  // Register a native function as a method on an arbitrary object, WITH
  // parameter names (enables keyword arguments at call sites).
  // Appended at the struct tail so it does not shift the offset of any
  // existing member (keeps the module ABI stable).
  void (*RegisterObjectMethodN)(LangModuleApi *api, void *obj, const char *name, LangNativeFunc func, int argCount,
                                const char *const *argNames);

  // Report a typed error with extension attributes (e.g. OSError .path/.errno,
  // JSONDecodeError .position/.line/.col). attrNames/attrValues are parallel
  // arrays of length attrCount; each value's LangSlot type determines the
  // exposed attribute type (INT -> int, FLOAT -> float, STRING -> str).
  // Appended at the struct tail so adding it does NOT shift the offset of any
  // existing member (keeps the module ABI stable).
  void (*ThrowTypedErrorEx)(LangModuleApi *api, const char *typeName, const char *msg, const char *const *attrNames,
                            const LangSlot *attrValues, int attrCount);

  // Introspect a plain object's container kind so native modules can tell an
  // EMPTY list from an EMPTY dict/set (iteration callbacks report zero for all).
  // Returns: 0 = plain object, 1 = array/list, 2 = dict, 3 = set.
  // Appended at the struct tail so adding it does NOT shift the offset of any
  // existing member (keeps the module ABI stable).
  int (*GetContainerKind)(LangModuleApi *api, void *obj);

  // Return a list of loaded module names (for sys.modules()). Appended at
  // the struct tail so it does not shift the offset of any existing member
  // (keeps the module ABI stable).
  LangSlot (*GetLoadedModules)(LangModuleApi *api);

  // Look up `funcName` in module `moduleName`'s namespace and call it with
  // the given positional args. Returns the result, or a void slot if the
  // module/function is not found (callers that need a typed error should
  // detect the void and throw via ThrowTypedError). Appended at the struct
  // tail so it does not shift the offset of any existing member (keeps the
  // module ABI stable).
  LangSlot (*CallModuleFunction)(LangModuleApi *api, const char *moduleName, const char *funcName, LangSlot *args,
                                 int argc);

  // Return the current coroutine id (0 when not running inside a coroutine).
  // For log correlation across coroutines. Appended at the struct tail so it
  // does not shift the offset of any existing member (keeps the module ABI
  // stable).
  uint64_t (*GetCoroutineId)(void);

  // Return a per-process-stable thread id for log correlation. Appended at
  // the struct tail so it does not shift the offset of any existing member
  // (keeps the module ABI stable).
  uint64_t (*GetThreadId)(void);

  // Console window resize hook (Windows SIGWINCH equivalent). The VM drains
  // console input records on its stdin paths and would discard a
  // WINDOW_BUFFER_SIZE_EVENT there as a non-character record. Modules that
  // surface resize events register a callback so the drained record reaches
  // them instead of being lost: the VM invokes cb(ctx) on the VM thread when
  // such a record is consumed. Coalescing is the receiver's job (a resize
  // storm must collapse into one wake). Pass cb == nullptr to unregister.
  // Never fires on POSIX (SIGWINCH arrives through the kernel); the entry is
  // populated there too but stays inert. Appended at the struct tail so it
  // does not shift the offset of any existing member (keeps the module ABI
  // stable).
  void (*SetWindowResizeHook)(LangModuleApi *api, void (*cb)(void *ctx), void *ctx);

  // Status-form error reporting (SPEC 22.10): report a failure WITHOUT a
  // C++ exception crossing the module boundary. A native function stores a
  // pending error here and returns normally (the return value is
  // discarded); the VM raises the equivalent typed exception at the call
  // boundary, inside its own frames - usable from pure C modules or modules
  // built with a toolchain whose exception ABI differs from the VM's.
  // typeName may be nullptr (plain RuntimeError shape, same as ThrowError).
  // The strings are read once at the call boundary and must stay valid
  // until the native function returns (string literals qualify). The slot
  // is per invocation: reset before every native call, consumed only when
  // the call completes - do not combine with CoroBlock (a yielded call
  // discards the slot; the re-dispatched invocation reports again).
  void (*SetPendingError)(LangModuleApi *api, const char *typeName, const char *msg);

  // Internal bookkeeping for SetPendingError: the per-invocation pending
  // error, consumed by the VM at the native-call boundary. Never read or
  // write these from module code.
  const char *pendingErrorTypeName;
  const char *pendingErrorMsg;

  // === GC safepoint native-wait protocol ===
  // Wrap a long BLOCKING syscall executed inline on an executor thread (no
  // coroutine park available): BeginNativeWait registers the calling executor
  // as quiescent - it counts toward the GC safepoint quorum while blocked, so
  // a barrier round requested during the wait proceeds without it - and
  // EndNativeWait releases the registration, first draining any GC round that
  // ran or was requested while the thread was blocked. CONTRACT: the wrapped
  // region must not touch the GC heap (pure syscall wait only - the blocking
  // call itself and non-GC buffer shuffling; build results after End).
  // Calls from non-executor threads (work queues, module unit tests,
  // embedders without a scheduler) and from the collecting thread itself are
  // transparent no-ops.
  void (*BeginNativeWait)(struct LangModuleApi *api);
  void (*EndNativeWait)(struct LangModuleApi *api);

  // Load a native module by name if it is not cached yet (no-op on a cache
  // hit), so a module can depend on another module without the user
  // importing it first (e.g. http Response.json() -> json.parse). Throws a
  // catchable ImportError when the module cannot be loaded. Appended at the
  // struct tail so it does not shift the offset of any existing member
  // (keeps the module ABI stable).
  void (*EnsureNativeModuleLoaded)(LangModuleApi *api, const char *moduleName);

  // Store an object attribute WITHOUT consuming a Make*/argument handout
  // pin. The stored attribute slot takes its own GC reference (identical
  // storage semantics to SetAttr); the difference is on the value side:
  // SetAttr treats `val` as a pin-carrying slot (Make* handout or argument)
  // and releases that pin, so feeding it a raw borrow steals a reference
  // from the object's legitimate owners. Use this function when `val` is a
  // raw borrow the module does not own - e.g. a receiver handed back through
  // api->namespaceObj - and the attribute must keep it alive (m.re back-
  // reference). Appending a LANG_SLOT_VOID slot is a no-op. Appended at the
  // struct tail so it does not shift the offset of any existing member
  // (keeps the module ABI stable).
  void (*SetAttrBorrow)(LangModuleApi *api, void *objPtr, const char *attrName, LangSlot val);

  // Drop every staged early wake matching (heapFrame, ioContext) - the
  // revocation hook for freeing a coroutine wait context. A completion that
  // arrived while the coroutine was RUNNING mid-native is staged in the VM
  // with the raw context pointer; once the module frees that context, a
  // replay against a future wait whose context reuses the address would
  // deliver freed memory as resumeContext. Call this BEFORE freeing the
  // context (the coroutine frame pointer the module parked with, plus the
  // context pointer itself). Unclaimed completions re-arm by module protocol
  // (re-post on rejection) or are intentionally dropped (the wait is over).
  // Appended at the struct tail so it does not shift the offset of any
  // existing member (keeps the module ABI stable).
  void (*CancelStagedNativeWake)(LangModuleApi *api, void *heapFrame, void *ioContext);

  // Capability-gate signal query (execution governance): 0 = the operation
  // may proceed; 1 = the 'signal' capability is required (--allow-signal);
  // 2 = the signal is protected (termination/forensics kill switch) and can
  // never be re-armed or waited on while the gate is on. 0 whenever the
  // gate is disabled. Appended at the struct tail so it does not shift the
  // offset of any existing member (keeps the module ABI stable).
  int (*CapabilitySignalGateDenied)(LangModuleApi *api, const char *signalName);
};

// ---------- Module entry point ----------
// Each .so must export this symbol. Called once on dlopen.
// The module should call api->RegisterFunction() for each function it provides.
// Return 0 on success, non-zero on failure.
AL_API int LangModuleInit(LangModuleApi *api);

// Spawn a child coroutine running `func(args...)` on the parallel scheduler.
// onCompleteCtx/onComplete: invoked exactly once at coroutine completion with
// the result slot (may be nullptr). Returns the coroutine handle slot.
typedef LangSlot (*LangSpawnFunctionCoro)(LangModuleApi *api, LangSlot func, LangSlot *args, int argc,
                                          void *onCompleteCtx,
                                          void (*onComplete)(void *ctx, LangSlot *result, bool faulted));

// ---------- API version ----------
// 4: LangSlot grew the strLen tail field (length-aware string staging for
// native-call args) - a layout change, bumps per the version rule.
#define LANG_MODULE_API_VERSION 1

#ifdef __cplusplus
}
#endif

#endif  // __LANG_MODULE_H__
