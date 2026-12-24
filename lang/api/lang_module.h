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

#ifndef LANG_MODULE_H
#define LANG_MODULE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Visibility macro for the module entry point: the symbol gets default
// visibility in the module's shared object so the VM loader can find it.
#if (defined(_WIN32) || defined(__WIN32__) || defined(WIN32) || defined(__CYGWIN__))
#define LANG_EXPORT __declspec(dllexport)
#else
#define LANG_EXPORT __attribute__((visibility("default")))
#endif

// Module API version, written by the VM into LangModuleApi::version before it
// calls LangModuleInit. LANG_MODULE_ENTRY compares it with the value the
// module was built against.
#define LANG_MODULE_API_VERSION 1

// ---------- Growth rules ----------
// The VM and every native module are built from this header. Four rules keep
// the interface extendable:
// 1. An entry is appended at the end of its table. Entries are never
//    inserted, reordered, removed, or changed in signature or meaning.
// 2. A new domain table is reached through one pointer member appended at
//    the end of LangModuleApi.
// 3. Every struct that crosses the module boundary starts with structSize. A
//    later revision appends fields at the end of such a struct: the revision
//    keeps the previous layout as a nested first member, a receiver accepts
//    every structSize that covers that previous layout, and it reads an
//    appended field only when structSize covers it.
// 4. LangSlot keeps its size and field order. A new value kind is a new
//    LangSlotType value whose payload fits the existing union: a scalar of at
//    most 8 bytes, or a pointer.
//
// ---------- Threads ----------
// Bytecode execution, garbage collection and coroutine scheduling run on the
// executor threads of the VM. Native code runs on an executor thread (inside
// a native call), on the event-loop thread (inside a loop callback, which
// receives the api captured at registration), or on a thread the module owns.
// From a module-owned thread only these entries are safe: Loop's Post,
// Coro's Wake and Vm's IsVmShuttingDown. Every other entry, and every call
// into ALang code, runs on an executor thread or inside a loop callback; Post
// hands work over to the event-loop thread.

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LangModuleApi LangModuleApi;

// ---------- Container kind codes (NewContainer and ContainerKind) ----------
#define LANG_CONTAINER_NONE 0
#define LANG_CONTAINER_LIST 1
#define LANG_CONTAINER_DICT 2
#define LANG_CONTAINER_SET 3

// ---------- Read flags for Get and Iter ----------
// LANG_READ_HAND_OUT (0) treats the produced value as handed to ALang code:
// the read event fires and the container's observers propagate to a child
// container value. LANG_READ_CONSUME fires the read event only (no observer
// propagation) - for a value consumed internally instead of surfaced.
#define LANG_READ_HAND_OUT 0
#define LANG_READ_CONSUME 0x1

// ---------- Write flags for Set ----------
// LANG_SET_APPEND gives list append semantics (the key is ignored). Storing
// never consumes the caller's reference: the container takes its own
// reference and the caller's borrow stays valid until the call ends.
#define LANG_SET_PUT 0
#define LANG_SET_APPEND 0x1

// ---------- Slot value types ----------
// The payload of a slot lives in the union member named here:
//   BOOL -> boolVal, INT -> intVal, FLOAT -> floatVal, STRING -> strVal
//   (byte length in strLen), OBJECT -> ptrVal (a VM object),
//   BYTES -> ptrVal (a LangBytesBuffer), ITERATOR -> ptrVal,
//   FUNCTION -> ptrVal, CLASS -> ptrVal (an ALang class). VOID carries nothing.
typedef enum {
  LANG_SLOT_INVALID = 0,
  LANG_SLOT_BOOL = 1,
  LANG_SLOT_INT = 2,
  LANG_SLOT_FLOAT = 3,
  LANG_SLOT_STRING = 4,
  LANG_SLOT_OBJECT = 5,
  LANG_SLOT_VOID = 6,
  LANG_SLOT_FUNCTION = 7,
  LANG_SLOT_BYTES = 8,
  LANG_SLOT_ITERATOR = 9,
  LANG_SLOT_CLASS = 10,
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
  } value;
  // Byte length of a LANG_SLOT_STRING payload that may contain embedded
  // NULs (ALang strings are length-carried). The VM records the true byte
  // length when staging native-call arguments, and MakeString records the
  // len it is given. A zero length with a non-NULL strVal means
  // NUL-terminated text - consumers fall back to strlen (the same convention
  // as the compiler's Constant::strLen). Read it with LangSlotStrLen; it is
  // authoritative only on slots produced by the VM (staged argument slots
  // and MakeString results - a module that builds a LANG_SLOT_STRING slot by
  // hand keeps strLen at 0 and the strlen fallback applies).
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
  return s->value.strVal != NULL ? strlen(s->value.strVal) : 0;
}

// Object slot that borrows a VM object without taking a reference: the slot
// stays valid for as long as the caller owns the object (the receiver of the
// current call, an object handed out in the current call scope).
static inline LangSlot LangSlotObject(void *obj) {
  LangSlot s;
  memset(&s, 0, sizeof(s));
  s.type = LANG_SLOT_OBJECT;
  s.value.ptrVal = obj;
  return s;
}

// Pointer payload of an OBJECT, BYTES, ITERATOR, FUNCTION or CLASS slot.
static inline void *LangSlotPtr(const LangSlot *s) { return s != NULL ? s->value.ptrVal : NULL; }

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

// ---------- Status codes ----------
// Every entry that can fail returns one of these and delivers its result
// through an out parameter; LANG_OK means the out parameter is filled. An
// ALang failure of the called code (a TypeError raised by a nested call, a
// module that cannot be imported) is reported through the pending-error slot
// of the current call together with LANG_EXCEPTION_PENDING; the report is
// read with PendingError, and the VM raises the equivalent exception at the
// call boundary when the module does not handle it. LANG_INVALID_ARG reports
// a contract violation of the call itself (a null out parameter, a negative
// argument count, unknown flags). LANG_TYPE_ERROR reports a slot of the
// wrong kind. No entry throws a C++ exception across the module boundary.
typedef enum LangStatus {
  LANG_OK = 0,
  LANG_INVALID_ARG = 1,
  LANG_TYPE_ERROR = 2,
  LANG_ERROR = 3,
  LANG_EXCEPTION_PENDING = 4
} LangStatus;

// Zero an option or info struct and record its size in the leading
// structSize field. Reserved fields must be zero.
static inline void LangStructInit(void *s, size_t size) {
  memset(s, 0, size);
  *(size_t *)s = size;
}

#define LANG_STRUCT_INIT(s) LangStructInit(&(s), sizeof(s))

// ---------- Length-prefixed structs ----------
// A struct that a module passes to the VM starts with structSize, the number
// of bytes the module filled in. The VM accepts the struct when structSize
// covers the layout it requires and reads a field only when structSize
// covers that field. A struct the VM passes to a module carries the number
// of bytes the VM filled in; the module reads only the fields it knows.

// First member of every table. LangTableReady casts a table pointer to it
// for the structSize check below; the cast is safe because structSize is the
// first member of every table.
typedef struct LangTableHead {
  size_t structSize;
} LangTableHead;

// Check that the VM filled at least `expected` bytes of a table the module
// is about to use. A module built against a newer header than the VM passes
// the size of its own table type and refuses to load when the check fails,
// instead of reading entries the VM never set. LANG_MODULE_ENTRY runs the
// check for every table.
static inline int LangTableReady(const void *table, size_t expected) {
  return table != NULL && ((const LangTableHead *)table)->structSize >= expected;
}

// ---------- Error report ----------
// Description of one error report, passed to RaiseError and filled by
// PendingError. typeName may be NULL for the plain RuntimeError shape.
// attrNames and attrValues are parallel arrays of length attrCount; the
// LangSlot type of each value selects the exposed attribute type (INT -> int,
// FLOAT -> float, STRING -> str). Strings handed to RaiseError are copied at
// call time (transient locals qualify); strings filled by PendingError are
// VM-held copies that stay readable until the next PendingError call or VM
// call entry on the same thread.
typedef struct LangErrorInfo {
  size_t structSize;
  const char *typeName;
  const char *msg;
  const char *const *attrNames;
  const LangSlot *attrValues;
  int attrCount;
} LangErrorInfo;

// ---------- Native function signature ----------
// Receives the api pointer, the data pointer bound at registration (see
// LangFunctionReg), the read-only argument array and the argument count.
// Missing trailing arguments arrive as Void slots. The function returns the
// result slot. It reports a failure with RaiseError and then returns
// promptly (MakeVoid): the VM raises the equivalent exception at the call
// boundary. The function must not let a C++ exception escape.
typedef LangSlot (*LangNativeFunc)(struct LangModuleApi *api, void *data, const LangSlot *args, int argc);

// ---------- Function registration row ----------
// One row describes one native function: a module-level function registered
// with RegisterFunctions, or a function value, a method or a constructor
// created from the row. data is the context pointer handed to the function
// as its data argument on every call (module-local state reaches the
// function through this pointer instead of globals; NULL when the function
// needs no context). argNames holds argCount C-strings in declaration order
// and enables keyword arguments at call sites; pass NULL when the function
// takes no named parameters. The name and argument-name strings are copied
// when the row is registered, so they only need to stay valid for that call
// (string literals and static arrays always qualify). argCount is the
// number of declared parameters, or a negative value for a function that
// accepts any number of arguments and reads argc itself. argNames may be
// NULL for a function that takes no keyword arguments.
typedef struct LangFunctionReg {
  size_t structSize;
  const char *name;
  LangNativeFunc func;
  void *data;
  int argCount;
  const char *const *argNames;
} LangFunctionReg;

// Row initializers. LANG_FUNC_END terminates a registration table.
#define LANG_FUNC(name, nativeFunc, funcData, argc, argNames) \
  {sizeof(LangFunctionReg), (name), (nativeFunc), (funcData), (argc), (argNames)}
#define LANG_FUNC_END {sizeof(LangFunctionReg), NULL, NULL, NULL, 0, NULL}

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

// Information handed to the Park release callbacks. The VM appends new
// fields at the end; a module reads only the fields it knows.
typedef struct LangParkInfo {
  size_t structSize;
  void *ctx;       /* the ioContext the module parked with */
  uint32_t reason; /* LANG_PARK_RELEASE_* */
  uint32_t flags;  /* reserved, 0 */
} LangParkInfo;

typedef struct LangParkOpts {
  size_t structSize;
  void *ioContext; /* opaque wait context, handed back through ResumeContext on the re-dispatch */
  void (*cleanup)(struct LangModuleApi *api, const LangParkInfo *info); /* may be NULL: borrowed context */
  void (*abandon)(struct LangModuleApi *api, const LangParkInfo *info); /* may be NULL: keep until shutdown */
  uint32_t flags;                                                       /* reserved, pass 0 */
  uint32_t reserved;
} LangParkOpts;

typedef struct LangWakeOpts {
  size_t structSize;
  void *frame; /* Frame()'s coroutine handle, or NULL to wake every coroutine parked on ioContext */
  void *ioContext;
  uint32_t flags; /* reserved, pass 0 */
  uint32_t reserved;
} LangWakeOpts;

// Coroutine state of the native call in progress, and the park/wake entries
// for native functions that wait on I/O.
typedef struct LangCoroApi {
  size_t structSize;

  // HeapFrame of the coroutine running the current native call, or NULL
  // outside a coroutine context.
  void *(*Frame)(struct LangModuleApi *api);

  // Context pointer the parked call saved with the park. It is set only when
  // the native call is re-dispatched after its wait completed (NULL on the
  // first dispatch): a native function checks it to tell the resume branch
  // from the first branch.
  void *(*ResumeContext)(struct LangModuleApi *api);

  // Replace the resume context of the current native call. A function that
  // handles a resume and then parks again in the same invocation clears it
  // first (pass NULL): Park treats a set resume context as the resume of the
  // earlier wait and returns without parking.
  void (*SetResumeContext)(struct LangModuleApi *api, void *ioContext);

  // Park the calling coroutine until an I/O completion resumes it
  // (Go-style automatic yield). Call it from a native function that needs to
  // wait for I/O. opts->ioContext is an opaque pointer saved for resume: the
  // native function stores its state there and reads it back through
  // ResumeContext on the re-dispatch.
  //
  // Results (LangStatus + *resumed): LANG_OK with LANG_PARKED - the yield
  // happened; save the state in ioContext and return promptly (MakeVoid).
  // LANG_OK with LANG_RESUMED - the wait completed; the re-dispatched call
  // takes the resume branch. LANG_EXCEPTION_PENDING - a park inside a nested
  // native call was refused: a catchable RuntimeError is pending and the VM
  // raises it at the call boundary. LANG_INVALID_ARG - opts does not cover
  // the required layout or opts->flags is not 0. Outside a coroutine
  // context, or with a resume context already set, the entry returns LANG_OK
  // with LANG_RESUMED without parking (the caller proceeds on its resume
  // branch).
  //
  // Release callbacks (both may be NULL), each receiving the api captured at
  // Park time and a LangParkInfo whose ctx is opts->ioContext:
  // cleanup - VM shutdown with the coroutine still parked in CORO_WAITING;
  // use it whenever ioContext is heap-allocated and owned by the module
  // (otherwise it leaks at process exit). abandon - the parked coroutine was
  // cancelled and the wake will never come; cancel the module's wake sources
  // (timers / fd watchers) and drop the park reference immediately. It runs
  // on any thread and must not throw. When abandon is NULL the binding
  // stays registered until shutdown and cleanup applies then - for a context
  // the module cannot safely release mid-run.
  LangStatus (*Park)(struct LangModuleApi *api, const LangParkOpts *opts, int *resumed);

  // Wake the coroutine(s) waiting on a completed I/O operation. Call it from
  // an event-loop or completion callback on any thread. opts->frame selects
  // one coroutine (the Frame() handle stored at park time); opts->frame ==
  // NULL wakes every coroutine parked on opts->ioContext - use the
  // frame-free form when the wake fires long after the park (close vs parked
  // recv), since a cached frame pointer has no lifetime guarantee once the
  // parked coroutine resumed and completed. The close path stages its
  // completion marker on the context FIRST, then calls Wake - a park that is
  // not yet registered observes the marker via its own post-park check.
  //
  // LANG_OK with *delivered = LANG_WAKE_DELIVERED when the coroutine was
  // readied, and *delivered = LANG_WAKE_REJECTED when the wake was foreign
  // or stale: the coroutine is not in CORO_WAITING, or its
  // pending native wait does not match ioContext (it is parked on a
  // different wait, e.g. an inner cooperative-stdout park inside a callback
  // invoked by an earlier resume). A rejected wake MUST be re-posted by the
  // module (or dropped when the operation is known finished) - otherwise the
  // chunk or event it announces is lost. LANG_INVALID_ARG when
  // opts->ioContext is NULL or opts does not cover the required layout.
  LangStatus (*Wake)(struct LangModuleApi *api, const LangWakeOpts *opts, int *delivered);

  // Drop every staged early wake matching (frame, ioContext) - the
  // revocation hook for freeing a coroutine wait context. A completion that
  // arrived while the coroutine was RUNNING mid-native is staged in the VM
  // with the raw context pointer; once the module frees that context, a
  // replay against a future wait whose context reuses the address would
  // deliver freed memory as the resume context. Call it BEFORE freeing the
  // context. LANG_INVALID_ARG when frame or ioContext is NULL.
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

// ---------- Event loop handles ----------
// Event interests for a file-descriptor watch. Each flag of LANG_LOOP_* maps
// to one readiness direction of the descriptor.
#define LANG_LOOP_READ 0x1
#define LANG_LOOP_WRITE 0x2

// One-shot timer options. cb fires once after delayMs on the event-loop
// thread with the api pointer captured at OpenTimer time. The returned handle
// stays owned by the module until Close: closing a fired timer is allowed and
// just frees the handle, so a module context that stores a handle closes it
// when the context is destroyed (or earlier, to cancel a pending fire).
typedef struct LangLoopTimerOpts {
  size_t structSize;
  uint32_t delayMs;
  void (*cb)(struct LangModuleApi *api, void *ctx);
  void *ctx;
} LangLoopTimerOpts;

// File-descriptor watch options. The fd must be non-blocking. events is a
// bitmask of LANG_LOOP_READ / LANG_LOOP_WRITE. Several handles may watch the
// same fd; each callback receives the event mask reported for the fd (the
// union of the registered interests, in LANG_LOOP_* flags), so a handle that
// asked for one direction filters by its own flag when it needs to. cb runs
// on the event-loop thread with the api pointer captured at WatchFd time.
typedef struct LangLoopFdOpts {
  size_t structSize;
  int fd;
  uint32_t events;
  void (*cb)(struct LangModuleApi *api, void *ctx, int fd, uint32_t events);
  void *ctx;
} LangLoopFdOpts;

// Event loop handles: timers, fd watches, activity sources, posted callbacks
// and the stop switch, all against the VM-default loop. Modules never hold a
// loop object; the entries read per-call state through the api pointer they
// are given. All callbacks run with the api pointer captured at
// registration; a callback may run after the VM began shutting down, so
// check IsVmShuttingDown first when it touches VM-owned state.
typedef struct LangLoopApi {
  size_t structSize;

  // Open a one-shot timer (LANG_LOOP_TIMER). Returns NULL when opts does not
  // cover the required layout or opts->cb is NULL.
  void *(*OpenTimer)(struct LangModuleApi *api, const LangLoopTimerOpts *opts);

  // Watch a file descriptor for readiness (LANG_LOOP_FD). Returns NULL when
  // opts does not cover the required layout, opts->cb is NULL, the fd is
  // negative, no event flag is set, or the fd registration was refused.
  void *(*WatchFd)(struct LangModuleApi *api, const LangLoopFdOpts *opts);

  // Register a non-fd wakeup interest (LANG_LOOP_ACTIVITY): a native watcher
  // thread that keeps the process busy, so the idle-process pump does not
  // declare the process wedged while the handle is open.
  void *(*OpenActivity)(struct LangModuleApi *api);

  // Close a handle returned by OpenTimer, WatchFd or OpenActivity and
  // release it. For a pending timer this cancels the fire; for an fd watch
  // it removes the interest and unregisters the fd from the loop when this
  // was the last handle on it; for an activity source it removes the wakeup
  // interest. Closing a fired one-shot timer is allowed and just frees the
  // handle. Close(NULL) is a no-op.
  void (*Close)(struct LangModuleApi *api, void *handle);

  // Post a callback into the event loop (thread-safe). It fires inside the
  // loop run with the api pointer captured at Post time.
  void (*Post)(struct LangModuleApi *api, void (*cb)(struct LangModuleApi *api, void *ctx), void *ctx);

  // Process currently-posted callbacks without blocking. Modules use it to
  // collect orphaned wakeups after completing an async operation (e.g. a
  // stream whose final wakeup was posted around the same time the
  // completion resumed and stopped the loop).
  void (*RunOnce)(struct LangModuleApi *api);

  // Stop the event loop so blocking waits return to their drive loop.
  void (*Stop)(struct LangModuleApi *api);
} LangLoopApi;

// ---------- Script environment, module lifecycle and threads ----------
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
  // storm must collapse into one wake). Pass cb == NULL to unregister.
  // Never fires on POSIX (SIGWINCH arrives through the kernel); the entry is
  // populated there too but stays inert.
  void (*SetWindowResizeHook)(struct LangModuleApi *api, void (*cb)(void *ctx), void *ctx);

  // Process-wide VM teardown latch for detached background threads: a
  // module's thread (async connect, DNS, work-queue completion) outlives the
  // VM and must not dereference the api struct or post to the event loop
  // after destruction began. Capture the function pointer into the task at
  // submit time; this entry is safe to call from any thread, and a true
  // return means "do not touch anything VM-owned".
  bool (*IsVmShuttingDown)(LangModuleApi *api);

  // Load a module by name and deliver its namespace object through out as a
  // call-scope borrow (keep it longer with Retain). A native module and a
  // module the VM binds itself load on demand; a source or precompiled
  // module resolves to the namespace the VM already loaded for it. The
  // namespace is an object slot: Get with an export name reads a function, a
  // class or a constant of that module, and Call runs a function read this
  // way. A module that cannot be loaded raises a catchable ImportError and
  // yields LANG_EXCEPTION_PENDING; LANG_INVALID_ARG when out or moduleName
  // is NULL.
  LangStatus (*Import)(struct LangModuleApi *api, const char *moduleName, LangSlot *out);

  // Register a callback the VM runs when it shuts down: on the VM thread,
  // last registered first, before any GC object is freed. Modules release
  // process-wide resources here (retained values, worker threads, handles).
  // Pass the same ctx with cb == NULL to cancel a registration. A callback
  // registered while the VM is shutting down does not run.
  void (*OnShutdown)(struct LangModuleApi *api, void (*cb)(struct LangModuleApi *api, void *ctx), void *ctx);
} LangVmApi;

// ---------- Native data on objects and native bindings on classes ----------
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
  LangWrapFinalize finalize; /* may be NULL: the binding then carries no destroy callback */
} LangWrapOpts;

// Native bindings on ALang classes. A class is declared in ALang source; a
// module attaches native code to it after the class is defined, typically
// through a bind function that the declaring module calls at module level
// with the class as its argument. The class slot reaches the module as a
// LANG_SLOT_CLASS argument, or as the result of Import followed by Get.
typedef struct LangObjectApi {
  size_t structSize;

  // Bind opts->data to obj under opts->tag, replacing nothing: a binding for
  // (obj, opts->tag) that already exists yields LANG_INVALID_ARG (detach it
  // with RemoveWrap first). obj must be an object slot: a container created
  // with NewContainer, or an instance of an ALang class. A struct shorter
  // than the required layout or opts->flags other than 0 yields
  // LANG_INVALID_ARG.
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

  // Make the native function of reg a method of the ALang class cls, under
  // the name reg->name. A call obj.name(args) on an instance of cls, or of
  // a class that inherits from cls, runs the function with Receiver
  // returning the instance; keyword arguments resolve through
  // reg->argNames. The method is found after the ALang methods of the
  // instance's class, so a class that inherits from cls overrides it with
  // an ALang method of the same name. cls must be a LANG_SLOT_CLASS slot;
  // LANG_INVALID_ARG when cls or the ALang base classes of cls already have
  // a method named reg->name, or when cls already carries a native method
  // under that name.
  LangStatus (*BindMethod)(struct LangModuleApi *api, LangSlot cls, const LangFunctionReg *reg);

  // Make the native function of reg the constructor of the ALang class cls.
  // Constructing an instance of cls, or of a class that inherits from cls,
  // binds the declared attributes first and then runs the constructor of
  // every bound class in the inheritance chain, base classes first, with the
  // construction arguments as args and Receiver returning the new instance.
  // A constructor attaches the native payload of its class (Wrap) and
  // reports a failure with RaiseError; the VM raises it at the construction
  // site. cls must be a LANG_SLOT_CLASS slot without a constructor;
  // LANG_INVALID_ARG otherwise.
  LangStatus (*BindConstructor)(struct LangModuleApi *api, LangSlot cls, const LangFunctionReg *reg);
} LangObjectApi;

// ---------- Capability gate, quotas and the verification runtime ----------
// Entries the VM provides so that module code follows the policy of the run
// it executes in. A module that performs a side effect asks this table first.
typedef struct LangPolicyApi {
  size_t structSize;

  // Query a capability verdict for a resource WITHOUT raising, for use in
  // callback contexts (iteration callbacks must not raise) and in modules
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
  int (*CheckCapability)(struct LangModuleApi *api, const char *capability, const char *resource);

  // Enforcing variant of CheckCapability for straight-line module code. A
  // denial reports a catchable CapabilityError carrying .capability and
  // .resource through the pending-error slot and returns
  // LANG_EXCEPTION_PENDING; the module returns right after. An audit
  // verdict logs the structured stderr line and returns LANG_OK. A disabled
  // gate returns LANG_OK. An unknown capability name reports a TypeError the
  // same way (the enforce side never silently proceeds).
  LangStatus (*EnforceCapability)(struct LangModuleApi *api, const char *capability, const char *resource);

  // Current ceiling for a runtime-controllable resource quota; 0 = unlimited.
  // kind uses the capability.setQuota vocabulary ("fs", "output",
  // "coroutines", "heap"). Modules apply the ceiling themselves right before
  // the side effect so quota limits cover internally-computed writes too
  // (file-handle writes, copies). Unknown kinds return 0.
  int64_t (*GetQuota)(struct LangModuleApi *api, const char *kind);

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

  // Managed child-process registry (spawn/pty supervision + os.kill reach).
  void (*RegisterManagedProcess)(struct LangModuleApi *api, long pid, long pgid);
  void (*UnregisterManagedProcess)(struct LangModuleApi *api, long pid);
  int (*IsManagedProcess)(struct LangModuleApi *api, long pid);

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
} LangPolicyApi;

// ---------- Call options (CallEx) ----------
typedef struct LangCallOpts {
  size_t structSize;
  LangSlot
    receiver; /* object a native callee runs on: Receiver returns it; a Void slot runs the call without a receiver */
  const char *const *argNames; /* parallel to args: the keyword name of an argument, or NULL for a positional one */
  int nameCount;               /* number of entries in argNames, 0 when argNames is NULL */
  uint32_t flags;              /* reserved, pass 0 */
} LangCallOpts;

// Keyword arguments follow the call-site rules of ALang: positional
// arguments fill the parameters in declaration order, a named argument fills
// the parameter of that name, and the same parameter filled twice, an
// unknown name or a missing parameter without a default is a TypeError
// (pending). A native callee receives a Void slot for every parameter that
// stays unfilled. The receiver applies to a native callee; an ALang callee
// runs without one.

// ---------- Module API struct ----------
// Passed to LangModuleInit. It holds the entries every module uses - value
// and container access, calls, references, error reporting and registration
// - and one pointer per domain table. Every entry takes the api pointer as
// its first parameter; the domain tables are shared by all api structs of a
// VM and never change after LangModuleInit, and their entries read per-call
// state through the api pointer they are given.
struct LangModuleApi {
  // === ABI data ===

  // Number of bytes of this struct the VM filled in (sizeof(LangModuleApi)
  // for the VM's build). A module built against a newer header compares it
  // with sizeof(LangModuleApi) and refuses to load when the VM's struct is
  // shorter. LANG_MODULE_ENTRY performs the comparison.
  size_t structSize;

  // API version (LANG_MODULE_API_VERSION for the VM's build).
  int version;

  // === Registration ===

  // Register every function of a LANG_FUNC_END-terminated table into the
  // current module namespace. The table is validated before anything is
  // registered: a row with an empty name, a null function, a negative
  // argument count or a missing argument-name array, and a name that is
  // already registered or repeated in the table, yield LANG_INVALID_ARG with
  // the index of the offending row in failedIndex (which may be NULL), and
  // nothing is registered. LANG_OK registers every row.
  LangStatus (*RegisterFunctions)(LangModuleApi *api, const LangFunctionReg *regs, int *failedIndex);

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

  // === Containers (generic protocol) ===

  // One protocol covers list/dict/set: a list's key is the int index, a
  // dict's key is the key name, a set's key and value are both the member,
  // a plain object's key is the attribute name. All keys and values are
  // LangSlots. Kind codes and read/write flags are the LANG_CONTAINER_*,
  // LANG_READ_* and LANG_SET_* defines above the slot types.

  // Create an empty container of the given kind. LANG_CONTAINER_NONE
  // creates a plain object (no array/dict/set data, empty attrs map); a
  // plain object's attributes are accessed with Get/Set using the
  // attribute name as the key.
  LangSlot (*NewContainer)(LangModuleApi *api, int kind);

  // Kind of a slot: LANG_CONTAINER_NONE for a plain object and for every
  // slot that is not a container.
  int (*ContainerKind)(LangModuleApi *api, LangSlot container);

  // Element count: list length, dict entry count, set member count; 0 for a
  // plain object or a non-container slot.
  int (*Len)(LangModuleApi *api, LangSlot container);

  // Read one element. A missing key yields a Void slot. flags: LANG_READ_*.
  LangSlot (*Get)(LangModuleApi *api, LangSlot container, LangSlot key, uint32_t flags);

  // Store one element. The container takes its own reference to the value:
  // object/iterator/function/class slots are borrows (the caller's slot stays
  // valid until the call ends - a borrowed argument may be stored
  // directly); string/bytes staging is one-shot and consumed at the store,
  // so a fresh MakeString/MakeBytes slot goes into every store. For a set,
  // key and value are both the member. For a plain object, the key is the
  // attribute name and the store resolves declared flat fields first, then
  // dynamic attributes. flags: LANG_SET_*.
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

  // Create a native function value from one registration row: the value is a
  // LANG_SLOT_FUNCTION slot that ALang code calls like any function.
  // Stored on an object with Set it becomes a method - a call obj.name(args)
  // runs it with Receiver returning the object. On success LANG_OK is
  // returned and the new slot is delivered through out; a row with a null
  // function or a struct shorter than the required layout yields
  // LANG_INVALID_ARG and a Void out slot. The value is a call-scope borrow:
  // keep it longer with Retain before the call ends.
  LangStatus (*NewFunction)(LangModuleApi *api, const LangFunctionReg *reg, LangSlot *out);

  // Call a function and deliver its result through out. func is any function
  // slot: a borrowed argument, a slot read with Get, or a retained one. func
  // and every slot in args are borrows: the call takes its own references,
  // the caller's slots stay valid and reusable across calls, and the result
  // is a call-scope borrow (Retain keeps it longer). The callee runs without
  // a receiver (Receiver returns a Void slot inside it); CallEx runs a
  // callee on a receiver.
  //
  // LANG_OK fills out. LANG_EXCEPTION_PENDING means the callee failed with
  // an ALang exception: the report is read with PendingError and out holds a
  // Void slot. A native callee that parks its coroutine yields it: the call
  // returns LANG_OK with a Void slot in out. LANG_INVALID_ARG when out is
  // NULL, func is not a function slot or argc is negative.
  LangStatus (*Call)(LangModuleApi *api, LangSlot func, const LangSlot *args, int argc, LangSlot *out);

  // Call a function with the options in opts: a receiver for a native
  // callee, and keyword arguments for any callee (see LangCallOpts). Pass
  // opts == NULL for a call without options. The result, borrow and status
  // contract is the one of Call.
  LangStatus (*CallEx)(LangModuleApi *api, LangSlot func, const LangSlot *args, int argc, const LangCallOpts *opts,
                       LangSlot *out);

  // Spawn a child coroutine on the parallel scheduler. The completion
  // callback fires exactly once at CORO_DONE with the api pointer (the
  // clone of the thread that ran the final slice - safe to call api
  // entries from inside the callback) and the result slot; 'faulted' is
  // true when the coroutine ended with an uncaught exception (the result
  // slot is then meaningless and must not be used as a value). The result
  // is a call-scope borrow of the callback's own scope: Retain keeps it
  // longer. A negative argc reports LANG_INVALID_ARG instead of asking the
  // allocator for a huge argument vector. func and args are borrows, the
  // same contract as Call.
  LangStatus (*Spawn)(LangModuleApi *api, LangSlot func, const LangSlot *args, int argc, void *onCompleteCtx,
                      void (*onComplete)(LangModuleApi *api, void *ctx, LangSlot *result, bool faulted));

  // === References and scopes ===

  // Add one module-owned reference to a GC-backed value: objects,
  // containers, iterators, functions, classes, strings and bytes. The value
  // survives across calls until Release balances it; a retained string or
  // bytes keeps its payload buffer readable past the call that handed it
  // out. Non-GC slots (int/float/bool/void) are accepted and no-op. On
  // success LANG_OK is returned and the persistent handle slot (feed it to
  // Release/ReleaseToBorrow/Call) is delivered through out; for primitives
  // the handle is the input slot unchanged.
  LangStatus (*Retain)(LangModuleApi *api, LangSlot slot, LangSlot *out);

  // Drop one module-owned reference added by Retain (per-value counting;
  // releases must balance retains). Releasing a value with no outstanding
  // module reference is a safe no-op.
  LangStatus (*Release)(LangModuleApi *api, LangSlot slot);

  // Give up one module-owned reference on a retained value and take the
  // same value back as a call-scope borrow through out (valid until the
  // call ends). Use it to return or store a retained value without leaking
  // the persistent pin: ReleaseToBorrow(api, retained, api, &borrow), then
  // return borrow or Set with borrow. LANG_TYPE_ERROR when the slot holds no
  // module-owned reference (nothing to give up).
  LangStatus (*ReleaseToBorrow)(LangModuleApi *api, LangSlot slot, LangSlot *out);

  // Open a release scope inside the current call: values handed out after
  // this point (Make*/Get/Next/Call results) join the scope instead of the
  // call-end sweep, and CloseScope releases them in one batch - a module
  // that creates many intermediate values inside one call (json parsing)
  // keeps its memory peak flat. Scopes nest; CloseScope closes the
  // innermost open scope and releases its handouts.
  LangStatus (*OpenScope)(LangModuleApi *api);
  LangStatus (*CloseScope)(LangModuleApi *api);

  // === Error reporting ===

  // Report an error from a native function; the VM raises the equivalent
  // typed exception at the call boundary, inside its own frames. The VM
  // copies the type name, message and attributes at call time, so transient
  // locals (e.g. a std::string's c_str()) qualify. The slot is per
  // invocation: reset before every native call, consumed only when the call
  // completes - a yielded call discards the slot, and the re-dispatched
  // invocation reports again. The function returns normally right after
  // reporting (typically api->MakeVoid(api)).
  void (*RaiseError)(LangModuleApi *api, const LangErrorInfo *info);

  // Query and consume the error reported for the current call. Returns true
  // when the call in progress reported an error - a nested RaiseError
  // reachable through Call, or an ALang exception escaping a nested ALang
  // call (those land here instead of crossing the boundary as C++
  // exceptions). out may be NULL (query only); when filled, its strings are
  // VM-held copies that stay readable until the next PendingError call or
  // VM call entry on the same thread. The report is consumed (cleared)
  // either way, so an error a module decides to handle does not also fire at
  // the outer call boundary.
  bool (*PendingError)(LangModuleApi *api, LangErrorInfo *out);

  // === Call context ===

  // The object the current native call is invoked on, as an object slot
  // that borrows it: the receiver of a method call, the object a finalizer
  // runs for, or the module namespace while LangModuleInit runs and for a
  // module-level function call. A Void slot when the call has no receiver.
  LangSlot (*Receiver)(LangModuleApi *api);

  // The namespace Object of the module that registered the running native
  // function (the same value Receiver returns for a module-level call), as
  // an object slot that borrows it.
  LangSlot (*Module)(LangModuleApi *api);

  // === Domain tables ===

  const LangCoroApi *coro;     /* coroutine state, park and wake */
  const LangLoopApi *loop;     /* event loop handles */
  const LangDebugApi *debug;   /* breakpoints, stepping, frame inspection */
  const LangVmApi *vm;         /* script environment, module lifecycle, threads */
  const LangObjectApi *object; /* native data on objects, native bindings on classes */
  const LangPolicyApi *policy; /* capability gate, quotas, verification runtime */
};

// Object pointer of the slot Receiver returns for the current call, or NULL
// when the call has no receiver.
static inline void *LangReceiverPtr(LangModuleApi *api) {
  LangSlot receiver = api->Receiver(api);
  return receiver.type == LANG_SLOT_OBJECT ? receiver.value.ptrVal : NULL;
}

// ---------- Module entry point ----------
// Each module library exports LangModuleInit. The VM calls it once after
// loading the library; the module registers its functions and returns 0 on
// success, non-zero on failure.
LANG_EXPORT int LangModuleInit(LangModuleApi *api);

// Return value of the generated LangModuleInit when the VM's tables do not
// match the header the module was built from.
#define LANG_MODULE_ABI_MISMATCH (-32000)

// Define LangModuleInit for a module: the generated entry checks the core
// table and every domain table against the header the module was built from
// and returns LANG_MODULE_ABI_MISMATCH without calling Init on a mismatch.
// Init is the module's own initialization function:
//
//   static int Init(LangModuleApi *api) {
//     if (LANG_REGISTER_FUNCTIONS(api, kFuncs)) { return 1; }
//     return 0;
//   }
//   LANG_MODULE_ENTRY(Init);
// Checks the tables of an api struct against the header this module was
// built from: the version matches, every table pointer is set, and every
// table covers the layout the module knows. Returns non-zero when the module
// may use the api.
static inline int LangModuleAbiReady(const LangModuleApi *api) {
  return api != NULL && api->version == LANG_MODULE_API_VERSION && LangTableReady(api, sizeof(LangModuleApi)) &&
         LangTableReady(api->coro, sizeof(LangCoroApi)) && LangTableReady(api->debug, sizeof(LangDebugApi)) &&
         LangTableReady(api->loop, sizeof(LangLoopApi)) && LangTableReady(api->vm, sizeof(LangVmApi)) &&
         LangTableReady(api->object, sizeof(LangObjectApi)) && LangTableReady(api->policy, sizeof(LangPolicyApi));
}

#define LANG_MODULE_ENTRY(Init)                        \
  LANG_EXPORT int LangModuleInit(LangModuleApi *api) { \
    if (!LangModuleAbiReady(api)) {                    \
      return LANG_MODULE_ABI_MISMATCH;                 \
    }                                                  \
    return Init(api);                                  \
  }

// Register a LANG_FUNC_END-terminated table from a module's initialization
// function. Evaluates to non-zero when the registration failed.
#define LANG_REGISTER_FUNCTIONS(api, regs) ((api)->RegisterFunctions((api), (regs), NULL) != LANG_OK)

#ifdef __cplusplus
}
#endif

#endif  // LANG_MODULE_H
