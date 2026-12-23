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

// Event loop event flags (for LangLoopFdOpts events)
#define LANG_EVENT_READ 0x001
#define LANG_EVENT_WRITE 0x004

// Container kind codes shared by NewContainer and ContainerKind.
#define LANG_CONTAINER_NONE 0
#define LANG_CONTAINER_LIST 1
#define LANG_CONTAINER_DICT 2
#define LANG_CONTAINER_SET 3

// Read flags for Get and Iter. LANG_READ_HAND_OUT (0) treats the produced
// value as handed to ALang code: the read event fires and the container's
// observers propagate to a child container value. LANG_READ_CONSUME fires
// the read event only (no observer propagation) - for a value consumed
// internally instead of surfaced.
#define LANG_READ_HAND_OUT 0
#define LANG_READ_CONSUME 0x1

// Write flags for Set. LANG_SET_APPEND gives list append semantics (the
// key is ignored). Storing never consumes the caller's reference: the
// container takes its own reference and the caller's borrow stays valid
// until the call ends.
#define LANG_SET_PUT 0
#define LANG_SET_APPEND 0x1

// Status codes for the fallible table entries. A fallible entry returns one
// of these and delivers its result through an out parameter; LANG_OK means
// the out parameter is filled. Entries whose only failure mode is a pending
// ALang exception keep their C++-throw channel until the error-channel stage
// replaces it, so LANG_EXCEPTION_PENDING is reserved for the entries that
// already report through the pending-error state.
typedef enum LangStatus {
  LANG_OK = 0,
  LANG_INVALID_ARG = 1,
  LANG_TYPE_ERROR = 2,
  LANG_ERROR = 3,
  LANG_EXCEPTION_PENDING = 4
} LangStatus;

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
  // NULs (ALang strings are length-carried). The VM records the true byte
  // length when staging native-call arguments, and MakeString records the
  // len it is given. A zero length with a non-NULL strVal means
  // NUL-terminated text - consumers fall back to strlen (same convention as
  // the compiler's Constant::strLen). Read it with LangSlotStrLen below;
  // authoritative only on slots produced by the VM (staged argument slots
  // and MakeString results - modules hand-building LANG_SLOT_STRING slots
  // keep strLen at 0 and the strlen fallback applies).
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

// ---------- Error report ----------
// Length-prefixed description of one error report, passed to RaiseError and
// filled by PendingError. structSize must be set by the caller (the VM
// reads only the fields the size covers, so future fields can be appended
// without breaking older modules). typeName may be nullptr for the plain
// RuntimeError shape. attrNames/attrValues are parallel arrays of length
// attrCount; each value's LangSlot type determines the exposed attribute
// type (INT -> int, FLOAT -> float, STRING -> str). Strings handed to
// RaiseError are copied at call time (transient locals qualify); strings
// filled by PendingError are VM-held copies that stay readable until the
// next PendingError call or VM call entry on the same thread.
typedef struct LangErrorInfo {
  size_t structSize;
  const char *typeName;
  const char *msg;
  const char *const *attrNames;
  const LangSlot *attrValues;
  int attrCount;
} LangErrorInfo;

// ---------- ALang function reference (opaque to native modules) ----------
// The VM-internal representation behind every LANG_SLOT_FUNCTION handout
// (arguments, Call results, GetExport). Native modules only carry the
// pointer inside the slot and never dereference it; Retain/Release manage
// the reference.
typedef struct LangFuncRef LangFuncRef;

// ---------- Native function signature ----------
// Receives: api pointer, the data pointer bound at registration (NewFunction
// or the LangFunctionReg row), the read-only argument array, argument count.
// Returns a LangSlot value.
typedef LangSlot (*LangNativeFunc)(struct LangModuleApi *api, void *data, const LangSlot *args, int argc);

// ---------- Function registration table ----------
// One row per module-level function. A table ends with a row whose name is
// nullptr. data is the context pointer handed to the function as its data
// argument on every call (module-local state reaches the function through
// this pointer instead of globals); pass nullptr when the function needs no
// context. argNames is an array of argCount C-strings in declaration order
// and enables keyword arguments at call sites; pass nullptr when the
// function takes no named parameters. The name and argument-name strings
// are copied while RegisterFunctions runs, so they only need to stay valid
// for that call (string literals and static arrays always qualify).
typedef struct LangFunctionReg {
  const char *name;
  LangNativeFunc func;
  void *data;
  int argCount;
  const char *const *argNames;
} LangFunctionReg;

// ---------- Domain tables ----------
// The core table (LangModuleApi) is frozen. New capability is expressed with
// flags and option structs first, then by appending entries to a domain
// table. Every domain table starts with structSize, the number of bytes the
// VM that built the table filled in. A module built against a newer header
// than the VM compares structSize with the size of its own table type and
// refuses to load when the VM's table is shorter, instead of reading
// entries the VM never set.

// First member of every domain table. LangTableReady casts a table pointer
// to it for the structSize check below; the cast is safe because structSize
// is the first member of every domain table.
typedef struct LangTableHead {
  size_t structSize;
} LangTableHead;

// Check that the VM filled at least `expected` bytes of a domain table the
// module is about to use. A module built against a newer header calls this
// in its init for every table it touches and refuses to load when it fails,
// instead of reading entries an older VM never set:
//
//   if (!LangTableReady(api->Vm(api), sizeof(LangVmApi))) { return 1; }
//
// Pass exactly sizeof(<the table type the module was built against>).
static inline int LangTableReady(const void *table, size_t expected) {
  return table != 0 && ((const LangTableHead *)table)->structSize >= expected;
}

// ---------- Native coroutine park / wake ----------
// Park results, reported through Park's `resumed` out parameter when
// LANG_OK is returned.
#define LANG_PARKED 0
#define LANG_RESUMED 1
// Wake results, reported through Wake's `delivered` out parameter when
// LANG_OK is returned.
#define LANG_WAKE_DELIVERED 0
#define LANG_WAKE_REJECTED 1

// Park release reasons, delivered through LangParkInfo::reason.
#define LANG_PARK_RELEASE_CANCEL 1   /* the wake will never come (coroutine cancelled) */
#define LANG_PARK_RELEASE_SHUTDOWN 2 /* VM teardown reached a coroutine still parked */

// Information handed to the Park release callbacks. Grows at the end: a
// newer VM appends fields, an older module reads only what it knows.
typedef struct LangParkInfo {
  size_t structSize;
  void *ctx;       /* the ioContext the module parked with */
  uint32_t reason; /* LANG_PARK_RELEASE_* */
  uint32_t flags;  /* reserved, 0 */
} LangParkInfo;

typedef struct LangParkOpts {
  size_t structSize;
  void *ioContext; /* opaque wait context, handed back through ResumeContext on the re-dispatch */
  void (*cleanup)(struct LangModuleApi *api, const LangParkInfo *info); /* may be nullptr: borrowed context */
  void (*abandon)(struct LangModuleApi *api, const LangParkInfo *info); /* may be nullptr: keep until shutdown */
  uint32_t flags;                                                       /* reserved, pass 0 */
  uint32_t reserved;
} LangParkOpts;

typedef struct LangWakeOpts {
  size_t structSize;
  void *frame; /* Frame()'s coroutine handle, or nullptr to wake every coroutine parked on ioContext */
  void *ioContext;
  uint32_t flags; /* reserved, pass 0 */
  uint32_t reserved;
} LangWakeOpts;

// Coroutine state of the native call in progress, and the park/wake entries
// for native functions that wait on I/O.
typedef struct LangCoroApi {
  size_t structSize;

  // HeapFrame of the coroutine running the current native call, or nullptr
  // outside a coroutine context.
  void *(*Frame)(struct LangModuleApi *api);

  // Context pointer the parked call saved with the block entry. It is set
  // only when the native call is re-dispatched after its wait completed
  // (nullptr on the first dispatch): a native function checks it to tell
  // the resume branch from the first branch.
  void *(*ResumeContext)(struct LangModuleApi *api);

  // Replace the resume context of the current native call. A function that
  // handles a resume and then parks again in the same invocation clears it
  // first (pass nullptr): Park treats a set resume context as the resume of
  // the earlier wait and returns without parking.
  void (*SetResumeContext)(struct LangModuleApi *api, void *ioContext);

  // Park the calling coroutine until an I/O completion resumes it
  // (Go-style automatic yield). Call from a native function when it needs to
  // wait for I/O. opts->ioContext: opaque pointer saved for resume - the
  // native func stores its state there and reads it back through
  // ResumeContext on the re-dispatch.
  //
  // Results (LangStatus + *resumed): LANG_OK with LANG_PARKED - the yield
  // happened; save the state in ioContext and return promptly (MakeVoid).
  // LANG_OK with LANG_RESUMED - the wait completed; the re-dispatched call
  // takes the resume branch. LANG_EXCEPTION_PENDING - a park inside a nested
  // native call was refused: a catchable RuntimeError is pending and the VM
  // raises it at the call boundary. LANG_INVALID_ARG - opts is shorter than
  // the VM knows or opts->flags != 0. Outside a coroutine context, or with a
  // resume context already set, the entry returns LANG_OK with LANG_RESUMED
  // without parking (the caller proceeds on its resume branch).
  //
  // Release callbacks (both may be nullptr), each receiving the api captured
  // at Park time and a LangParkInfo whose ctx is opts->ioContext:
  // cleanup - VM shutdown with the coroutine still parked in CORO_WAITING;
  // use it whenever ioContext is heap-allocated and owned by the module
  // (otherwise it leaks at process exit). abandon - the parked coroutine was
  // cancelled and the wake will never come; cancel the module's wake sources
  // (timers / fd watchers) and drop the park reference immediately. It runs
  // on any thread and must not throw. When abandon is nullptr the binding
  // stays registered until shutdown and cleanup applies then - for a context
  // the module cannot safely release mid-run.
  LangStatus (*Park)(struct LangModuleApi *api, const LangParkOpts *opts, int *resumed);

  // Wake the coroutine(s) waiting on a completed I/O operation, called from
  // an event-loop or completion callback. opts->frame selects one coroutine
  // (the Frame() handle stored at park time); opts->frame == nullptr wakes
  // every coroutine parked on opts->ioContext - use the frame-free form when
  // the wake fires long after the park (close vs parked recv), since a
  // cached frame pointer has no lifetime guarantee once the parked coroutine
  // resumed and completed. The close path stages its completion marker on
  // the context FIRST, then calls Wake - a park that is not yet registered
  // observes the marker via its own post-park check.
  //
  // LANG_OK with *delivered = LANG_WAKE_DELIVERED when the coroutine was
  // readied; LANG_WAKE_REJECTED when the wake was foreign/stale: the
  // coroutine is not in CORO_WAITING, or its pending native wait does not
  // match ioContext (it is parked on a different wait, e.g. an inner
  // cooperative-stdout park inside a callback invoked by an earlier resume).
  // A rejected wakeup MUST be re-posted by the module (or dropped when the
  // operation is known finished) - otherwise the chunk/event it announces is
  // lost. LANG_INVALID_ARG when opts->ioContext is nullptr or opts is
  // shorter than the VM knows.
  LangStatus (*Wake)(struct LangModuleApi *api, const LangWakeOpts *opts, int *delivered);

  // Drop every staged early wake matching (frame, ioContext) - the
  // revocation hook for freeing a coroutine wait context. A completion that
  // arrived while the coroutine was RUNNING mid-native is staged in the VM
  // with the raw context pointer; once the module frees that context, a
  // replay against a future wait whose context reuses the address would
  // deliver freed memory as the resume context. Call this BEFORE freeing the
  // context. LANG_INVALID_ARG when frame or ioContext is nullptr.
  LangStatus (*CancelWake)(struct LangModuleApi *api, void *frame, void *ioContext);
} LangCoroApi;

// Breakpoints, stepping, frame inspection and the trace hook.
typedef struct LangDebugApi {
  size_t structSize;

  // Install or clear the trace hook function (sys.setTrace). When active,
  // the VM calls the hook at call/line/return/exception events.
  // Pass a LANG_SLOT_FUNCTION to install, or LANG_SLOT_VOID to clear.
  void (*SetTraceHook)(struct LangModuleApi *api, LangSlot func);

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
} LangDebugApi;

// Script environment, thread identity and the native-wait bracket of the
// running VM.
// ---------- Native data wrapped on an object ----------
// Wrap attaches module-owned native memory to an object created with
// NewContainer. The association is keyed by (object, tag): one object can
// carry several payloads under different tags, and a second Wrap with the
// same (object, tag) pair is LANG_INVALID_ARG. The payload is not traced by
// the GC; when it references GC values the module holds them with Retain and
// releases them in finalize. finalize runs exactly once per binding - on the
// refcount-zero destroy path, on the cycle/sweep free path, or at VM
// teardown for an object still alive - and RemoveWrap detaches a binding
// without running finalize, which is how an explicit close takes the pointer
// back before freeing it. Inside finalize only the value constructors and
// Release may be used; Call, Park and Retain on the dying object are
// forbidden. The callback may run on any worker thread. The payload is never
// visible to ALang code: Unwrap requires the module's own tag, so a handle
// of one module passed to another module's function reports LANG_TYPE_ERROR
// instead of handing out a pointer.
typedef struct LangWrapInfo {
  size_t structSize;
  void *data;     /* the data bound at Wrap time */
  void *hint;     /* the hint bound at Wrap time */
  uint32_t flags; /* reserved, 0 */
  uint32_t reserved;
} LangWrapInfo;

// Finalize callback for a wrapped binding. Runs once per binding when the
// object dies (or at VM teardown); info->data and info->hint are the values
// bound at Wrap time.
typedef void (*LangWrapFinalize)(struct LangModuleApi *api, const LangWrapInfo *info);

typedef struct LangWrapOpts {
  size_t structSize;
  void *data;     /* module-owned native payload */
  uint64_t tag;   /* module-defined kind tag (a static's address or a hashed module-qualified name) */
  void *hint;     /* copied into the binding, handed back through info */
  uint32_t flags; /* reserved, pass 0 */
  uint32_t reserved;
  LangWrapFinalize finalize; /* may be nullptr: the binding then carries no destroy callback */
} LangWrapOpts;

typedef struct LangVmApi {
  size_t structSize;

  // Get script argv as a list (argv[0] = script filename, argv[1..] = script options)
  LangSlot (*GetScriptArgv)(struct LangModuleApi *api);
  // Get script named opts as a dict (--key value / --key=value pairs)
  LangSlot (*GetScriptOpts)(struct LangModuleApi *api);

  // Return the canonical entry directory of the running script as a fresh
  // string slot (the primary module search root, kept in sync with the
  // import resolver's search order); an empty string when unavailable.
  // sys.path() reports it as its first entry.
  LangSlot (*GetEntryDirectory)(struct LangModuleApi *api);

  // Return a list of loaded module names (for sys.modules()).
  LangSlot (*GetLoadedModules)(struct LangModuleApi *api);

  // Return the current coroutine id (0 when not running inside a coroutine).
  uint64_t (*GetCoroutineId)(LangModuleApi *api);

  // Return a per-process-stable thread id for log correlation.
  uint64_t (*GetThreadId)(LangModuleApi *api);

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

  // Console window resize hook (Windows SIGWINCH equivalent). The VM drains
  // console input records on its stdin paths and would discard a
  // WINDOW_BUFFER_SIZE_EVENT there as a non-character record. Modules that
  // surface resize events register a callback so the drained record reaches
  // them instead of being lost: the VM invokes cb(ctx) on the VM thread when
  // such a record is consumed. Coalescing is the receiver's job (a resize
  // storm must collapse into one wake). Pass cb == nullptr to unregister.
  // Never fires on POSIX (SIGWINCH arrives through the kernel); the entry is
  // populated there too but stays inert.
  void (*SetWindowResizeHook)(struct LangModuleApi *api, void (*cb)(void *ctx), void *ctx);

  // ---------- Native data on objects (LangWrapOpts / LangWrapInfo above) ----------
  // Bind opts->data to obj under opts->tag, replacing nothing: a binding for
  // (obj, opts->tag) that already exists yields LANG_INVALID_ARG (detach it
  // with RemoveWrap first). obj must be a container created by NewContainer
  // and opts->structSize must cover everything the VM knows, else
  // LANG_INVALID_ARG; opts->flags must be 0.
  LangStatus (*Wrap)(struct LangModuleApi *api, LangSlot obj, const LangWrapOpts *opts);
  // Deliver the data bound under tag through out. LANG_OK when the binding
  // exists; LANG_TYPE_ERROR when obj carries no binding under tag (also the
  // "not this module's handle" answer) or obj is not a container. No
  // exception is pending on LANG_TYPE_ERROR, so Unwrap doubles as a query.
  LangStatus (*Unwrap)(struct LangModuleApi *api, LangSlot obj, uint64_t tag, void **out);
  // Detach the binding under tag without running its finalize and deliver
  // the data through out: the explicit-close path takes the pointer back and
  // frees it itself. LANG_TYPE_ERROR when no binding exists under tag.
  LangStatus (*RemoveWrap)(struct LangModuleApi *api, LangSlot obj, uint64_t tag, void **out);

  // ---------- Verification runtime (deterministic execution / governance) ----------
  // Wall-clock nanoseconds since the Unix epoch from the VM's injected clock.
  int64_t (*WallNowNs)(struct LangModuleApi *api);
  // Monotonic nanoseconds from the VM's injected clock.
  int64_t (*MonotonicNowNs)(struct LangModuleApi *api);
  // Non-zero when the VM runs under a host-driven virtual clock.
  int (*IsVirtualClock)(struct LangModuleApi *api);
  // Next 64-bit random value from the VM-local generator.
  uint64_t (*NextRandomU64)(struct LangModuleApi *api);
  // Reseed the VM-local generator (math.seed).
  void (*SeedRandom)(struct LangModuleApi *api, uint64_t seed);
  // Configured verification temp/cache roots (empty string when unset);
  // the pointer stays valid for the VM lifetime.
  const char *(*GetTempRoot)(struct LangModuleApi *api);
  const char *(*GetCacheRoot)(struct LangModuleApi *api);
  // Emit a structured runtime event. detailsJson is a JSON object or null.
  void (*EmitEvent)(struct LangModuleApi *api, const char *type, const char *detailsJson);
  // Fault-injection probe: returns an errno-style positive error code when
  // the configured verification policy injects a failure for this operation
  // and target, 0 when the call should proceed.
  int (*FaultCheck)(struct LangModuleApi *api, const char *operation, const char *target);
  // Synchronous virtual-clock wait (only meaningful under a virtual clock):
  // blocks the calling thread until the host advances at least delayMs.
  void (*WaitVirtualMs)(struct LangModuleApi *api, uint64_t delayMs);
  // Managed child-process registry (spawn/pty supervision + os.kill reach).
  void (*RegisterManagedProcess)(struct LangModuleApi *api, long pid, long pgid);
  void (*UnregisterManagedProcess)(struct LangModuleApi *api, long pid);
  int (*IsManagedProcess)(struct LangModuleApi *api, long pid);
  // Non-zero when an enforcing capability policy governs the run (enabled,
  // not allow-all, doors not open). The os.kill target restrictions are
  // enforced at the native-call boundary; a module uses this flag only to
  // accept the process-group form for a managed child in that case.
  int (*IsGovernedRun)(struct LangModuleApi *api);
  // Whether a child process of this run may inherit the host environment
  // variable `name`: 1 to hand it down, 0 to withhold it. The verdict is the
  // env.read decision of an enforcing, denying policy; ungated, allow-all,
  // doors-open and audit runs hand down everything. Process creation calls
  // it for each inherited variable. It never audits or emits an event; a
  // lost permission broker still fails closed.
  int (*MayInheritEnv)(struct LangModuleApi *api, const char *name);
} LangVmApi;

// Handle kinds for LangLoopApi::Open. kind selects which option struct opts
// points at; every option struct starts with structSize so the VM can reject
// a struct shorter than what it knows.
#define LANG_LOOP_TIMER 1
#define LANG_LOOP_FD 2
#define LANG_LOOP_ACTIVITY 3

// One-shot timer options (LANG_LOOP_TIMER). cb fires once after delayMs on
// the event loop thread with the api pointer captured at Open time. The
// returned handle stays owned by the module until Close: closing a fired
// timer is allowed and just frees the handle, so a module context that
// stores a handle closes it when the context is destroyed (or earlier, to
// cancel a pending fire).
typedef struct LangLoopTimerOpts {
  size_t structSize;
  uint32_t delayMs;
  void (*cb)(struct LangModuleApi *api, void *ctx);
  void *ctx;
} LangLoopTimerOpts;

// File-descriptor watch options (LANG_LOOP_FD). The fd must be non-blocking.
// events is a bitmask of LANG_EVENT_READ/LANG_EVENT_WRITE. Several handles
// may watch the same fd; each callback receives the event mask the kernel
// reported (the union of the registered interests), so a handle that asked
// for one direction filters by its own flag when it needs to. cb runs on the
// event loop thread with the api pointer captured at Open time.
typedef struct LangLoopFdOpts {
  size_t structSize;
  int fd;
  uint32_t events;
  void (*cb)(struct LangModuleApi *api, void *ctx, int fd, uint32_t events);
  void *ctx;
} LangLoopFdOpts;

// Activity-source options (LANG_LOOP_ACTIVITY): registers a non-fd wakeup
// interest (a native watcher thread) so the idle-process pump does not
// declare the process wedged while the handle is open.
typedef struct LangLoopActivityOpts {
  size_t structSize;
} LangLoopActivityOpts;

// Event loop handles: timers, fd watches, activity sources, posted callbacks
// and the stop switch, all against the VM-default loop. Modules never hold a
// loop object; the entries read per-call state through the api pointer they
// are given. All callbacks run with the api pointer captured at Open/Post
// time; a callback may run after the VM began shutting down, so check
// IsVmShuttingDown first when it touches VM-owned state.
typedef struct LangLoopApi {
  size_t structSize;

  // Open a handle of the given kind (LANG_LOOP_TIMER, LANG_LOOP_FD or
  // LANG_LOOP_ACTIVITY) configured through the matching option struct.
  // Returns nullptr when kind is unknown, opts is shorter than the VM knows,
  // or the fd registration was refused.
  void *(*Open)(struct LangModuleApi *api, int kind, const void *opts);

  // Close a handle returned by Open and release it. For a pending timer this
  // cancels the fire; for an fd watch this removes the interest and
  // unregisters the fd from the loop when it was the last handle on it; for
  // an activity source this removes the wakeup interest. Closing a fired
  // one-shot timer is allowed and just frees the handle. Close(nullptr) is a
  // no-op.
  void (*Close)(struct LangModuleApi *api, void *handle);

  // Post a callback into the event loop (thread-safe). It fires inside the
  // loop run with the api pointer captured at Post time.
  void (*Post)(struct LangModuleApi *api, void (*cb)(struct LangModuleApi *api, void *ctx), void *ctx);

  // Process currently-posted callbacks without blocking. Modules use this
  // to collect orphaned wakeups after completing an async operation (e.g. a
  // stream whose final wakeup was posted around the same time the
  // completion resumed and stopped the loop).
  void (*RunOnce)(struct LangModuleApi *api);

  // Stop the event loop so blocking waits return to their drive loop.
  void (*Stop)(struct LangModuleApi *api);
} LangLoopApi;

// ---------- Module API struct ----------
// Passed to LangModuleInit. Contains function pointers for registering
// functions, creating values, driving coroutines, and querying execution
// governance, plus getters for the domain tables. Parameter convention: slots
// whose VM-side implementation needs VM or heap access take the api pointer
// as their first parameter; pure value packing (MakeInt/MakeFloat/MakeBool/
// MakeString/MakeVoid/MakeBytes/MakePtr) and the thread-id queries do not.
typedef struct LangModuleApi LangModuleApi;

struct LangModuleApi {
  // === ABI data ===

  // Number of bytes of this struct the VM filled in (sizeof(LangModuleApi)
  // for the VM's build). A module built against a newer header compares it
  // with sizeof(LangModuleApi) and refuses to load when the VM's struct is
  // shorter. The domain tables carry the same field for the same check.
  size_t structSize;

  // API version, validated on module load
  int version;

  // === Registration ===

  // Register every function of a null-terminated table into the current
  // module namespace. The duplicate-name and empty-name rules are the same
  // as for a single registration: an empty name or a name that is already
  // registered throws a RuntimeError and stops the registration, so the
  // functions before the offending row stay registered.
  void (*RegisterFunctions)(LangModuleApi *api, const LangFunctionReg *regs);

  // === Value construction ===

  // Create LangSlot values from primitive types
  LangSlot (*MakeInt)(LangModuleApi *api, int64_t val);
  LangSlot (*MakeFloat)(LangModuleApi *api, double val);
  LangSlot (*MakeBool)(LangModuleApi *api, int val);
  // Create a length-carried string slot from an explicit (data, len) pair.
  // data is copied and may contain embedded NULs; len is the byte length
  // (0 for an empty string) and is recorded in the slot's strLen, so a
  // MakeString result carries its true length instead of a strlen guess.
  // NUL-terminated literals and buffers pass strlen(data) as len.
  LangSlot (*MakeString)(LangModuleApi *api, const char *data, size_t len);
  LangSlot (*MakeVoid)(LangModuleApi *api);

  // Create a bytes slot from raw data (may contain embedded NULs).
  // data is copied into a LangBytesBuffer; the VM frees it when converting.
  LangSlot (*MakeBytes)(LangModuleApi *api, const char *data, size_t len);

  // Create an opaque pointer slot - stores a raw void* without GC management.
  LangSlot (*MakePtr)(LangModuleApi *api, void *ptr);

  // === Containers (generic protocol) ===

  // One protocol covers list/dict/set: a list's key is the int index, a
  // dict's key is the key name, a set's key and value are both the member,
  // a plain object's key is the attribute name. All keys and values are
  // LangSlots. Kind codes and read/write flags are the LANG_CONTAINER_*,
  // LANG_READ_* and LANG_SET_* defines above the struct.

  // Create an empty container of the given kind. LANG_CONTAINER_NONE
  // creates a plain object (no array/dict/set data, empty attrs map); a
  // plain object's attributes are accessed with Get/Set using the
  // attribute name as the key.
  LangSlot (*NewContainer)(LangModuleApi *api, int kind);

  // 0 = plain object, 1 = list, 2 = dict, 3 = set (LANG_CONTAINER_*).
  int (*ContainerKind)(LangModuleApi *api, void *obj);

  // Element count: list length, dict entry count, set member count; 0 for a
  // plain object or a non-container slot.
  int (*Len)(LangModuleApi *api, LangSlot container);

  // Read one element. A missing key yields a Void slot. flags: LANG_READ_*.
  LangSlot (*Get)(LangModuleApi *api, LangSlot container, LangSlot key, uint32_t flags);

  // Store one element. The container takes its own reference to the value:
  // object/iterator/function slots are borrows (the caller's slot stays
  // valid until the call ends - a borrowed argument may be stored
  // directly); string/bytes staging is one-shot and consumed at the store,
  // so a fresh MakeString/MakeBytes slot goes into every store (the
  // universal module pattern). For a set, key and value are both the
  // member. For a plain object, the key is the attribute name and the
  // store resolves declared flat fields first, then dynamic attributes.
  // flags: LANG_SET_*.
  void (*Set)(LangModuleApi *api, LangSlot container, LangSlot key, LangSlot val, uint32_t flags);

  // Membership: dict key or set member exists, list index in range, object
  // attribute present (a declared-void attribute reads as absent).
  bool (*Has)(LangModuleApi *api, LangSlot container, LangSlot key);

  // Remove one element (dict key, set member, list index). Removing a
  // missing key is a no-op.
  void (*Delete)(LangModuleApi *api, LangSlot container, LangSlot key);

  // Iterate a container: returns an iterator whose Next produces key-value
  // pairs. A non-container yields a Void slot. flags: LANG_READ_*.
  //
  // The iterator slot stays alive until the end of the current native call
  // unless the function returns it or Retain keeps it; a walk must
  // finish inside the call that created the iterator.
  LangSlot (*Iter)(LangModuleApi *api, LangSlot container, uint32_t flags);

  // Advance an iterator: fills key and value and returns true, or returns
  // false when exhausted. Read events fire here: hand-out semantics fire
  // element-read events and propagate observers (the value is copied before
  // the event, the same as a subscript read).
  //
  // Each Next releases the pair the previous call handed out, so the pins
  // stay valid until the next Next call, the end of the current native call,
  // or iterator destruction (callback-scope discipline). A module that keeps
  // a value longer must copy it or Retain it. String payloads are
  // call-scope staged and freed with the call.
  bool (*Next)(LangModuleApi *api, LangSlot iter, LangSlot *key, LangSlot *val);

  // Create a lazy, callback-driven iterator consumable by for-in and by
  // Next (the iterator contract behind fs.walk / re.findIter / file f.iter).
  // The module owns nativeCtx; the VM invokes next once per element (out
  // filled with the produced value; return false when exhausted) and
  // invokes destroy exactly once when the iterator object is garbage
  // collected. Contract: values produced by next must be freshly created GC
  // objects or value slots - nativeCtx must NOT hold GC references (the VM
  // does not trace through it).
  LangSlot (*NewIterator)(LangModuleApi *api, void *nativeCtx,
                          bool (*next)(LangModuleApi *api, void *nativeCtx, LangSlot *out),
                          void (*destroy)(LangModuleApi *api, void *nativeCtx));

  // === Calls from native code ===

  // Spawn a child coroutine on the parallel scheduler. The completion
  // callback fires exactly once at CORO_DONE with the api pointer (the
  // clone of the thread that ran the final slice - safe to call api
  // entries from inside the callback) and the result slot; 'faulted' is
  // true when the coroutine ended with an uncaught exception (the result
  // slot is then meaningless and must not be used as a value). The result
  // is a call-scope borrow of the callback's own scope: Retain keeps it
  // longer. A negative argc reports a TypeError instead of asking the
  // allocator for a huge argument vector. func and args are borrows, the
  // same contract as Call.
  LangStatus (*Spawn)(LangModuleApi *api, LangSlot func, const LangSlot *args, int argc, void *onCompleteCtx,
                      void (*onComplete)(LangModuleApi *api, void *ctx, LangSlot *result, bool faulted));

  // Process-wide VM teardown latch for detached background threads: a
  // module's bg thread (async connect, DNS, work-queue completion) outlives
  // the VM and must not dereference the api struct or post to the event
  // loop after destruction began. Capture this pointer into the task at
  // submit time (the function itself is always safe to call - it ignores
  // its argument); a true return means "do not touch anything VM-owned".
  bool (*IsVmShuttingDown)(LangModuleApi *api);

  // === ALang function calls from native code ===

  // Create a native function value: the value is a LANG_SLOT_FUNCTION slot
  // that ALang code calls like any function (typically stored on an object
  // with Set, making it a method - api->Receiver(api) then returns the
  // object during the call). data is bound into the value and handed to
  // func as its data argument on every call. argCount/argNames carry the
  // same keyword-argument metadata as LangFunctionReg (pass 0/nullptr when
  // the function takes no named parameters; the strings are copied). On
  // success LANG_OK is returned and the new slot is delivered through out;
  // a null func yields LANG_INVALID_ARG and a void out slot. The value is a
  // call-scope borrow: keep it longer with Retain before the call ends.
  LangStatus (*NewFunction)(LangModuleApi *api, LangNativeFunc func, void *data, int argCount,
                            const char *const *argNames, LangSlot *out);

  // Call an ALang function and return its result. func is any function
  // slot: a borrowed argument, a slot taken from GetExport, or a retained
  // one. OWNERSHIP: func and every slot in args are BORROWS - the call
  // takes its own references, the caller's slots stay valid and reusable
  // across calls, and the result is a call-scope borrow (Retain keeps it
  // longer). Must be called on the main VM thread (not from libhv worker
  // threads).
  LangSlot (*Call)(LangModuleApi *api, LangSlot func, const LangSlot *args, int argc);

  // === References and scopes ===

  // Add one module-owned reference to a GC-backed value: objects,
  // containers, iterators, functions, strings and bytes. The value survives
  // across calls until Release balances it; a retained string or bytes
  // keeps its payload buffer readable past the call that handed it out.
  // Non-GC slots (int/float/bool/void/ptr) are accepted and no-op. On
  // success LANG_OK is returned and the persistent handle slot (feed it to
  // Release/Deref/Call) is delivered through out; for primitives the handle
  // is the input slot unchanged.
  LangStatus (*Retain)(LangModuleApi *api, LangSlot slot, LangSlot *out);

  // Drop one module-owned reference added by Retain (per-value counting;
  // releases must balance retains). Releasing a value with no outstanding
  // module reference is a safe no-op.
  LangStatus (*Release)(LangModuleApi *api, LangSlot slot);

  // Give up one module-owned reference on a retained value and take the
  // same value back as a call-scope borrow through out (valid until the
  // call ends). Use it to return or store a retained value without leaking
  // the persistent pin: Deref(retained, &borrow), then return borrow or
  // Set with borrow. LANG_TYPE_ERROR when the slot holds no module
  // reference (nothing to give up).
  LangStatus (*Deref)(LangModuleApi *api, LangSlot slot, LangSlot *out);

  // Open a release scope inside the current call: values handed out after
  // this point (Make*/Get/Next/Call results) join the scope instead of the
  // call-end sweep, and CloseScope releases them in one batch - a module
  // that creates many intermediate values inside one call (json parsing)
  // keeps its memory peak flat. Scopes nest; CloseScope closes the
  // innermost open scope and releases its handouts.
  LangStatus (*OpenScope)(LangModuleApi *api);
  LangStatus (*CloseScope)(LangModuleApi *api);

  // === Error reporting ===

  // Report an error from a native function WITHOUT a C++ exception crossing
  // the module boundary. info describes the failure (see LangErrorInfo);
  // the VM copies the type name, message and attributes at call time, so
  // transient locals (e.g. a std::string's c_str()) qualify. The VM raises the
  // equivalent typed exception at the call boundary, inside its own frames;
  // the report is consumed there. The slot is per invocation: reset before
  // every native call, consumed only when the call completes - do not
  // combine with coroutine parks (a yielded call discards the slot; the
  // re-dispatched invocation reports again). The function returns normally
  // right after reporting (typically api->MakeVoid(api)).
  void (*RaiseError)(LangModuleApi *api, const LangErrorInfo *info);

  // Query and consume the error reported for the current call. Returns true
  // when the call in progress reported an error - a nested RaiseError
  // reachable through Call, or an ALang exception
  // escaping a nested ALang call (those land here instead of crossing the
  // boundary as C++ exceptions). out may be nullptr (query only); when
  // filled, its strings are VM-held copies that stay readable until the
  // next PendingError call or VM call entry on the same thread. The report
  // is consumed (cleared) either way, so an error a module decides to
  // handle does not also fire at the outer call boundary.
  bool (*PendingError)(LangModuleApi *api, LangErrorInfo *out);

  // === Calls into other modules ===

  // Load a native module by name if it is not cached yet and look up
  // funcName in its namespace. On success LANG_OK is returned and the
  // function slot (a call-scope borrow; keep it longer with Retain) is
  // delivered through out. A module that cannot be loaded raises a
  // catchable ImportError and yields LANG_EXCEPTION_PENDING; a module
  // without that function raises a catchable NameError and yields
  // LANG_EXCEPTION_PENDING. Modules then pass the slot to Call.
  LangStatus (*GetExport)(LangModuleApi *api, const char *moduleName, const char *funcName, LangSlot *out);

  // === Execution governance (capability gate + quotas) ===

  // Query a capability verdict for a resource WITHOUT throwing, for use in
  // callback contexts (iteration callbacks must not throw) and in modules
  // that compute the guarded resource internally (a static file path decoded
  // from a URL, an env var name read back from a handle, ...). capability
  // names use the gate vocabulary ("fs.read", "fs.write", "net.connect",
  // "net.listen", "env.read", "env.write", "run.spawn", "native.load",
  // "eval", "signal", "exit.handler", "terminal", "gc.collect").
  // Returns 0 = the operation may proceed; 1 = the capability is denied;
  // 2 = the resource is a protected kill-switch value (signal only:
  // SIGTERM/SIGINT/SIGQUIT/SIGUSR1/SIGUSR2 can never be re-armed or waited
  // on in gated mode, even with --allow-signal). In audit mode a would-be
  // denial is downgraded to one structured [CAPABILITY-AUDIT] stderr line
  // and the return is 0. Returns 0 whenever the gate is disabled or the
  // capability name is unknown.
  int (*CheckCapability)(LangModuleApi *api, const char *capability, const char *resource);

  // Enforcing variant of CheckCapability for straight-line module code:
  // denies throw a catchable CapabilityError carrying .capability and
  // .resource; audit verdicts log the structured stderr line and return;
  // a disabled gate returns immediately.
  void (*EnforceCapability)(LangModuleApi *api, const char *capability, const char *resource);

  // Current ceiling for a runtime-controllable resource quota; 0 = unlimited.
  // kind uses the capability.setQuota vocabulary ("fs", "output",
  // "coroutines", "heap"). Modules apply the ceiling themselves right before
  // the side effect so quota limits cover internally-computed writes too
  // (file-handle writes, copies). Unknown kinds return 0.
  int64_t (*GetQuota)(LangModuleApi *api, const char *kind);

  // === Call context ===

  // The object the current native call is invoked on: the receiver of a
  // method call, the object a finalizer runs for, or the module namespace
  // while LangModuleInit runs and for a module-level function call.
  void *(*Receiver)(LangModuleApi *api);

  // The namespace Object of the module that registered the running native
  // function (the same value Receiver returns for a module-level call).
  void *(*Module)(LangModuleApi *api);

  // === Domain tables ===

  // Each getter returns the table for this VM. The tables are shared by all
  // api structs of a VM and never change after LangModuleInit; the entries
  // read per-call state (the coroutine frame, the resume context) through
  // the api pointer they are given.
  const LangCoroApi *(*Coro)(LangModuleApi *api);
  const LangDebugApi *(*Debug)(LangModuleApi *api);
  const LangVmApi *(*Vm)(LangModuleApi *api);
  const LangLoopApi *(*Loop)(LangModuleApi *api);
};

// ---------- Module entry point ----------
// Each .so must export this symbol. Called once on dlopen.
// The module registers the functions it provides with api->RegisterFunctions.
// Return 0 on success, non-zero on failure.
AL_API int LangModuleInit(LangModuleApi *api);

// ---------- API version ----------
// The VM copies this value into api->version at module load and native
// modules validate it there. The layout of LangModuleApi and of the domain
// tables is tied to the header a module is built against: the VM reports the
// size it filled in through structSize, so a module built against a newer
// header than the VM can detect the mismatch in LangModuleInit. The version
// changes only together with a rewrite of the core table.
#define LANG_MODULE_API_VERSION 1

#ifdef __cplusplus
}
#endif

#endif  // __LANG_MODULE_H__
