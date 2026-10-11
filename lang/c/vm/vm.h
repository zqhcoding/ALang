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

#ifndef __VM_VM_H__
#define __VM_VM_H__

#include "common/platform.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#ifndef _WIN32
#include <pthread.h>
#endif
#ifndef _WIN32
#include <dlfcn.h>
#endif
#include <iomanip>
#include <limits>
#include <memory>
#include <set>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include <cstdio>
#include <functional>

#include "event_loop.h"
#include "api/lang_module.h"
#include "native/native_class.h"
#include "compiler/compiler.h"
#include "compiler/cache/bytecode_cache.h"
#include "ops/ops_name.h"
#include "runtime/executor.h"
#include "vm/intrinsic.h"

#include "vm/gc.h"
#include "vm/flat_hash_map.h"
#include "vm/ordered_hash_map.h"
#include "vm/sysmon.h"
#ifdef _WIN32
#include "vm/stdin_bom.h"
#endif
#include "vm/slot.h"
#include "common/stable_vector.h"

namespace lang {
namespace jit {
struct Trace;
struct TraceRecorder;
int64_t JitCallMethodRuntime(int64_t, int64_t, int64_t, int64_t, int32_t *);
int64_t JitLoadGlobal(int64_t, int32_t *);
int64_t JitNewObject(int64_t, int64_t, int64_t, int32_t *);
void JitSideExitHandler(size_t, uint32_t, uint32_t, uint32_t);
}  // namespace jit

namespace vm {
using namespace compiler;

struct Upvalue;
class UpvaluePool;
struct Frame;
struct HeapFrame;
class SysMon;
// Test-only access seam: forward declaration. JitTestAccess is defined solely
// in unit tests (tests/ut/) to construct synthetic frames/codes and drive the
// JIT trace recorder without running the interpreter. No production use.
struct JitTestAccess;
// Test-only access seam: RecursiveAddSubTestAccess is defined solely in
// tests/ut/recursive_addsub to drive VM::TryRunRecursiveAddSub with synthetic
// Code objects (shape-match / wrap-semantics coverage). No production use.
struct RecursiveAddSubTestAccess;
// Test-only access seam: CoroSliceTestAccess is defined solely in
// tests/ut/coro_slice to drive the time-slice deadline state
// (E().sliceDeadline_ arming, E().coroDeadlineBlown_, E().sliceDeadlineHit_) and
// VM::JitTickShouldYield without running full scripts. No production use.
struct CoroSliceTestAccess;
// Test-only access seam: SafepointPoolTestAccess is defined solely in
// tests/ut/safepoint_pool to drive ALang execution on non-scheduler threads
// (fresh pool execs via EnsureExecBound + CallFunctionAndReturn) for the GC
// safepoint quorum probes. No production use.
struct SafepointPoolTestAccess;

// Module API population (defined in module_api.cc)
void PopulateModuleApi(LangModuleApi *api, VM *vm, Object *namespaceObj);



// ========== Coroutine types ==========

enum CoroState {
  CORO_READY,      // Runnable - waiting to be scheduled (newly created or resumed after yield)
  CORO_RUNNING,    // Currently executing instructions (set by RunCoroSlice, cleared on yield)
  CORO_SUSPENDED,  // Cooperative yield - paused via `co yield` or intrinsic yield, resumes on next scheduler tick
  CORO_WAITING,    // I/O blocked - waiting for external event (CoroBlock), resumes via CoroUnblock callback
  CORO_DONE        // Finished execution - result available, awaiting cleanup
};

// Typed value for exception extension attributes (.path, .errno, .position...).
// Stores plain C++ values - NOT GC slots - so ExceptionInfo needs no child
// tracing. Strings are owned by the map entry itself.
struct ExceptionAttrValue {
  enum Kind { INT, FLOAT, STR } kind = INT;
  int64_t intVal = 0;
  double floatVal = 0;
  std::string strVal;

  static ExceptionAttrValue FromInt(int64_t v) {
    ExceptionAttrValue a;
    a.kind = INT;
    a.intVal = v;
    return a;
  }
  static ExceptionAttrValue FromFloat(double v) {
    ExceptionAttrValue a;
    a.kind = FLOAT;
    a.floatVal = v;
    return a;
  }
  static ExceptionAttrValue FromStr(std::string v) {
    ExceptionAttrValue a;
    a.kind = STR;
    a.strVal = std::move(v);
    return a;
  }
};

// Exception base class - used for user-thrown values (throw expr)
class Exception : public std::exception {
  std::string message_;
  Slot value_;
  ssize_t lineno_;
  int colStart_;
  int colLen_;
  std::string filename_;
  std::string className_;  // Exception subclass name (empty = default)
  // Extension attributes for typed errors (.path, .errno, .position, ...).
  // Populated by ThrowTypedErrorEx; copied into ExceptionInfo when routed.
  std::unordered_map<std::string, ExceptionAttrValue> extAttrs_;

 public:
  Exception(const std::string &msg, ssize_t lineno, int colStart = 0, int colLen = 1)
      : message_(msg), value_(Slot::Void()), lineno_(lineno), colStart_(colStart), colLen_(colLen) {}
  Exception(const std::string &msg, ssize_t lineno, int colStart, int colLen, const Slot &val)
      : message_(msg), value_(val), lineno_(lineno), colStart_(colStart), colLen_(colLen) {}
  const char *what() const noexcept override { return message_.c_str(); }
  const Slot &value() const noexcept { return value_; }
  ssize_t lineno() const noexcept { return lineno_; }
  int colStart() const noexcept { return colStart_; }
  int colLen() const noexcept { return colLen_; }
  const std::string &filename() const noexcept { return filename_; }
  void setFilename(const std::string &f) { filename_ = f; }
  const std::string &className() const noexcept { return className_; }
  void setClassName(const std::string &name) { className_ = name; }
  const std::unordered_map<std::string, ExceptionAttrValue> &extAttrs() const noexcept { return extAttrs_; }
  void setExtAttr(const std::string &name, ExceptionAttrValue val) { extAttrs_[name] = std::move(val); }
  virtual bool isRuntimeError() const noexcept { return false; }
  // Panic marker (panic()/recover(), SPEC 13.6): panic unwinding skips
  // catch handlers and runs finally landing pads only.
  bool isPanic() const noexcept { return panic_; }
  void setPanic(bool v) noexcept { panic_ = v; }
  bool panic_{false};
  // Coroutine-fault redelivery marker (set by ThrowCoroFault): the thrower
  // is re-raising ANOTHER coroutine's fault at its observation point. The
  // unobserved-fault accounting transfers along the chain: the re-raising
  // coroutine inherits the obligation so a fault chain terminates either at
  // a real observer (consumed) or at the deferred exit fatal (counted).
  bool isCoroFaultRedelivery() const noexcept { return coroFaultRedelivery_; }
  void setCoroFaultRedelivery(bool v) noexcept { coroFaultRedelivery_ = v; }
  bool coroFaultRedelivery_{false};
};

// RuntimeError - VM runtime errors (type mismatch, div by zero, etc.)
class RuntimeError : public Exception {
 public:
  RuntimeError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("RuntimeError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
  RuntimeError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen,
               const Slot &val)
      : Exception(msg, lineno, colStart, colLen, val) {
    setClassName("RuntimeError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
  bool isRuntimeError() const noexcept override { return true; }
};

// ArithmeticError - base for numeric computation errors
class ArithmeticError : public Exception {
 public:
  ArithmeticError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("ArithmeticError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// ZeroDivisionError - division or modulo by zero
class ZeroDivisionError : public ArithmeticError {
 public:
  ZeroDivisionError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : ArithmeticError(msg, filename, lineno, colStart, colLen) {
    setClassName("ZeroDivisionError");
  }
};

// TimeoutError - a bounded wait (coro wait, waitAll/waitAny) exceeded its
// deadline. The waited coroutine itself keeps running; only this observation
// failed.
class TimeoutError : public RuntimeError {
 public:
  TimeoutError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : RuntimeError(msg, filename, lineno, colStart, colLen) {
    setClassName("TimeoutError");
  }
};

// Mutex: non-reentrant, FIFO waiter queue (SPEC 13.13). The data is a raw
// C-heap allocation owned by the channel-style object (leaked at exit like
// WaitGroupData/ChannelData).
struct MutexWaiter {
  HeapFrame *hf;
  bool acquired;
};
struct MutexData {
  mutable std::mutex mu;  // guards locked/owner/waiters (parallel workers)
  bool locked{false};
  HeapFrame *owner{nullptr};
  std::deque<MutexWaiter> waiters;
  // Intrusive node for the OWNING frame's held-mutex list: the dead-owner
  // release at cancel/DONE bookkeeping walks the dying frame's list to
  // transfer or free every lock it still held. Mutated under mu by the
  // frame acquiring/releasing; read at frame death (the dying frame is
  // quiescent, and every traversal re-checks owner == hf before acting).
  MutexData *nextOwned{nullptr};
};

// Atomic int cell (SPEC 13.13): single-word RMW primitives; the M:N
// migration maps these onto std::atomic<int64_t> acquire/release.
struct AtomicData {
  std::atomic<int64_t> value{0};
};

// coScope: structured-concurrency scope (SPEC 13.13). Children are
// registered at run(); wait() joins all and applies fail-fast.
struct ScopeData {
  mutable std::mutex mu;  // guards children registration (parallel workers)
  std::vector<HeapFrame *> children;
};

// CancelledError - injected at cooperative cancellation points after
// c.cancel() (slice start / native park resume).
class CancelledError : public RuntimeError {
 public:
  CancelledError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : RuntimeError(msg, filename, lineno, colStart, colLen) {
    setClassName("CancelledError");
  }
};

// ChannelClosedError - send/recv on a closed channel (Go's channel-panic
// equivalent). recv throws only when the channel is closed AND drained.
class ChannelClosedError : public RuntimeError {
 public:
  ChannelClosedError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : RuntimeError(msg, filename, lineno, colStart, colLen) {
    setClassName("ChannelClosedError");
  }
};

// NameError - name resolution failure (undefined symbol, use before assignment)
class NameError : public Exception {
 public:
  NameError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("NameError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// IndexError - sequence subscript out of range (includes empty-container pops)
class IndexError : public Exception {
 public:
  IndexError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("IndexError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// KeyError - mapping key not found
class KeyError : public Exception {
 public:
  KeyError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("KeyError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// TypeError - operation applied to an unsuitable type (args, operands, receivers)
class TypeError : public Exception {
 public:
  TypeError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("TypeError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// ValueError - acceptable type but unacceptable value
class ValueError : public Exception {
 public:
  ValueError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("ValueError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// AttributeError - attribute/method lookup failure on an object
class AttributeError : public Exception {
 public:
  AttributeError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("AttributeError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// ImportError - module resolution/load failure at runtime (native library or
// precompiled bytecode module)
class ImportError : public Exception {
 public:
  ImportError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("ImportError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// EOFError - input stream exhausted (feedInput(void) / redirected file at
// EOF). Reserved in the taxonomy for the read-API EOF reform; wired by the
// typed >:x slot read (InstStdCin).
class EOFError : public Exception {
 public:
  EOFError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("EOFError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// NotImplementedError - reserved feature reached at runtime (spec 18.9)
class NotImplementedError : public Exception {
 public:
  NotImplementedError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("NotImplementedError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// OverflowError - numeric overflow (math.pow, int conversion out of int64 range)
class OverflowError : public Exception {
 public:
  OverflowError(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("OverflowError");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// AssertionError - assert failure
class AssertionError : public Exception {
 public:
  AssertionError(const std::string &msg, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("AssertionError");
  }
};

// StopIteration - iterator exhausted (next() past the end)
class StopIteration : public Exception {
 public:
  StopIteration(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("StopIteration");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

// SystemExit - thrown by sys.exit()/exit() (replaces std::exit)
class SystemExit : public Exception {
 public:
  SystemExit(const std::string &msg, const std::string &filename, ssize_t lineno, int colStart, int colLen)
      : Exception(msg, lineno, colStart, colLen) {
    setClassName("SystemExit");
    if (!filename.empty()) {
      setFilename(filename);
    }
  }
};

struct ExceptionHandler {
  ssize_t catchPc;        // PC for catch/finally landing pad
  ssize_t catchVarIndex;  // Symbol index for catch variable (-1 = bare catch, -2 = finally handler)
  size_t stackDepth;      // Stack depth to restore on unwinding
  size_t frameDepth;      // Frame depth to restore on unwinding
  size_t codeIndex{0};    // Code index of the frame that pushed this handler (staleness check)
  bool isFinally{false};  // True if this is a finally handler (catchVarIndex == -2)
};


struct List {
  GcHeader header;  // GC header (MUST be first field)
  std::vector<Slot, SlabAlloc<Slot>> elements;
  std::vector<int64_t, SlabAlloc<int64_t>> intElements;
  bool intMode{true};

  void FlushIntElements() {
    if (!intMode) {
      return;
    }
    elements.reserve(intElements.size());
    for (int64_t v : intElements) {
      elements.emplace_back(Slot::Int(v));
    }
    intElements.clear();
    intElements.shrink_to_fit();
    intMode = false;
  }

  size_t Len() const { return intMode ? intElements.size() : elements.size(); }
};

// Dict: insertion-ordered hash map with heterogeneous Slot keys (preserves type).
// CPython compact-dict layout: a dense entries vector (key/value pairs in
// first-insertion order) plus a sparse int32 probe index. Iteration
// (ForEach/begin()/keys()) yields entries in first-insertion order; overwriting
// an existing key keeps its original position. GC passes must visit entries
// only via entries.ForEach() -- dead (erased) entries hold no slot references.
struct Dict {
  GcHeader header;  // GC header (MUST be first field)
  OrderedHashMap<Slot, Slot, SlotHash, SlotEqual, SlabAlloc> entries;
};

// Set: hash set with heterogeneous Slot members (preserves type)
struct Set {
  GcHeader header;  // GC header (MUST be first field)
  FlatHashSet<Slot, SlotHash, SlotEqual, SlabAlloc> members;
};

// Object instance: stores attributes and reference to class definition
// Channel waiters: parked coroutines (senders carry their pinned value).
// All Slots stored here are pinned with GcRef and unpinned on removal, so
// the GC never sees an unpinned buffered value.
struct ChannelSendWaiter {
  HeapFrame *hf;
  Slot value;
  bool consumed;
  // Set by close() (not by a receiver's handoff): the parked send wakes to
  // throw ChannelClosedError - its value was dropped, not delivered.
  bool closedWake{false};
};
struct ChannelRecvWaiter {
  HeapFrame *hf;
  bool hasValue;
  Slot value;
  bool consumed;
};
struct ChannelData {
  size_t cap;
  bool closed{false};
  // Guards buffer/waiters/closed: channel ops may run on parallel worker
  // threads. Held across waiter registration but NOT across parks (a parked
  // op returns to the scheduler, releasing the lock; resume re-enters).
  mutable std::mutex mu;
  std::deque<Slot> buffer;
  std::deque<ChannelSendWaiter> sendWaiters;
  std::deque<ChannelRecvWaiter> recvWaiters;
};

struct WaitGroupData {
  int counter{0};
  mutable std::mutex mu;  // guards counter/waiters (parallel workers)
  std::vector<HeapFrame *> waiters;
};

struct Object {
  GcHeader header;        // GC header (MUST be first field)
  std::string className;  // Class name
  FlatHashMap<uint32_t, Slot, Uint32Hash, Uint32Equal, SlabAlloc>
    attrs;                           // Object attributes (interned name IDs, fast flat hash map)
  size_t classCodeIndex;             // Index to class definition in codes_
  List *listData{nullptr};           // Optional list data for list objects
  Dict *dictData{nullptr};           // Optional dict data for dict objects
  Set *setData{nullptr};             // Optional set data for set objects
  WaitGroupData *waitData{nullptr};  // Optional waitGroup data
  MutexData *mutexData{nullptr};     // mutex() payload
  AtomicData *atomicData{nullptr};   // atomic() payload
  ScopeData *scopeData{nullptr};     // coScope() payload
  ChannelData *chanData{nullptr};    // Optional channel data (channel objects)
  // Generator object payload: the suspended HeapFrame of a generator function
  // call. GC-managed - pinned (GcRef) while referenced here, released when the
  // object dies (destructor + the gc.cc child-clearing paths).
  HeapFrame *generatorHf{nullptr};
  std::vector<Slot, SlabAlloc<Slot>> flatAttrs;

  // The waitGroup payload is a raw C-heap allocation (unlike listData/dictData/
  // setData, which are GC-managed), so it must be deleted here. UnrefChildSlots
  // and ClearChildSlots delete it BEFORE calling this destructor and null the
  // pointer; this destructor is the safety net for objects freed outside those
  // paths (SPEC 21.7: native payloads tied to the object lifetime).
  ~Object() {
    if (generatorHf != nullptr) {
      GcUnref(reinterpret_cast<GcHeader *>(generatorHf));
      generatorHf = nullptr;
    }
    delete waitData;
    waitData = nullptr;
  }
};

// Lazy iterator kinds. Each maps to how `next()` advances the iterator.
enum IteratorKind {
  IteratorInvalid = 0,
  IteratorList,       // forward over a List (index-based)
  IteratorDict,       // forward over a Dict's keys (insertion-ordered)
  IteratorSet,        // forward over a Set's members
  IteratorStr,        // forward over a GcString (codepoint-based)
  IteratorBytes,      // forward over a GcBytes (byte-based)
  IteratorReversed,   // backward over a List
  IteratorEnumerate,  // wraps a source iterator, yields (index, value) pairs
  IteratorZip,        // wraps N source iterators, yields lists of values
  IteratorMap,        // wraps a function + N source iterators
  IteratorFilter,     // wraps a predicate function + source iterator
  IteratorGenerator,  // wraps a generator function's HeapFrame (iter(gen))
  IteratorNative,     // callback-driven generator created via module_api
};

// Iterator object: GC-managed lazy iterator backing the iter()/next() protocol.
// `container` holds the underlying GC object (List/Dict/Set/GcString/GcBytes
// or a source Iterator for Enumerate/Zip/Map/Filter). `slots` holds extra
// GC slots (e.g. map/filter callables, zip sources) that must be traced.
struct Iterator {
  GcHeader header;  // GC header (MUST be first field)
  IteratorKind kind{IteratorInvalid};
  GcHeader *container{nullptr};  // GC object being iterated (GcRef'd)
  int64_t index{0};              // current position
  // Extra slots referenced by the iterator (callables for map/filter, source
  // iterators for enumerate/zip). GcRef'd/GcUnref'd manually.
  std::vector<Slot, SlabAlloc<Slot>> slots;
  // Native generator source (IteratorNative only), created via the module_api
  // MakeNativeIterator entry. The module owns nativeCtx; the VM invokes next
  // on each advance and destroy exactly once when the iterator is collected.
  // Contract: slots produced by next must be freshly created GC objects or
  // value slots - the nativeCtx must NOT hold GC references (the VM does not
  // trace through it).
  void *nativeCtx{nullptr};
  bool (*nativeNext)(void *nativeCtx, LangSlot *out){nullptr};
  void (*nativeDestroy)(void *nativeCtx){nullptr};

  ~Iterator() {
    if (kind == IteratorNative && nativeDestroy != nullptr) {
      void *ctx = nativeCtx;
      nativeCtx = nullptr;
      nativeDestroy(ctx);
    }
  }

  void Reset() {
    index = 0;
    slots.clear();
    container = nullptr;
    kind = IteratorInvalid;
  }
};

template <>
struct GcTypeFor<lang::vm::Iterator> {
  static constexpr GcType value = GcType_Iterator;
};


struct Upvalue {
  Slot *stackPtr;                // Points to frame slot while frame is alive (open)
  Slot heapValue;                // Value copy after frame is destroyed (closed)
  bool isClosed;                 // true after frame owning the variable is destroyed
  Upvalue *next;                 // Linked list for E().openUpvalues_ management
  std::atomic<int> refcount{0};  // Number of references (E().openUpvalues_ chain + closures);
                                 // atomic: closures carrying the upvalue cross scheduler threads
  Upvalue *prevAll{nullptr};     // Intrusive list of all live upvalues (for GC tracing)
  Upvalue *nextAll{nullptr};     // Intrusive list of all live upvalues (for GC tracing)

  void retain() { refcount.fetch_add(1, std::memory_order_relaxed); }
  void release() {
    if (refcount.fetch_sub(1, std::memory_order_acq_rel) == 1) {
      // Mark for removal by the next GC sweep's upvalue-reaping pass. We do
      // not delete here because release() can be called from inside the GC
      // sweep itself (ClearChildSlots -> Slot::~Slot -> CallableExt::~ -> release),
      // and deleting now would invalidate the allUpvalues_ list mid-iteration.
      // The reaper in GcCollector::Collect removes and frees it.
      isClosed = true;  // ensure no longer traced via E().openUpvalues_ chain
      stackPtr = nullptr;
    }
  }
};

// Dedupe index for closure captures resolved from NON-frame storage (module
// or object attrs maps, FlatHashMap bucket slots). Cell upvalues snapshot the
// value at capture time and are shared by the sibling closures created during
// the same frame's execution; the map holds one retain per entry and releases
// it when destroyed (frame reuse or frame stack teardown). Closures keep their
// own retains, so surviving cells outlive the map. Keyed by interned name id:
// within one frame's execution every capture of a given free name resolves to
// the same nearest source, so name-keyed sharing matches the capture semantics.
struct FrameCaptureCells {
  std::unordered_map<uint32_t, Upvalue *> cells;
  ~FrameCaptureCells();
};

class UpvaluePool {
 public:
  Upvalue *NewUpvalue() {
    auto *uv = new Upvalue();
    // Link into allUpvalues_ head
    uv->nextAll = allUpvalues_;
    if (allUpvalues_ != nullptr) {
      allUpvalues_->prevAll = uv;
    }
    allUpvalues_ = uv;
    return uv;
  }

  Upvalue **NewUpvaluePtrArray(size_t count) {
    // Owned by the caller (CallableExt); deleted in ~CallableExt. Safe because
    // the call mechanism retains the closure in the callee frame's
    // retainedCallable field (see InstDoCall), so ~CallableExt cannot run while
    // E().frame_->upvalues references the array.
    return new Upvalue *[count]();
  }

  // Walk the all-upvalues list. Used by GcMarkRoots to trace captured values
  // held in closed upvalues, and by the reaper to free dead upvalues.
  template <typename F>
  void ForEachUpvalue(F fn) const {
    for (Upvalue *uv = allUpvalues_; uv != nullptr; uv = uv->nextAll) {
      fn(uv);
    }
  }

  // Reap upvalues with refcount == 0. Called from GcCollector::Collect after
  // SweepPhase so the heapValue Slot's GcUnref happens on a captured object
  // that was marked alive (traced via this list in GcMarkRoots), not on
  // already-swept memory.
  void ReapDeadUpvalues() {
    Upvalue *uv = allUpvalues_;
    while (uv != nullptr) {
      Upvalue *next = uv->nextAll;
      if (uv->refcount.load(std::memory_order_relaxed) == 0) {
        // Unlink from allUpvalues_
        if (uv->prevAll != nullptr) {
          uv->prevAll->nextAll = uv->nextAll;
        } else {
          allUpvalues_ = uv->nextAll;
        }
        if (uv->nextAll != nullptr) {
          uv->nextAll->prevAll = uv->prevAll;
        }
        // Delete (heapValue Slot destructor GcUnref's captured GC object)
        delete uv;
      }
      uv = next;
    }
  }

  // Release the E().openUpvalues_ chain's reference on each open upvalue.
  // Called from EmergencyReleaseAll / ~VM before the pool is destroyed.
  void ReleaseAllOpen() {
    // Two passes to avoid use-after-free on closure<->upvalue cycles
    // (self-recursion, mutual recursion): releasing a heapValue can cascade
    // (Slot release -> CallableExt::~ -> release on other upvalues), so first
    // release every heapValue while every upvalue is still alive, then delete
    // all upvalues in a second pass with empty heapValues. Called from ~VM
    // after GcCollector::ReleaseAll, so heapValues holding GC objects already
    // reference freed memory - use ReleaseAndClear (CallableExt/NativeFunc
    // only) rather than ~Slot to avoid GcUnref on freed objects.
    for (Upvalue *uv = allUpvalues_; uv != nullptr; uv = uv->nextAll) {
      Slot::ReleaseAndClear(uv->heapValue);
    }
    Upvalue *uv = allUpvalues_;
    while (uv != nullptr) {
      Upvalue *next = uv->nextAll;
      delete uv;
      uv = next;
    }
    allUpvalues_ = nullptr;
  }

  void Clear() { ReleaseAllOpen(); }

 private:
  Upvalue *allUpvalues_{nullptr};
};


struct Frame {
  CodeType type;
  size_t code;
  size_t pc{0};
  SlotStack slots;         // Slot stack (operand stack).
  std::vector<Slot> vars;  // Variables by offset.
  std::unique_ptr<std::unordered_map<std::string, Slot>> names;
  std::unique_ptr<std::unordered_map<std::string, ssize_t>> symbolIndex;
  // Capture cells for closures created while this frame executes and whose
  // free variables resolved to non-frame storage (attrs maps). See
  // FrameCaptureCells. Reset on frame reuse; surviving cells are kept alive
  // by the closures that reference them.
  std::unique_ptr<FrameCaptureCells> captureCells;
  Upvalue **upvalues{nullptr};  // Upvalue pointer array for closure variables
  Slot retainedCallable;        // Holds the callable slot alive for the callee frame's
                                // lifetime - InstDoCall pops the function slot from the
                                // caller's stack right after CallCode pushes the callee
                                // frame but before the callee runs; without this anchor,
                                // a temporary closure (e.g. step1(5)(10)) would be freed
                                // at that pop, leaving E().frame_->upvalues dangling.
  Object *moduleObject{nullptr};
  bool returnModuleToCaller{false};
  bool cacheModule{false};
  std::unique_ptr<std::unordered_map<std::string, Slot>> initializerOverrides;
  std::unique_ptr<std::unordered_set<std::string>> usedInitializerOverrides;
  const InstCall *instsBase{nullptr};  // Cached codes_[code].insts.data() for fast AnchorIP
  size_t instsCount{0};                // Cached codes_[code].insts.size()
  size_t numVars{0};                   // Cached codes_[code].symbols.size()
  size_t numArgs{0};                   // Cached codes_[code].argNames.size()
  std::unique_ptr<std::vector<size_t>> returnStack;
  std::unique_ptr<std::vector<Slot>> savedVars;

  std::unordered_map<std::string, Slot> &Names() {
    if (names == nullptr) {
      names = std::make_unique<std::unordered_map<std::string, Slot>>();
    }
    return *names;
  }
  std::unordered_map<std::string, ssize_t> &SymbolIndex() {
    if (symbolIndex == nullptr) {
      symbolIndex = std::make_unique<std::unordered_map<std::string, ssize_t>>();
    }
    return *symbolIndex;
  }
  std::unordered_map<std::string, Slot> &InitializerOverrides() {
    if (initializerOverrides == nullptr) {
      initializerOverrides = std::make_unique<std::unordered_map<std::string, Slot>>();
    }
    return *initializerOverrides;
  }
  std::unordered_set<std::string> &UsedInitializerOverrides() {
    if (usedInitializerOverrides == nullptr) {
      usedInitializerOverrides = std::make_unique<std::unordered_set<std::string>>();
    }
    return *usedInitializerOverrides;
  }
  std::vector<size_t> &ReturnStack() {
    if (returnStack == nullptr) {
      returnStack = std::make_unique<std::vector<size_t>>();
    }
    return *returnStack;
  }
  std::vector<Slot> &SavedVars() {
    if (savedVars == nullptr) {
      savedVars = std::make_unique<std::vector<Slot>>();
    }
    return *savedVars;
  }
};

// Coroutine native-context wrapper: pairs a native module's opaque context
// pointer with the module's cleanup function. Stored in HeapFrame's
// coroNativeContext via the CoroBlockWithCleanup API. On VM shutdown,
// CleanupCoroNativeContexts walks the heap and invokes cleanup on each,
// freeing native state (e.g., timer/IO contexts) that would otherwise leak
// when a coroutine is abandoned in CORO_WAITING at process exit.
struct CoroNativeContextEntry {
  void *ctx{nullptr};
  void (*cleanup)(void *ctx){nullptr};
  // Cancel-time release: the coroutine abandoned this park (the resume will
  // never come). Set via CoroBlockWithCleanup2. May run on any thread and
  // must not throw: the module cancels its wake sources (timers / fd
  // watchers) and drops the park's own reference. When null, the cancel
  // consume defers to the shutdown cleanup (the context stays alive - the
  // module could not safely release it mid-run).
  void (*abandon)(void *ctx){nullptr};
};

// Pending stdout write of a coroutine parked on a full output buffer
// (cooperative stdout, see VM::WriteStdoutCooperative). Held in the parked
// coroutine's coroNativeContext so the re-executed instruction continues
// from where it stopped instead of duplicating output.
struct StdoutWriteState {
  std::string data;  // full payload
  size_t off{0};     // bytes already written
};

struct HeapFrame : public GcHeader {
  // Lifecycle state. Atomic: the wake path (CoroUnblock) claims the
  // WAITING->READY transition with a compare-exchange and the scheduler claim
  // (worker pop / coordinator pump) claims READY->RUNNING the same way, so a
  // second concurrent wake or claim loses the CAS instead of double-running
  // the frame. Reads compile through the implicit operator T(); only writes
  // need explicit .store().
  std::atomic<CoroState> state{CORO_READY};
  // Atomic lifecycle transitions. Return false when another thread won.
  bool TryTransition(CoroState from, CoroState to) {
    CoroState expected = from;
    bool ok = state.compare_exchange_strong(expected, to, std::memory_order_acq_rel);
    if (ok && CoroStateTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] trans hf=%p id=%llu %d->%d\n", (void *)this, (unsigned long long)logCoroId,
                   (int)from, (int)to);
    }
    return ok;
  }
  void ForceState(CoroState to) {
    if (CoroStateTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] force hf=%p id=%llu ->%d\n", (void *)this, (unsigned long long)logCoroId,
                   (int)to);
    }
    state.store(to, std::memory_order_release);
  }
  static bool CoroStateTraceEnabled() {
    static const bool on = std::getenv("AL_CO_STATE_TRACE") != nullptr;
    return on;
  }
  std::vector<Frame> stack;  // Complete call stack for this coroutine
  size_t stackDepth{0};      // Current frame depth into stack
  size_t retryPc{0};         // For I/O retry
  Slot result;
  // Fault marker: set when the coroutine died from an uncaught exception. At
  // that point `result` carries the raw exception value and `faultMessage`
  // the pre-formatted rethrow message; every .result observation must rethrow
  // (idempotently) instead of returning the raw value. Never set on the
  // normal completion path.
  bool faulted{false};
  // Bare-yield park marker (SPEC 13.8): set when a slice ends because the
  // coroutine itself executed `yield` (not when a slice budget preempted it),
  // cleared whenever the frame is dispatched again. The legacy round-robin
  // skips these in the pass that immediately follows a main-coroutine yield,
  // so the parked-at-yield observation is deterministic under cooperative
  // single-worker scheduling; every other pass dispatches them normally.
  bool yieldParked{false};
  // Steady-clock ms when the coroutine parked via its own bare `yield`. The
  // rotation keeps yield-parked coroutines frozen (they must observe
  // "suspended" until an observer drives them, SPEC 13.8) with two releases:
  // the pump target being BLOCKED (the rotation is the only progress source,
  // e.g. a waitGroup worker yielding between increments) and a starvation
  // valve (coroutines parked longer than kYieldParkFreezeMs run again so
  // abandoned frames stay collectable and no yield-parked coroutine can be
  // starved into a wedged observation chain).
  int64_t yieldParkedAtMs{0};
  // True while this fault's unobserved-fault accounting is outstanding
  // (incremented at FinishCoro when nobody observed it, consumed by the
  // first user observation). Guards the global counter against
  // double-decrements from idempotent repeat observations and from faults
  // that were never counted.
  bool faultCountedUnobserved{false};
  // Exactly-once gate for the DONE bookkeeping (FinishCoro): the frame can
  // complete on several paths (worker pop, assist drive, legacy sweeps) and
  // any of them may run the teardown; the GcUnref and the unobserved-fault
  // accounting must each run exactly once. Atomic: concurrent completers
  // (two assist drivers racing the final slice) exchange for the win.
  std::atomic<bool> finishBookkeeping{false};
  // Slice ownership: true while a runner holds this frame's stack swapped
  // into its own frameStack_. Set after the claim + swap, cleared after the
  // swap-back. The RunCoroSlice entry exemption (same-thread JIT nested
  // re-entry) checks this instead of the stale `currentCoro_ == hf` proxy  --
  // c4897bb1's currentCoro_ restore made the proxy fire on stale values,
  // bypassing the claim CAS and producing a real double-run under stress.
  std::atomic<bool> sliceActive{false};
  // Wait-cycle chain exemption: set when this fault is a cycle detection or
  // its re-delivery along an observation chain. Exempt faults never enter
  // the unobserved-fault accounting (every cycle member echoes the same
  // deterministic error; the all-parked residual is deadlock-detection
  // territory, not a lost-error report).
  bool faultExemptUnobserved{false};
  std::string faultMessage;
  std::string faultClassName;  // Original Exception subclass ("" = plain RuntimeError)
  // Typed extension attributes recorded at fault time (SystemExit .code,
  // socket .errno, ...): ThrowCoroFault rebuilds them at the observer - the
  // frame's result slot does not carry them for raw typed throws (no value
  // slot), so the attrs must be persisted on the frame itself.
  std::unordered_map<std::string, ExceptionAttrValue> faultExtAttrs;
  // Saved native function context for I/O resume. When the native function
  // used CoroBlockWithCleanup, the raw void* is wrapped in a heap-allocated
  // CoroNativeContextEntry (ctx + cleanup) so VM shutdown can dispatch the
  // correct per-call cleanup. When the native function used plain CoroBlock,
  // the raw void* is stored directly and is owned by the native module.
  void *coroNativeContext{nullptr};
  bool coroNativeContextWrapped{false};  // True when coroNativeContext points to a CoroNativeContextEntry
  bool coroResumingNative{false};        // True when re-dispatching yielded native instruction
  // input(prompt) bookkeeping: the prompt is emitted before the intrinsic
  // can park on stdin, and the park rewinds the pc back to the instruction
  // start - the flag suppresses a second prompt emission on every wake
  // re-dispatch until the line is consumed.
  bool inputPromptDone{false};
  // Opaque channelSelect state (lang::vm::ChannelSelectState, defined in
  // vm.cc) while the coroutine is parked in channelSelect.
  void *selectState{nullptr};
  // Channel the coroutine is parked on (recv/send waiter registered), for
  // cancellation-time detach. Set by HandleChannelMethod's park paths.
  void *parkedChannel{nullptr};
  // Mutex / waitGroup the coroutine is parked on (waiter registered), for
  // cancellation-time detach. Set by the respective park paths.
  MutexData *mutexState{nullptr};  // Mutex park state while lock() blocks
  // Head of the intrusive list of mutexes this frame currently OWNS (see
  // MutexData::nextOwned): the dead-owner release walks it at cancel/DONE.
  MutexData *ownedMutexes{nullptr};
  void *parkedWg{nullptr};     // WaitGroup park state while wait() blocks
  void *wgWaitState{nullptr};  // Opaque vm::WgWaitState while a wg.wait() timeout timer is armed
  // Opaque vm::WaitAnyParkState while parked in a worker-context waitAny
  // (the multi-target result-wait park with its deadline timer).
  void *waitAnyState{nullptr};
  // True while this frame holds an entry in VM::nativeParkedCoros_. A native
  // wait (CoroBlock/CoroBlockWithCleanup) re-parks the SAME frame on every
  // call (e.g. a read loop), so the park registry must dedup on this flag or
  // the list grows by one duplicate per wait call and the exit-time prune
  // turns into a quadratic memmove storm.
  bool nativeParked{false};
  // True while a cancelled native park keeps its registry pin on purpose:
  // the module's late completion still holds the raw frame pointer, so the
  // frame must stay alive until that completion arrives (CoroUnblock's
  // reject path consumes the marker and drops the pin). Guarded by
  // parkedCorosMutex_ like nativeParked.
  bool nativeParkAbandoned{false};
  // Cooperative cancellation: set by c.cancel() from any thread; consumed at
  // the next slice start / native park resume (CancelledError). Atomic with
  // an exchange consume: a plain load-then-clear pair could drop a cancel
  // that lands between the two accesses.
  std::atomic<bool> cancelRequested{false};
  AtomicData *atomicData{nullptr};  // atomic() payload
  ScopeData *scopeData{nullptr};    // coScope() payload
  // Generator function frame (Code.isGenerator): created SUSPENDED by the
  // call site, advanced step-by-step by next()/for-in via DriveGeneratorStep.
  // Never enqueued in readyQueue_ - the scheduler does not own it.
  bool isGenerator{false};
  bool generatorYielded{false};  // Set by Inst_Yield (offset=1) so the step driver stops at the yield
  std::vector<ExceptionHandler> exceptionHandlers;  // Persisted across coroutine slices
  Slot thrownValue;                // Exception value persisted across coroutine slices (for bare rethrow)
  Upvalue *openUpvalues{nullptr};  // Open upvalue chain persisted across coroutine slices
  // Monotonic id for log-line C<id> tagging; lazily assigned on the first
  // RunCoroSlice entry. Stable per coroutine instance (unlike the object
  // address, which the GC may reuse for a later coroutine).
  uint64_t logCoroId{0};
  // Parallel-runtime result waiters: coroutines parked in RunCoroUntilDone
  // waiting for this one to reach CORO_DONE. Guarded by the scheduler mutex
  // (only touched in parallel mode); woken by FinishCoro.
  std::vector<HeapFrame *> resultWaiters;
  // Park teardown handshake (parallel runtime): a coroutine parked via
  // CoroBlock is INSIDE an active slice until the parking thread's slice-end
  // swap-back completes. CoroUnblock from another thread during that window
  // must NOT enqueue the coroutine (the resume slice would race the
  // teardown's stack save) - it defers via deferredWake, and the parking
  // thread flushes the enqueue after its own swap-back.
  std::atomic<bool> parkTeardown{false};
  std::atomic<bool> deferredWake{false};
  // Original throw position of a faulted coroutine (parallel runtime: the
  // observing thread rethrows with the THROWER's position, not its own).
  std::string faultFilename;
  ssize_t faultLineno{0};
  int faultColStart{0};
  int faultColLen{1};
  // Set at spawn time when the coroutine was handed to the parallel
  // scheduler: immutable afterwards, so any thread may read it without a
  // lock. Main-owned coroutines (mainCoro, exit-handler ephemerals) stay
  // false and are executed only on the main thread.
  bool schedOwned{false};
  // Native completion callback (parallel runtime): invoked exactly once at
  // CORO_DONE with the result slot, on the thread that ran the final slice.
  // 'faulted' is true when the coroutine ended with an uncaught exception -
  // the result slot is then meaningless. Cleared after invocation. Non-GC:
  // owns no heap references.
  std::function<void(Slot &, bool)> onComplete;
  // Executor id of the last runner (work-stealing affinity; -1 = none).
  // Written only by the runner between slices, read by schedulers under the
  // scheduler mutex.
  std::atomic<int> lastRunner{-1};
  // Observer pin (parallel runtime): when this coroutine registers in a
  // target's resultWaiters it also GcRefs the target and records it here.
  // The worker's FinishCoro may free the target the moment it completes -
  // without the pin an observer that parked (scope.result, .result on a
  // handle-less child) would read faultMessage/result from freed memory.
  // Released by ReleaseResultPin after the observer reads the outcome.
  HeapFrame *resultPinFor{nullptr};
  // Spawn-time closure anchor (co on a function expression): keeps the
  // spawned closure (and through it its captured upvalues) alive for the
  // coroutine's whole life - the spawn pops the temporary closure slot off
  // the operand stack, so without this anchor a parked coroutine's captured
  // variables could be reaped mid-wait. Cleared when the coroutine finishes.
  Slot retainedClosure;
  // Set by coScope.run: the scope is a registered observer of this child
  // (fail-fast delivers at wait), so its fault is never "unobserved" even
  // before sc.wait parks.
  std::atomic<bool> scopeObserved{false};
  HeapFrame();
  ~HeapFrame();

  // Leak-diagnosis counters (AL_FRAME_TRACE=1 prints create/destroy deltas
  // to stderr every 5000th construction). Namespace-scope storage in vm.cc.
  static std::atomic<uint64_t> traceCreated;
  static std::atomic<uint64_t> traceDestroyed;
};

template <>
struct GcTypeFor<lang::vm::HeapFrame> {
  static constexpr GcType value = GcType_HeapFrame;
};

// Exception info: stores caught exception metadata for SlotException slots.
struct ExceptionInfo {
  GcHeader header;
  std::string filename;
  std::string message;
  std::string className;  // Exception subclass name (e.g. "FileNotFoundError"); empty = "Exception"
  ssize_t lineno;
  int colStart;
  int colLen;
  // Extension attributes set by typed throws (e.g. OSError .path/.errno,
  // JSONDecodeError .position/.line/.col/.doc). Exposed via e.<name>.
  std::unordered_map<std::string, ExceptionAttrValue> extAttrs;
  // panic()/recover(): panic marker + the original panic payload (GC-traced).
  bool panic{false};
  Slot payload;
};

template <>
struct GcTypeFor<lang::vm::ExceptionInfo> {
  static constexpr GcType value = GcType_ExceptionInfo;
};

// Exception class hierarchy: maps subclass name -> parent class name.
// Used by InstTypeCheck for MRO-based catch matching and by the native-class
// registration so every built-in exception type is user-constructible
// (`throw TimeoutError("...")`, catch filters already match the same table).
// "Exception" is the root (parent = "").
inline const std::unordered_map<std::string, const char *> &ExceptionHierarchy() {
  static const std::unordered_map<std::string, const char *> hierarchy = {
    {"RuntimeError", "Exception"},
    {"SystemExit", "Exception"},
    {"StopIteration", "Exception"},
    {"Error", "Exception"},
    {"AssertionError", "Error"},
    {"AttributeError", "Exception"},
    {"TypeError", "Error"},
    {"ValueError", "Error"},
    {"ArithmeticError", "Exception"},
    {"ZeroDivisionError", "ArithmeticError"},
    {"OverflowError", "ArithmeticError"},
    {"DomainError", "ArithmeticError"},
    {"FloatingPointError", "ArithmeticError"},
    {"NameError", "Exception"},
    {"LookupError", "Exception"},
    {"IndexError", "LookupError"},
    {"KeyError", "LookupError"},
    {"NotImplementedError", "RuntimeError"},
    {"RecursionError", "RuntimeError"},
    {"MemoryError", "Exception"},
    {"KeyboardInterrupt", "Exception"},
    {"ImportError", "Exception"},
    {"EOFError", "Exception"},
    {"OSError", "Error"},
    {"FileNotFoundError", "OSError"},
    {"PermissionError", "OSError"},
    {"FileExistsError", "OSError"},
    {"IsADirectoryError", "OSError"},
    {"NotADirectoryError", "OSError"},
    {"TimeoutError", "OSError"},
    {"ConnectionError", "OSError"},
    {"ConnectionRefusedError", "ConnectionError"},
    {"VerifyError", "ConnectionError"},
    {"ConnectionResetError", "ConnectionError"},
    {"BrokenPipeError", "ConnectionError"},
    {"DnsError", "OSError"},
    {"ProcessError", "OSError"},
    {"ParseError", "Error"},
    {"JSONDecodeError", "ParseError"},
    {"RegexError", "ParseError"},
    {"SyntaxError", "ParseError"},
    {"UnicodeError", "ValueError"},
    {"ChannelClosedError", "RuntimeError"},
    {"CancelledError", "RuntimeError"},
    {"Exception", ""},
  };
  return hierarchy;
}

// Deterministic iteration order for registration sites: the global symbol
// pool order must be stable across compiles (bytecode caches embed their
// own pool, but reproducible builds keep diagnostics comparable).
inline std::vector<std::string> ExceptionClassNames() {
  std::vector<std::string> names;
  names.reserve(ExceptionHierarchy().size());
  for (const auto &entry : ExceptionHierarchy()) {
    names.push_back(entry.first);
  }
  std::sort(names.begin(), names.end());
  return names;
}

inline const char *ExceptionParent(const std::string &className) {
  const auto &hierarchy = ExceptionHierarchy();
  auto it = hierarchy.find(className);
  if (it != hierarchy.end()) {
    return it->second;
  }
  return nullptr;
}

// Check if className is a subclass of (or equal to) expectedType.
inline bool IsExceptionSubclassOf(const std::string &className, const std::string &expectedType) {
  std::string current = className.empty() ? std::string("Exception") : className;
  for (int i = 0; i < 32 && !current.empty(); ++i) {  // depth limit to prevent cycles
    if (current == expectedType) {
      return true;
    }
    const char *parent = ExceptionParent(current);
    if (parent == nullptr || parent[0] == '\0') {
      return false;
    }
    current = parent;
  }
  return false;
}

// Spec sec.18.1.6 / sec.26.1: typed exception string representations include the
// class name ("<file:line:col>: <TypeName>: <message>") so caught-str output
// matches the top-level ReportException rendering. Only the root Exception
// class and user-thrown plain values render bare ("<file:line:col>: <message>").
inline bool ExceptionStrIncludesClassName(const ExceptionInfo *info) {
  return info != nullptr && !info->className.empty() && info->className != "Exception";
}

inline const char *GetSlotTypeStr(const Slot &slot) {
  switch (slot.Type()) {
    case SlotBool: {
      return "bool";
    }
    case SlotInt: {
      return "int";
    }
    case SlotFloat: {
      return "float";
    }
    case SlotString: {
      return "str";
    }
    case SlotBytes: {
      return "bytes";
    }
    case SlotFunction: {
      return "function";
    }
    case SlotGraph: {
      return "graph";
    }
    case SlotClass: {
      return "class";
    }
    case SlotNativeClass: {
      return "class";
    }
    case SlotIterator: {
      return "iterator";
    }
    case SlotModule: {
      return "module";
    }
    case SlotObject: {
      return "object";
    }
    case SlotVoid: {
      return "void";
    }
    case SlotTensor: {
      return "tensor";
    }
    case SlotOps: {
      return "ops";
    }
    case SlotIntrinsic: {
      return "intrinsic";
    }
    case SlotTypeType: {
      return "type";
    }
    case SlotCoro: {
      return "coro";
    }
    case SlotPtr: {
      return "ptr";
    }
    case SlotNativeFunc: {
      return "native";
    }
    case SlotException: {
      auto *info = reinterpret_cast<ExceptionInfo *>(slot.GetPtr());
      if (info != nullptr && !info->className.empty()) {
        return info->className.c_str();
      }
      return "exception";
    }
    case SlotInvalid: {
      return "<invalid>";
    }
    default:
      // unknown
      return "<unknown>";
  }
}

// Convert type name string to SlotType for type checking
inline SlotType GetSlotTypeFromName(const std::string &typeName) {
  // Canonical lowercase spellings only (plus the `string` alias) - case
  // variants are rejected at compile time by the annotation legality check.
  if (typeName == "int") {
    return SlotInt;
  } else if (typeName == "float") {
    return SlotFloat;
  } else if (typeName == "bool") {
    return SlotBool;
  } else if (typeName == "string" || typeName == "str") {
    return SlotString;
  } else if (typeName == "bytes") {
    return SlotBytes;
  } else if (typeName == "list") {
    return SlotObject;  // list is stored as Object with listData
  } else if (typeName == "set") {
    return SlotObject;  // set is stored as Object with setData
  } else if (typeName == "dict") {
    return SlotObject;  // dict is stored as Object with dictData
  } else if (typeName == "tensor") {
    return SlotTensor;
  } else if (typeName == "void") {
    return SlotVoid;
  }
  return SlotInvalid;  // Unknown type
}

void AppendSlotStrRecursive(const Slot &slot, std::string &result, int depth = 0);

inline void GetSlotStr(const Slot &slot, std::stringstream &ss) {
  switch (slot.Type()) {
    case SlotBool: {
      ss << (slot.GetBool() ? "true" : "false");
      break;
    }
    case SlotInt: {
      ss << std::to_string(slot.GetInt());
      break;
    }
    case SlotFloat: {
      ss << std::setprecision(std::numeric_limits<double>::max_digits10) << slot.GetFloat();
      break;
    }
    case SlotString: {
      GcString *gs = slot.GetString();
      if (gs) {
        ss << gs->data;
      }
      break;
    }
    case SlotBytes: {
      GcBytes *gb = slot.GetBytes();
      if (gb) {
        ss.write(gb->data.data(), gb->data.size());
      }
      break;
    }
    case SlotObject: {
      std::string tmp;
      AppendSlotStrRecursive(slot, tmp, 0);
      ss << tmp;
      break;
    }
    case SlotFunction: {
      ss << "function:" << slot.GetCallable();
      break;
    }
    case SlotGraph: {
      ss << "graph:" << slot.GetCallable();
      break;
    }
    case SlotClass: {
      ss << "class:" << slot.GetCallable();
      break;
    }
    case SlotNativeClass: {
      ss << "native:" << slot.GetNativeClassIndex();
      break;
    }
    case SlotModule: {
      ss << "module:" << slot.GetOffset();
      break;
    }
    case SlotVoid: {
      ss << "void";
      break;
    }
    case SlotTensor: {
      ss << "tensor:" << slot.GetObject();
      break;
    }
    case SlotOps: {
      ss << "ops:" << ops::ToStr(slot.GetOp());
      break;
    }
    case SlotIntrinsic: {
      ss << "intrinsic:" << slot.GetObject();
      break;
    }
    case SlotTypeType: {
      GcString *gs = slot.GetString();
      if (gs) {
        ss << gs->data;
      }
      break;
    }
    case SlotPtr: {
      ss << "<ptr:" << slot.GetPtr() << ">";
      break;
    }
    case SlotException: {
      auto *ex = slot.GetException();
      if (ex != nullptr) {
        ss << ex->filename << ":" << ex->lineno << ":" << ex->colStart << ": ";
        if (ExceptionStrIncludesClassName(ex)) {
          ss << ex->className << ": ";
        }
        ss << ex->message;
      } else {
        ss << "<null exception>";
      }
      break;
    }
    case SlotIterator: {
      ss << "<iterator>";
      break;
    }
    case SlotInvalid: {
      ss << "<invalid>";
      break;
    }
    default:
      ss << "<unknown>(" << slot.Type() << ")";
  }
}

inline std::string ToString(const Slot &slot) {
  std::stringstream ss;
  GetSlotStr(slot, ss);
  return ss.str();
}

// Fast string helpers for concatenation (avoid stringstream overhead)
inline size_t GetSlotStrLen(const Slot &slot) {
  switch (slot.Type()) {
    case SlotBool:
      return (slot.GetBool() ? 4 : 5);
    case SlotInt:
      return std::to_string(slot.GetInt()).size();
    case SlotFloat:
      return 24;
    case SlotString:
    case SlotTypeType: {
      GcString *gs = slot.GetString();
      return gs != nullptr ? gs->data.size() : 0;
    }
    case SlotBytes: {
      GcBytes *gb = slot.GetBytes();
      return gb != nullptr ? gb->data.size() : 0;
    }
    case SlotPtr:
      return 24;
    case SlotCoro:
      return 10;
    case SlotNativeFunc:
      return 8;
    case SlotException:
      return 56;  // "<file:line:col>[: ClassName]: message" hint (reserve only)
    case SlotIterator:
      return 8;  // "<iterator>"
    default:
      return 16;
  }
}

template <typename CharAlloc>
inline void AppendSlotStr(const Slot &slot, std::basic_string<char, std::char_traits<char>, CharAlloc> &result) {
  switch (slot.Type()) {
    case SlotBool:
      result += (slot.GetBool() ? "true" : "false");
      break;
    case SlotInt:
      result += std::to_string(slot.GetInt());
      break;
    case SlotFloat: {
      std::stringstream ss;
      ss << std::setprecision(std::numeric_limits<double>::max_digits10) << slot.GetFloat();
      result += ss.str();
      break;
    }
    case SlotString:
    case SlotTypeType: {
      GcString *gs = slot.GetString();
      if (gs != nullptr) {
        result.append(gs->data.data(), gs->data.size());
      }
      break;
    }
    case SlotBytes: {
      GcBytes *gb = slot.GetBytes();
      if (gb != nullptr) {
        result.append(gb->data.data(), gb->data.size());
      }
      break;
    }
    case SlotObject: {
      std::string tmp;
      AppendSlotStrRecursive(slot, tmp, 0);
      result.append(tmp);
      break;
    }
    case SlotPtr: {
      char buf[32];
      snprintf(buf, sizeof(buf), "<ptr:%p>", slot.GetPtr());
      result += buf;
      break;
    }
    case SlotException: {
      auto *ex = slot.GetException();
      if (ex != nullptr) {
        result += ex->filename;
        result += ':';
        result += std::to_string(ex->lineno);
        result += ':';
        result += std::to_string(ex->colStart);
        result += ':';
        result += ' ';
        if (ExceptionStrIncludesClassName(ex)) {
          result += ex->className;
          result += ": ";
        }
        result += ex->message;
      } else {
        result += "<null exception>";
      }
      break;
    }
    case SlotCoro:
      result += "<coroutine>";
      break;
    case SlotNativeFunc:
      result += "<native>";
      break;
    case SlotIterator:
      result += "<iterator>";
      break;
    default:
      result += "<unknown>";
      break;
  }
}

// String pools live in gc.h (GcStringPool, GcNew/GcCollector).

// Result of consuming a line from the VM's input queue. kLine: `out` holds a
// complete line ready for the caller. kEof: the input stream is closed
// (feedInput(void) or real stdin EOF) and no bytes remain -- out is empty;
// callers map kEof to their EOF contract (readLine/input -> void, typed
// >:x slots -> EOFError). kBlock:
// no complete line is available - any partially-consumed single-character
// keystroke fragments were restored to the queue, and the caller should block
// (or, in non-coroutine context, read stdin directly).
enum class QueueLineResult { kLine, kEof, kBlock };

// Unwinds out of the current slice after a worker-side park (result wait):
// the coroutine state is already CORO_WAITING with a rewound pc; RunCoroSlice
// catches this and runs its normal save-state path so the instruction
// re-dispatches on wake. Internal control-flow signal, never escapes the VM.
struct CoroParkedSignal {};

// Per-thread interpreter execution context. Every member here is touched by
// the instruction dispatch loop and its helpers; they live in one struct so
// the parallel scheduler (AL_CO_MAXPROCS > 1) can give each worker thread its own
// execution state while sharing one GC heap and one module/class metadata set.
// The JIT hot-path caches are per-executor on purpose: each worker records and
// compiles its own traces against the shared read-only Code objects.
struct VMExec {
  // ==== Coroutine slice state ====
  HeapFrame *currentCoro_ = nullptr;  // Tracks executing coroutine during RunCoroSlice
  // sliceDeadlineHit_ marks "this slice must end at the next loop-condition
  // check". It is consumed ONLY by the slice loop conditions - never read by
  // instruction handlers. This split matters: coroYieldRequested_ doubles as
  // the "native call yielded, resume will re-dispatch this instruction"
  // protocol flag (InstCallMethodImm erases a stack slot when it sees it), so
  // pre-setting it before instruction dispatch corrupts the operand stack of
  // normally-completing native calls.
  bool coroYieldRequested_{false};
  bool sliceDeadlineHit_{false};
  // Time-slice state. sliceDeadline_ is armed by RunCoroSlice (default
  // epoch = not armed: main-code dispatch loops skip deadline checks).
  // coroDeadlineBlown_ marks that a nested native callback (comparator,
  // mapper, ...) overstayed the deadline; the enclosing slice yields at its
  // next check instead of interrupting the callback mid-flight (forcing a
  // yield there would hand the native caller a bogus Void result).
  // Both are saved/restored by RunCoroSlice (nested slices from JIT method
  // calls must not leak state into the enclosing slice).
  std::chrono::steady_clock::time_point sliceDeadline_{};
  bool coroDeadlineBlown_{false};
  // ==== SysMon observation state (sysmon-thread reads; sysmon.cc) ====
  // Wall-clock start (steady-clock microseconds) of the live slice: armed
  // right after RunCoroSlice's claim, restored/cleared at slice end. 0 = no
  // slice is running on this executor.
  std::atomic<int64_t> sliceStartUs{0};
  // Dispatched-instruction counter: one relaxed increment per dispatched
  // instruction (interpreter main loop, nested native-callback loop) and one
  // per JIT back-edge tick. An advancing tick = computing (the SysMon's
  // preemption criterion); a tick frozen across SysMon polls while a slice
  // is live = the executor is parked inside a native call (the retake
  // criterion).
  std::atomic<uint64_t> dispatchTick{0};
  // SysMon probe state (written only by the single sysmon thread): the
  // dispatch tick observed at the previous poll, and the timestamp the
  // freeze was first seen (0 = not frozen).
  std::atomic<uint64_t> probeLastTick{0};
  std::atomic<int64_t> probeFrozenSinceUs{0};
  // Scheduler queue affinity of this executor's owner: workers get their
  // MnWorkerLoop-assigned id; the main thread owns localQueues[0]. -1 =
  // unregistered (pool execs never run slices). Read by the SysMon's retake
  // scan under the scheduler lock.
  int schedWorkerId{-1};
#ifndef _WIN32
  // pthread handle of the thread bound to this executor: the SysMon's
  // targeted SIGURG destination (BindExec records it; the main thread is
  // signaled via vmPthread_ instead).
  pthread_t sysThread{};
#endif
  // panic()/recover(): recover() inside a finally consumed the in-flight
  // panic; the landing pad's bare re-throw becomes a no-op (InstThrow).
  bool panicRecovered_{false};
  // Set by MnWorkerLoop around its TOP-LEVEL slice calls: a fault in such a
  // slice has no observer on this thread (the observer reads it via .result),
  // so the slice-end rethrow is suppressed. Nested slices (generator drives,
  // legacy nested RunCoroUntilDone) clear it around their calls because
  // their faults propagate to an enclosing dispatch.
  bool sliceNoObserver_{false};
  // Coroutine currently driven as an OBSERVATION target by this thread
  // (RunCoroUntilDone's drive loop, the parallel assist loop, or a
  // generator drive). A fault surfacing from that exact frame is delivered
  // to the observing context by re-throwing; a fault from any other slice
  // (pump round-robin) is contained on the handle and delivered when an
  // observer actually arrives - the parallel deferred-fatal contract.
  HeapFrame *observerDriveTarget_{nullptr};
  // Coroutine GC safety - points to the saved main stack during RunCoroSlice
  // execution so GcMarkRoots can trace it. nullptr when no coroutine runs.
  std::vector<Frame> *coroSavedStack_{nullptr};
  // Depth of nested ALang execution inside a native call (CallFunctionAndReturn
  // re-entered while an outer native invocation is still on the stack, e.g. a
  // chunk callback invoked from within http.post's blocked native frame). The
  // coroutine wait slot (retryPc + coroNativeContext) is single: a CoroBlock
  // while an outer native call is in flight overwrites the outer wait's state
  // and corrupts the resume. Blocking is therefore forbidden at depth > 0;
  // the cooperative-stdout parks degrade to a synchronous wait instead.
  int nestedNativeDepth_ = 0;
  // Depth of nested coroutine wait-drive pumps (RunCoroUntilDone re-entered
  // while an outer drive is still on the native stack: chain of `co X();
  // X.wait()` inside the driven coroutine's slice). Each level pins
  // RunCoroUntilDone + RunCoroSlice native frames (tens of KB), so the
  // recursion has a hard native-stack budget - without accounting, a chain
  // ~91 deep exhausts the 8MB main stack and dies on the guard page (silent
  // SIGBUS/SIGILL, the abort forensics included). Capped at
  // maxWaitDriveDepth_ (AL_CO_WAIT_CHAIN_DEPTH); the excess raises a
  // catchable RuntimeError aligned with the AL_RECURSION_LIMIT contract.
  int nestedDriveDepth_ = 0;

  // ==== Interpreter execution state ====
  std::vector<Frame> frameStack_;
  size_t frameDepth_{0};  // Top of stack (0 = empty, frameDepth_ - 1 = current frame)
  Frame *frame_{nullptr};
  // Instruction pointer cache: avoids a 3-pointer dereference chain per
  // instruction. ip_ points to the current instruction, ipEnd_ marks the end
  // of the instruction array. Updated on frame transitions and jumps.
  const InstCall *ip_{nullptr};
  const InstCall *ipEnd_{nullptr};
  Upvalue *openUpvalues_{nullptr};
  // Flag for threaded dispatch: set by InstReturnVal when it may trigger
  // module-level exit.
  bool moduleReturnedFlag_{false};
  // Exception handling state
  std::vector<ExceptionHandler> exceptionHandlers_;
  Slot thrownValue_;
  // Inline cache: key = (codeIndex << 32) | pc, value = {frameDepth, varIndex, isValid}
  // Separate from Code struct to avoid modifying const codes_.
  // frameDepth is a DISTANCE from the frame-stack top; only 0 (the current
  // frame) may be cached or hit - (code, pc) does not identify an activation,
  // and a d > 0 entry would read/write whatever inactive or unrelated frame
  // now sits at that distance (frames are recycled at the same array index).
  Uint64FlatMap<std::tuple<ssize_t, ssize_t, bool>> inlineCache_;
  // Store inline cache: key = (codeIndex << 32) | pc, value = {frameDepth, varIndex, isVars}
  // Same current-frame-only (frameDepth == 0) rule as inlineCache_.
  Uint64FlatMap<std::tuple<ssize_t, ssize_t, bool>> storeCache_;
  // Method-name cache: GcString* -> intern id (per-exec: parallel workers
  // insert concurrently, a shared unguarded map corrupted under Rehash).
  Uint64FlatMap<uint32_t> methodNameGsCache;
  // Single-char cache for str[i] subscript - pre-interned ASCII chars (0-127).
  // Avoids Intern hash lookup + GcNew for the most common character access pattern.
  GcString *singleCharCache_[128]{nullptr};

  // ==== JIT state (per-executor: each worker records/compiles its own traces) ====
  int lastTraceLineno_{0};  // Tracks line changes to suppress redundant "line" events
  std::unordered_map<uint64_t, uint32_t> hotCounters_;
  Uint64FlatMap<jit::Trace *> jitTraceCache_;
  Uint64FlatSet untraceable_;
  jit::TraceRecorder *jitRecorder_{nullptr};
  bool jitRecording_{false};

  // Coroutine exception info - preserved across stack swap for diagnostic
  // propagation (per-executor: faults are recorded and rethrown on the
  // executing thread; cross-thread observers read the HeapFrame fault fields).
  std::string coroExceptionMsg;
  ;
  std::string coroExceptionClassName;  // preserves original Exception subclass (e.g. SystemExit)
  std::unordered_map<std::string, ExceptionAttrValue> coroExceptionExtAttrs;  // e.g. SystemExit .code
  std::string coroExceptionFilename;
  ssize_t coroExceptionLineno{0};
  int coroExceptionColStart{0};
  int coroExceptionColLen{1};
  Slot coroExceptionValue;
  // Module-var dirty list for the single-runtime sync-back: RunCoroSlice's
  // end-of-slice copy (coro root vars -> the sync partner's module frame)
  // must only write slots THIS slice actually stored. Without it a
  // coroutine that never touched a module var still wrote back its
  // spawn-time copy, clobbering the main coroutine's interim updates
  // (module-level counters silently reset mid-run).
  std::vector<ssize_t> syncedVarWrites_;
  // Safepoint-quorum membership nesting for pool execs: the outermost
  // CallFunctionAndReturn on a pool thread joins the barrier quorum
  // (sched_->poolMembers) and the same call's exit leaves it; nested calls
  // must not double-count. Executor threads (schedWorkerId >= 0) are
  // permanent members and never touch this counter. Kept at the struct tail:
  // inserting fields into VMExec's middle shifts every interpreter-hot
  // member and changes which padding an (as yet unlocated) latent over-write
  // lands on.
  int poolQuorumDepth_{0};

  // Re-anchor the instruction pointer cache after frame transitions or jumps.
  void AnchorIP() {
    ip_ = frame_->instsBase + frame_->pc;
    ipEnd_ = frame_->instsBase + frame_->instsCount;
  }
};

// M:N coroutine scheduler (AL_CO_MN=1 with AL_CO_MAXPROCS > 1): workers pull
// runnable HeapFrames from a FIFO queue guarded by one mutex. The main thread
// stays the coordinator: it runs the event loop pumps and also executes
// slices, so every I/O completion callback and park/unpark bookkeeping keeps
// happening on the main thread exactly as in the single-worker runtime;
// workers only execute bytecode slices on the shared heap. Worker execution
// contexts are registered here so the safepoint GC can trace them and so
// coroutines() introspection can enumerate them.
struct CoroScheduler {
  std::mutex mu;
  std::condition_variable cv;
  // Work-stealing queues (AL_CO_MAXPROCS > 1): each executor owns a local deque
  // (index 0 = the main thread) and steals from other owners when its own is
  // empty. The global queue holds coroutines with no affinity (no runner yet
  // or shutdown mid-flight). All access is under mu - the slice granularity
  // (100 instructions / 2ms) makes lock contention negligible.
  std::vector<std::deque<HeapFrame *>> localQueues;
  std::deque<HeapFrame *> globalQueue;
  bool shutdown{false};
  // Exit policy for shutdown: true (default) drains every queue before the
  // workers stop; false (fatal exit paths) abandons queued work at the next
  // slice boundary - a coroutine that requeues itself forever (busy loop)
  // would otherwise keep the queues non-empty and hang the shutdown join.
  bool drainOnShutdown{true};
  // Worker liveness: idleCount counts workers blocked on cv waiting for work;
  // safepointCount counts workers that stopped at the GC safepoint barrier.
  int idleCount{0};
  int safepointCount{0};
  // GC safepoint handshake: a worker (or the main thread) sets gcRequested;
  // the LAST thread to arrive at the barrier (safepointCount == totalWorkers)
  // runs the collection and clears gcRequested/gcDone.
  bool gcRequested{false};
  std::atomic<bool> gcPendingFlag_{false};  // lock-free fast path for slice checks
  // Collection gate: true while the last arriver is running mark+sweep.
  // Arrivals during a collection must not increment the barrier count (the
  // collector's own increment still holds it at totalWorkers, so a plain
  // count==total check would fire a SECOND concurrent collection and
  // corrupt the heap list). Such arrivals wait on gcCv without counting.
  bool collecting{false};
  int totalWorkers{1};
  std::condition_variable gcCv;
  // Executors registered by running worker threads (each worker's private
  // VMExec, plus the main thread's while it executes slices).
  std::vector<VMExec *> execs;
  // Drive targets held in C++ locals across safepoints by the assist loop
  // in RunCoroUntilDone (MnPullIfQueued removes them from every queue and
  // no park registry holds them between slices). Guarded by mu; traced by
  // GcMarkRoots so the sweep cannot free an in-flight drive target.
  std::vector<HeapFrame *> inFlightDrives_;
  // Per-worker phase tag for hang diagnosis (index = workerId-1; the
  // watchdog dump prints these). Guarded by phaseMutex_ for the vector
  // itself; the atomics are written lock-free by the workers.
  std::mutex phaseMutex_;
  std::vector<std::atomic<int> *> workerPhase_;
  // Collection statistics for hang diagnosis (watchdog dump).
  std::atomic<int64_t> collectCount_{0};
  std::atomic<int64_t> collectInFlight_{0};
  std::atomic<int64_t> collectStartMs_{0};
  // Dynamic safepoint membership for pool-thread executors (threads executing
  // ALang via CallFunctionAndReturn outside the worker set - module-API hosts
  // and native-module callbacks): poolMembers counts threads currently inside
  // ALang execution (joined at the outermost call, left at its exit, both
  // under mu), poolArrived counts those already parked at the barrier this
  // round. The collection quorum is
  //   safepointCount == totalWorkers && poolArrived == poolMembers.
  // Modeled after the Go runtime's P-token STW handshake. Tail-placed with
  // quorumReached so inserting them does not shift the hot handshake fields.
  // Atomic so the global-vars lock decision (LockGlobalVars) can check it
  // on hot paths without taking mu; mutated under mu only.
  std::atomic<int> poolMembers{0};
  int poolArrived{0};
  // Set when a pool participant's arrival (or a member's leave - a leaving
  // thread can complete the quorum exactly like Go's entersyscall handback)
  // satisfies the quorum while every executor is already parked. The first
  // executor to wake claims the collection (quorumReached is claimed and
  // cleared under mu); pool participants never collect - GcMarkRoots walks
  // coordinator-only structures.
  bool quorumReached{false};

  // Push onto a coroutine's affinity queue (its last runner's local deque) or
  // the global queue when it has none. Dedup scans every queue: a duplicate
  // entry would let two workers run the same suspended coroutine. A RUNNING
  // coroutine is skipped: its runner owns the stack right now and re-enqueues
  // it at slice end - racing wakeups (e.g. data + timeout arriving together)
  // must not create a second queue entry that another worker would pop and
  // double-run while the stack lives in the first runner's exec.
  void Enqueue(HeapFrame *hf) {
    {
      std::lock_guard<std::mutex> lock(mu);
      if (hf->state == CORO_RUNNING || hf->state == CORO_DONE) {
        return;
      }
      if (IsQueued(hf)) {
        return;
      }
      int owner = hf->lastRunner.load(std::memory_order_relaxed);
      if (owner < 0 || owner >= static_cast<int>(localQueues.size())) {
        globalQueue.push_back(hf);
      } else {
        localQueues[static_cast<size_t>(owner)].push_back(hf);
      }
    }
    cv.notify_one();
  }

  // Pop for one executor: usually the own local deque first, then the global
  // queue, then steal from other executors' deques (oldest first). Every 61st
  // tick the global queue is checked FIRST (Go's scheduling trick) so a
  // coroutine that immediately requeues into its own local deque cannot
  // starve globally-queued siblings. Returns nullptr when everything is
  // drained (caller waits on cv).
  HeapFrame *PopFor(int workerId, uint64_t tick) {
    if (workerId < 0 || workerId >= static_cast<int>(localQueues.size())) {
      return nullptr;
    }
    auto &local = localQueues[static_cast<size_t>(workerId)];
    if (tick % 61 == 0 && !globalQueue.empty()) {
      HeapFrame *hf = globalQueue.front();
      globalQueue.pop_front();
      return hf;
    }
    if (!local.empty()) {
      HeapFrame *hf = local.front();
      local.pop_front();
      return hf;
    }
    if (!globalQueue.empty()) {
      HeapFrame *hf = globalQueue.front();
      globalQueue.pop_front();
      return hf;
    }
    // Steal: scan other executors round-robin starting at the next one.
    int n = static_cast<int>(localQueues.size());
    for (int step = 1; step < n; ++step) {
      int victim = (workerId + step) % n;
      auto &dq = localQueues[static_cast<size_t>(victim)];
      if (!dq.empty()) {
        HeapFrame *hf = dq.front();
        dq.pop_front();
        return hf;
      }
    }
    return nullptr;
  }

  bool AllQueuesEmpty() const {
    if (!globalQueue.empty()) {
      return false;
    }
    for (const auto &dq : localQueues) {
      if (!dq.empty()) {
        return false;
      }
    }
    return true;
  }

  // Queue-membership check across all deques and the global queue. Called
  // under mu. Per-deque dedup alone cannot prevent two workers from popping
  // the same coroutine when racing wakeups enqueue it into different queues.
  bool IsQueued(HeapFrame *hf) {
    if (std::find(globalQueue.begin(), globalQueue.end(), hf) != globalQueue.end()) {
      return true;
    }
    for (auto &dq : localQueues) {
      if (std::find(dq.begin(), dq.end(), hf) != dq.end()) {
        return true;
      }
    }
    return false;
  }

 private:
};

class VM {
  friend struct jit::TraceRecorder;
  friend class SysMon;
  // Unit-test access seam (see forward declaration above).
  friend struct JitTestAccess;
  // Unit-test access seam (see forward declaration above).
  friend struct RecursiveAddSubTestAccess;
  // Unit-test access seam (see forward declaration above).
  friend struct CoroSliceTestAccess;
  // Unit-test access seam (see forward declaration above).
  friend struct SafepointPoolTestAccess;

 public:
  // Per-thread shallow clones of the shared LangModuleApi structs (parallel
  // runtime): the per-call mutable fields live in the clone, so concurrent
  // native calls from different workers no longer race or serialize behind
  // long-lived blocking calls (http.serve). Function pointers and stable
  // context pointers are shared with the original. Public because the GC
  // collector's finalizer pass (gc.cc CallFinalizer) runs module __finalize
  // natives on its own thread/clone instead of mutating the shared struct.
  LangModuleApi *CloneApiForThread(LangModuleApi *orig);

  // Accessors for StdinReadyCallback (static function needs public access)
  // stdinMutex_-guarded: the callback runs on the main thread while reader
  // coros (any worker) consume inputQueue_ concurrently. The guard also
  // orders a push against a reader's park registration - the re-check the
  // parking sites perform under the same lock sees every push that landed
  // before the registration.
  void PushInputQueue(const std::string &s) {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    inputQueue_.push_back(s);
  }
#ifdef _WIN32
  // Strip a stream-head UTF-8 BOM (EF BB BF) that may span multiple reads.
  // Windows byte-mode pipes deliver ReadFile completions with only the bytes
  // buffered at that moment, so the first chunk can be a 1-2 byte BOM prefix;
  // the per-chunk StripStdinBom helper cannot reassemble it. Delegates to
  // stdinBomState_ (see vm/stdin_bom.h). Windows event-loop path only.
  void StripStdinBomCrossChunk(std::string &chunk);
  // Windows event-loop EOF: an unconfirmed 1-2 byte BOM prefix is real data
  // once the stream cannot continue. Returns true and moves it into `out`
  // when held; the caller must push `out` BEFORE the EOF sentinel. See
  // vm/stdin_bom.h.
  bool FlushStdinBomPending(std::string &out) { return stdinBomState_.FlushPending(out); }
#endif
  // Mark the input stream closed (real stdin EOF): readers see kEof/void
  // once the queued bytes are drained. See inputClosed_.
  void MarkInputClosed() {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    inputClosed_ = true;
  }
  bool IsInputClosed() const {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    return inputClosed_;
  }
  void DetachStdinWatcher();
  // Stdin park bookkeeping is cross-thread in the parallel runtime (workers
  // park; the main-thread stdin callback wakes). Mutations and snapshots go
  // through stdinMutex_.
  void ClearStdinBlockedCoros() {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    stdinBlockedCoros_.clear();
  }
  bool HasStdinBlockedCoros() {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    return !stdinBlockedCoros_.empty();
  }
  // Swap semantics are correct for the WAKE (woken readers re-register
  // through their parking site's registration critical section when no data
  // is ready) but the GC root walk needs the registry intact: a swap-out
  // during a trace would unpin every parked reader for the remainder of that
  // cycle.
  std::vector<HeapFrame *> TakeStdinBlockedCoros() {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    std::vector<HeapFrame *> out;
    out.swap(stdinBlockedCoros_);
    return out;
  }
  std::vector<HeapFrame *> CopyStdinBlockedCoros() {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    return stdinBlockedCoros_;
  }
  // Remove a frame's stdin park registration (cancel injection and DONE
  // bookkeeping): a stale entry would CoroUnblock freed memory at the next
  // feedInput/StdinReadyCallback wake.
  void EraseStdinBlockedCoro(HeapFrame *hf) {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    stdinBlockedCoros_.erase(std::remove(stdinBlockedCoros_.begin(), stdinBlockedCoros_.end(), hf),
                             stdinBlockedCoros_.end());
  }
  // Accessors for StdoutWritableCallback (static function needs public access)
  // Stdout park bookkeeping is cross-thread under the parallel runtime
  // (workers park; the main-thread writability callback drains).
  void AddStdoutBlockedCoro(HeapFrame *hf) {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    stdoutBlockedCoros_.push_back(hf);
  }
  // Drop the stdout writability watch when no parked writers remain. The
  // empty-check and the stdoutWatching_ flip happen under stdoutStateMutex_
  // so a concurrent EAGAIN park (which decides under the same lock whether
  // the watch needs registering) can never slip between: either the park is
  // already visible and the watch stays, or the park sees the flipped flag
  // and registers a fresh watch that this dismiss can no longer undo (the
  // registration is posted to the loop thread and runs in a later pass than
  // this dismiss's UnwatchFd). Returns true when the watch was dropped.
  // MUST be called on the event loop's own thread; UnwatchFd runs OUTSIDE
  // the mutex (it waits for concurrent dispatches to end - holding the
  // mutex across it would invert against the park path and deadlock).
  bool StdoutWatchDismissIfIdle();
  void ClearStdoutBlockedCoros() {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    stdoutBlockedCoros_.clear();
  }
  // Non-destructive snapshot: the drain and the GC root walk need the park
  // registry INTACT (a swap-out would lose writers that parked mid-snapshot
  // and strand every coroutine parked across a GC cycle).
  std::vector<HeapFrame *> CopyStdoutBlockedCoros() {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    return stdoutBlockedCoros_;
  }
  void SetStdoutWatching(bool v) { stdoutWatching_.store(v, std::memory_order_release); }
  bool IsStdoutWatching() { return stdoutWatching_.load(std::memory_order_acquire); }
  void EraseStdoutBlockedCoro(HeapFrame *hf);
  // Push the remaining bytes of every coroutine parked on a full stdout
  // buffer, now that fd 1 is writable. Called from the stdout-writable event
  // callback - running on the VM thread but OUTSIDE any coroutine bytecode -
  // so the parked write drains without resuming the owning coroutine.
  // Writers whose remainder was fully written are appended to `drained`
  // (their slot stays intact for the unblock that follows); writers that hit
  // EAGAIN again stay parked with their context untouched.
  void CompleteParkedStdoutWrites(std::vector<HeapFrame *> *drained);
  // Shutdown flush for the cooperative stdout writer: drain every parked
  // writer's remainder and flip fd 1 back to its original blocking mode.
  // Both halves close a silent byte-loss window at process end: (1) a writer
  // parked at exit holds unsent bytes that would be freed with it, and (2)
  // on macOS a pty write that succeeds under O_NONBLOCK leaves the bytes in
  // the tty outq until the next kernel-driven transfer - if the process
  // exits right after such a write, the tty teardown discards the
  // un-transferred remainder (reproduced deterministically; flipping back to
  // blocking delivers the same bytes). Called from ~VM and
  // EmergencyReleaseAll so every exit shape is covered.
  void RestoreStdoutAtExit();
  // Cooperative stdout write ownership (see WriteStdoutCooperative): exactly
  // one coroutine may have a stdout write in flight, so a write parked
  // mid-string on a full buffer can never interleave with another
  // coroutine's write (which would move the terminal cursor and corrupt
  // the remainder). Waiters park in InstStdCout and are woken one by one
  // as the owner releases.
  void AddStdoutLockWaiter(HeapFrame *hf) {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    stdoutLockWaiters_.push_back(hf);
  }
  lang::EventLoop *GetEventLoop() const { return eventLoop_; }

  VM() = delete;
  VM(Compiler *compiler, bool singleFunctionMode = false);
  VM(const std::vector<Code> &codes, const std::string &filename = "<cached>", bool singleFunctionMode = false);
  // Register a native class: name, attr names, and factory function.
  void RegisterNativeClass(const std::string &name, const std::vector<std::string> &attrNames,
                           native::NativeClassFactory factory);

  virtual ~VM();

  // Pre-load module codes from Compiler to avoid runtime re-compilation/deserialization.
  // Called before Run() so InstLoadModule finds modules already in moduleRegistry_.
  void PreLoadModules(const std::unordered_map<std::string, std::vector<Code>> &moduleCodesMap);

  // Initialize event loop and register VM blocking pump
  void InitEventLoop();
  void InitNameInternIds();
  void InternCodeSymbols(size_t fromIdx);
  void PreInternCodeStringConstants(Code &code);
  // VM blocking pump - runs lang::EventLoop until a coroutine is unblocked
  static void VMBlockingPump(void *ctx);

  Result Run(const std::vector<Argument> &args = std::vector<Argument>());
  // Spawn a child coroutine directly from C++ (native modules, http.serve
  // handler mode): schedOwned, driven by the parallel scheduler; onComplete
  // fires exactly once at CORO_DONE with the result slot ('faulted' true on
  // an uncaught exception).
  Slot SpawnFunctionCoro(size_t codeIndex, Object *moduleObject, Upvalue **upvalues, const std::vector<Slot> &callArgs,
                         std::function<void(Slot &, bool)> onComplete);

  // Intern a C string into the VM's string pool (for native module API)
  GcString *InternString(const char *str) { return stringPool_.Intern(str); }

  // Create a string for runtime data (module returns, ToString, f-strings,
  // input/readLine/readRaw). Runtime data is NEVER interned: the intern pool
  // never evicts, so interning would permanently root every unique short
  // string (interpolated log lines, request keys, stdin lines) and grow RSS
  // without bound in long-lived hosts. Unique strings are reclaimed by GC
  // once unreachable. Compile-time constants, identifiers/names and the
  // eval-only InternDeep keep their dedicated Intern paths.
  GcString *MakeDataString(std::string &&s) { return stringPool_.StoreUnique(std::move(s)); }

  uint32_t InternName(const std::string &name) { return nameIntern_.Intern(name); }
  uint32_t InternName(const char *name) { return nameIntern_.Intern(name); }
  uint32_t FindNameId(const std::string &name) const { return nameIntern_.FindId(name); }
  const std::string &NameFromId(uint32_t id) const { return nameIntern_.GetString(id); }
  static constexpr uint32_t kUnknownNameId = StringInternTable::kUnknownId;

  uint32_t SymInternId(size_t codeIndex, ssize_t offset) const {
    return codes_[codeIndex].symInternIds[static_cast<size_t>(offset)];
  }
  uint32_t LenNameId() {
    if (lenNameId_ == 0) {
      lenNameId_ = nameIntern_.Intern("len");
    }
    return lenNameId_;
  }
  uint32_t NameAttrId() {
    if (nameAttrId_ == 0) {
      nameAttrId_ = nameIntern_.Intern("name");
    }
    return nameAttrId_;
  }
  uint32_t ResultAttrId() {
    if (resultAttrId_ == 0) {
      resultAttrId_ = nameIntern_.Intern("result");
    }
    return resultAttrId_;
  }
  uint32_t DoneAttrId() {
    if (doneAttrId_ == 0) {
      doneAttrId_ = nameIntern_.Intern("done");
    }
    return doneAttrId_;
  }
  uint32_t StateAttrId() {
    if (stateAttrId_ == 0) {
      stateAttrId_ = nameIntern_.Intern("state");
    }
    return stateAttrId_;
  }
  uint32_t MessageAttrId() {
    if (messageAttrId_ == 0) {
      messageAttrId_ = nameIntern_.Intern("message");
    }
    return messageAttrId_;
  }
  uint32_t FilenameAttrId() {
    if (filenameAttrId_ == 0) {
      filenameAttrId_ = nameIntern_.Intern("filename");
    }
    return filenameAttrId_;
  }
  uint32_t LinenoAttrId() {
    if (linenoAttrId_ == 0) {
      linenoAttrId_ = nameIntern_.Intern("lineno");
    }
    return linenoAttrId_;
  }
  uint32_t ColStartAttrId() {
    if (colStartAttrId_ == 0) {
      colStartAttrId_ = nameIntern_.Intern("colStart");
    }
    return colStartAttrId_;
  }
  uint32_t ColLenAttrId() {
    if (colLenAttrId_ == 0) {
      colLenAttrId_ = nameIntern_.Intern("colLen");
    }
    return colLenAttrId_;
  }
  uint32_t ClassNameAttrId() {
    if (classNameAttrId_ == 0) {
      classNameAttrId_ = nameIntern_.Intern("className");
    }
    return classNameAttrId_;
  }
  uint32_t SymInternId(ssize_t offset) const { return SymInternId(E().frame_->code, offset); }

  // Fast path for single-char string - uses pre-interned ASCII cache
  GcString *InternChar(char c) {
    unsigned char uc = static_cast<unsigned char>(c);
    if (uc < 128) {
      if (E().singleCharCache_[uc] == nullptr) {
        E().singleCharCache_[uc] = stringPool_.Intern(std::string(1, c));
      }
      return E().singleCharCache_[uc];
    }
    return stringPool_.Intern(std::string(1, c));
  }

  runtime::GraphExecutor &graphExecutor() {
    if (!graphExecutor_) {
      graphExecutor_ = std::make_unique<runtime::GraphExecutor>();
    }
    return *graphExecutor_;
  }

 private:
  // === Base instructions (instruction.list order) ===
  void InstLoadConst(ssize_t offset);
  void InstLoadName(ssize_t offset);
  void InstStoreName(ssize_t offset);
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
  void InstLoadLocal(ssize_t offset) __attribute__((always_inline));
  void InstStoreLocal(ssize_t offset);
  void InstDeclareVar(ssize_t offset);
  void InstLoadGlobal(ssize_t offset);
  void InstStoreGlobal(ssize_t offset);
  void InstLoadIntrin(ssize_t offset);
  void InstLoadOps(ssize_t offset);
  void InstPopTop(ssize_t offset);
  void InstBinaryAdd(ssize_t offset);
  void InstBinarySub(ssize_t offset);
  void InstBinaryMul(ssize_t offset);
  void InstBinaryDiv(ssize_t offset);
  void InstBinaryMod(ssize_t offset);
  void InstBinaryBitwiseAnd(ssize_t offset);
  void InstBinaryBitwiseOr(ssize_t offset);
  void InstBinaryBitwiseXor(ssize_t offset);
  void InstBinaryShiftLeft(ssize_t offset);
  void InstBinaryShiftRight(ssize_t offset);
  void InstUnaryMinus(ssize_t offset);
  void InstUnaryNot(ssize_t offset);
  void InstDoCall(ssize_t offset);
  void InstCallIntrin(ssize_t offset);
  void InstCallOps(ssize_t offset);
  // Advance an iterator one step, storing the yielded value in valueSlot.
  // Throws StopIteration when the iterator is exhausted. Used by next() and by
  // iterator-consuming intrinsics (list(x), enumerate, ...).
  void AdvanceIterator(Iterator *it, Slot &valueSlot);
  void InstReturnVal(ssize_t offset);
  void InstDefineFunc(ssize_t offset);
  void InstDefineGraph(ssize_t offset);
  void InstEnterBlock(ssize_t offset);
  void InstCompare(ssize_t offset);
  void InstJumpTrue(ssize_t offset);
  void InstJumpFalse(ssize_t offset);
  void InstJump(ssize_t offset);
  void InstCallDirect(ssize_t offset);
  void InstCallDirectLocalConstSub(ssize_t offset);
  void InstStdCin(ssize_t offset);
  void InstStdCout(ssize_t offset);
  // Cooperative stdout: writes st->data[st->off..] to fd 1 without ever
  // blocking the VM thread. On a full output buffer the current coroutine
  // parks (remaining state kept in its coroNativeContext) and the
  // instruction re-executes on writability; returns true when fully
  // written. Legacy contexts (no coroutine or no event loop) fall back to
  // the old blocking write.
  bool WriteStdoutCooperative(StdoutWriteState *st);
  // Returns and clears the parked-write state of the current coroutine when
  // InstStdCout/print re-executes after a stdout park; nullptr otherwise.
  StdoutWriteState *TakeStdoutResumeState();
  void InstDefineClass(ssize_t offset);
  // One-time method-table link for cross-module inherited methods (DefineClass).
  void LinkClassMethods(size_t classCodeIndex);
  // Resolve a base class binding to its class code index (SIZE_MAX when the
  // binding is missing or not a class). Cross-module aware: base bindings live
  // in the defining module's namespace attrs (import statements / class
  // definitions); the entry-globals scan remains as a fallback.
  size_t FindBaseClassCodeIndex(size_t classCodeIndex, const std::string &baseName);
  // Typed catch filter for SlotObject values (SPEC sec.18.1.5 rule 2): resolve
  // the user-visible type name exactly like type() (list/dict/set, module,
  // class name) and honor the "declared class or subclass" contract via the
  // base-class chain.
  bool ObjectTypeMatchesCatchFilter(Object *obj, const std::string &expectedType);
  void InstNewObject(ssize_t offset);
  void InstLoadAttr(ssize_t offset);
  void InstStoreAttr(ssize_t offset);
  void InstLoadAttrImm(ssize_t offset);
  void InstStoreAttrImm(ssize_t offset);
  // Remap a flat attribute index of an inherited method (methodCodeIndex layout)
  // to the object's class layout. Returns the input index unchanged when the
  // method is not inherited or the layouts match at that index.
  size_t RemapAttrFlatIdx(size_t flatIdx, const Object *obj, size_t methodCodeIndex);
  void InstLoadSubscript(ssize_t offset);
  void InstForInAdvance(ssize_t offset);
  void InstStoreSubscript(ssize_t offset);
  void InstLoadSlice(ssize_t offset);
  void InstStoreSlice(ssize_t offset);
  // Built-in method IDs for Inst_CallBuiltinMethod. Must match kBuiltinMethodNames_ order.
  enum BuiltinMethod : uint8_t {
    BUILTIN_APPEND = 0,
    BUILTIN_POP = 1,
    BUILTIN_ADD = 2,
    BUILTIN_CONTAINS = 3,
    BUILTIN_GET = 4,
    BUILTIN_PUT = 5,
    BUILTIN_LEN = 6,
    BUILTIN_REMOVE = 7,
  };
  static constexpr const char *kBuiltinMethodNames_[8] = {"append", "pop", "add", "contains",
                                                          "get",    "put", "len", "remove"};

  void InstCallMethod(ssize_t offset);
  void InstCallMethodImm(ssize_t offset);
  // Resolve an attribute slot for method-style dispatch: dynamic attributes
  // live in obj->attrs, declared attributes in obj->flatAttrs (InstStoreAttr
  // writes declared names there without touching the attrs map). Returns
  // nullptr when the name is absent or holds no value slot.
  const Slot *FindAttrForCall(Object *obj, uint32_t attrId);
  // Resolve the per-instance method closure that carries captured upvalues
  // (methods referencing enclosing function locals get a fresh closure per
  // instance, stored in flatAttrs under the method's symbol slot). Returns
  // nullptr when the receiver holds no closure with upvalues for this method.
  CallableExt *FindMethodClosureWithUpvalues(Object *obj, uint32_t methodId);
  void InstLoadLocalCallMethodImm(ssize_t offset);
  void InstLoadLocalAttrImm(ssize_t offset);
  void InstLoadLocalStoreAttrImm(ssize_t offset);
  void InstLoadAttrReturn(ssize_t offset);
  void InstCallBuiltinMethod(ssize_t offset);
  void InstCallMethodExplicit(ssize_t offset);
  void InstDoCallKw(ssize_t offset);
  void InstCallMethodKw(ssize_t offset);
  void InstImportModule(ssize_t offset);
  // Invoke a native function with a converted LangSlot argument array. Handles
  // CoroBlock yield (sets E().coroYieldRequested_ + rewinds PC; caller must keep the
  // operand stack intact for re-dispatch). On yield *yielded is set true and the
  // returned Slot is invalid; otherwise the result Slot is returned.
  Slot CallNative(LangNativeFunc nativeFunc, LangModuleApi *apiStruct, LangSlot *langArgs, int argc, bool *yielded);
  // Handle a native function call with keyword args: reorders posArgs/kwPairs
  // against the native's registered parameter names, invokes it and returns the
  // result. On CoroBlock yield, *yielded is set and the caller must restore the
  // operand stack (func/obj + args) for re-dispatch. posArgs/kwPairs are left
  // intact so callers can restore the stack verbatim. Throws RuntimeError for
  // unknown/duplicate names or too many positional args.
  Slot CallNativeKw(NativeFuncExt *nativeFuncExt, const std::vector<Slot> &posArgs,
                    const std::vector<std::pair<std::string, Slot>> &kwPairs, size_t posCount, bool *yielded);
  void InitImportedModule(size_t moduleCodeIndex, const std::string &moduleName, size_t pairCount, size_t argsSize);
  void InstUnaryTilde(ssize_t offset);
  void InstTryEnter(ssize_t offset);
  // True when the handler no longer belongs to the current call stack (its
  // recording frame has returned or been replaced). Skipped by handler searches.
  bool IsStaleExceptionHandler(const ExceptionHandler &handler) const;
  void InstTryExit(ssize_t offset);
  void InstThrow(ssize_t offset);
  void InstDupTop(ssize_t offset);
  void InstTypeCheck(ssize_t offset);
  void InstLoadUpvalue(ssize_t offset);
  void InstStoreUpvalue(ssize_t offset);
  void InstCo(ssize_t offset);
  void InstYield(ssize_t offset);
  void InstImportNativeModule(ssize_t offset);

  // === Coroutine scheduler ===
  // Stress-mode slice size: AL_CO_SCHED_STRESS shrinks slices to this
  // instruction count so coroutines migrate threads at every opportunity
  // (repro amplifier for low-probability M:N scheduling races).
  static constexpr int kCoroYieldInterval = 100;
  // Production slices carry NO instruction cap: StressSliceSize() returns
  // this and the interpreter's instCount < maxInsts guards never fire. The
  // real budget is the wall clock below plus SysMon's targeted preemption.
  static constexpr int kCoroSliceUnbounded = std::numeric_limits<int>::max();
  // Slice wall-clock budget: a slice yields once it exceeds this time even
  // if it never blocks - single native instructions (huge dict ops, JIT
  // traces, nested VM loops) make any instruction count unfair to sibling
  // coroutines. This is the production slice budget; the instruction cap is
  // retired (stress mode only).
  static constexpr int kCoroSliceTimeBudgetMs = 2;
  // How long a yield-parked coroutine stays frozen out of the rotation
  // (see HeapFrame::yieldParkedAtMs). Long enough that cooperative
  // observation pins are deterministic; short enough that abandoned or
  // starved yield-parked coroutines still run and stay collectable.
  static constexpr int64_t kYieldParkFreezeMs = 2000;
  // Deadline check cadence (instruction iterations between wall-clock reads).
  static constexpr int kCoroSliceTimeCheckInterval = 64;
  int RunCoroSlice(HeapFrame *hf, int maxInsts);
  Slot RunCoroUntilDone(HeapFrame *hf) { return RunCoroUntilDone(hf, nullptr); }
  // Deadline-bounded variant: throws TimeoutError (catchable) when the
  // deadline passes before hf completes. The coroutine itself keeps running
  // in the scheduler queue. nullptr deadline = unbounded (plain .result).
  Slot RunCoroUntilDone(HeapFrame *hf, const std::chrono::steady_clock::time_point *deadline);
  // Pool-exec drive tail for RunCoroUntilDone: the coordinator/workers
  // advance the target (scheduler queue or readyQueue_); this thread only
  // parks on the scheduler cv, arrives at GC safepoints, and honors the
  // deadline. Never touches the coordinator-only pumps.
  Slot PoolThreadWaitDone(HeapFrame *hf, const std::chrono::steady_clock::time_point *deadline);
  // Rethrow a DONE coroutine's stored fault as a catchable RuntimeError
  // ("unhandled exception in coroutine: ..."). Every observation of a faulted
  // coroutine rethrows the same way (idempotent); the raw exception value is
  // never handed out as a result.
  void ThrowCoroFault(HeapFrame *hf);
  void ThrowGeneratorFault(HeapFrame *hf);
  void CoroBlock(HeapFrame *hf);
  // Sync-payload object registry (parallel runtime): channel/mutex/atomic/
  // waitGroup/coScope/generator payload holders are traced from here instead
  // of walking the entire heap on every mark (O(sync objects) vs O(heap) -
  // the full-heap walk made threshold-driven GC quadratic under churn).
  // Registered at payload creation, unregistered when the holder object is
  // swept or RC-freed.
 public:
  void RegisterSyncPayload(Object *o);
  void UnregisterSyncPayload(Object *o);

 private:
  // Parked-coroutine GC rooting: a coroutine parked in CORO_WAITING with no
  // other reference (e.g. a bare `co { s.serve() }` whose handle was
  // discarded) has refcount zero once it leaves the scheduler queues - a
  // mark-sweep cycle would free it mid-wait and any later resume or teardown
  // would touch freed memory. CoroBlock pins the frame and registers it
  // here; PruneParkedNativeCoros unpins DONE entries (called from the DONE
  // cleanup sites) so completed coroutines are freed exactly once. A coro
  // that is never resumed stays pinned until process exit - a bounded leak
  // that is strictly safer than a use-after-free.
 public:
  void ParkNativeCoro(HeapFrame *hf);
  // Wake every coroutine whose registered native park (CoroBlockWithCleanup)
  // holds ioContext. Frame-pointer-free wake for module close paths: the
  // registry pins its frames, so the scan is lifetime-safe.
  void WakeCorosParkedOn(void *ioContext);
  // Cancel-time consumption of a parked native call's context entry: runs
  // the module's abandon hook (or defers to the shutdown cleanup) so the
  // entry can never reach a later native call as a bogus resumeContext.
  void ConsumeAbandonedNativePark(HeapFrame *hf);
  // Drop an abandoned park's registry pin when the module's late completion
  // arrives for the finished frame (CoroUnblock's reject path).
  void ReleaseAbandonedPark(HeapFrame *hf);
  // Cancellation-time waiter detach for the VM-internal parks that register
  // in primitive-owned waiter lists (channel / mutex / waitGroup).
  void MutexDetachParked(HeapFrame *hf);
  void WgDetachParked(HeapFrame *hf);
  // A dying frame parked as a result observer (MnWaitForResult) leaves a
  // stale registration in its target's waiter list plus the resultPinFor
  // reference: deregister both so the pin does not outlive the waiter.
  void DetachResultWait(HeapFrame *hf);
  void PruneParkedNativeCoros();
  // Sets the process-wide module teardown latch (LangModuleApi::
  // IsVmShuttingDown): detached module background threads must stop
  // touching VM-owned memory (api structs, event loop) once destruction
  // began. Called from ~VM / EmergencyReleaseAll entry.
  static void MarkModuleShutdownLatch();

  // True while any registered coroutine sits in CORO_WAITING. Scheduler-owned
  // coroutines parked on timers or native I/O never appear in an observer's
  // readyQueue_, so the wait-detection scans in RunCoroUntilDone must consult
  // this registry - missing them skips the blocking event-loop pump entirely
  // and their timer/post wakeups are never delivered (join deadlock).
  bool HasParkedNativeCoroWaiting();

  // Early native-wake staging: arm-then-park modules (e.g. time.sleep arming
  // a 1ms timer, then parking) can have the completion fire on the event
  // loop before the sleeping coroutine's thread publishes CORO_WAITING
  // (worker preemption). CoroUnblock records such a delivery here instead of
  // discarding it; the parking thread's slice-end teardown replays the
  // matching entry through the normal CoroUnblock path. Entries pin their
  // frame (the staging can outlive the slice), and the DONE paths of
  // RunCoroSlice sweep a finished frame's entries so nothing dangles.
  std::mutex earlyWakeMutex_;
  std::vector<std::pair<HeapFrame *, void *>> earlyWakes_;
  // Early native-wake handoff (see earlyWakes_ above). Called from
  // CoroUnblock (event loop thread) and the module park paths (worker).
  void RecordEarlyWake(HeapFrame *hf, void *ioContext);
  // Drop every staged early wake for a finished frame (DONE paths).
  void SweepEarlyWakes(HeapFrame *hf);

 private:
  std::vector<HeapFrame *> nativeParkedCoros_;
  // Parks whose cancel-time consume could not run the module's abandon hook
  // (module cannot release mid-run): the entry is kept alive and its
  // shutdown cleanup runs from CleanupCoroNativeContexts.
  std::vector<CoroNativeContextEntry *> abandonedParks_;
  std::mutex abandonedParksMutex_;
  std::mutex parkedCorosMutex_;
  std::vector<Object *> syncPayloadObjects_;
  std::mutex syncPayloadMutex_;
  // Debug helper: short " coro=<ptr|nil>" tag describing E().currentCoro_, used to
  // trace whether a blocking native call runs in (or outside) coroutine context.
  std::string CoroTag() const;
  std::vector<HeapFrame *> readyQueue_;
  // Worker-published wakeups for main-owned coroutines (e.g. a worker's
  // waitGroup.done() waking a coordinator parked in wg.wait()). Workers push
  // here under pendingWakesMutex_; the coordinator drains into readyQueue_
  // before every readyQueue_ scan (DrainPendingWakes). readyQueue_ itself
  // stays coordinator-only - a worker push_back racing the coordinator's
  // iteration/pop is a lost-element hazard (observed as a lost waitGroup
  // wakeup hanging the program).
  std::mutex pendingWakesMutex_;
  std::vector<HeapFrame *> pendingWakes_;
  // Move worker-published wakeups into readyQueue_. Coordinator thread only.
  void DrainPendingWakes();

  // Exit handlers registered via the registerExitHandler(fn) intrinsic. Run in
  // LIFO order by RunExitHandlers() from VM::Run's three exit paths (normal
  // return, SystemExit, unhandled exception) before GC release.
  void RunExitHandlers();
  std::vector<Slot> exitHandlers_;

  // Event loop integration - nullptr unless registered by native module (e.g. net.so)
  void (*blockingPumpFunc_)(void *ctx) = nullptr;
  void *blockingPumpCtx_ = nullptr;

  // lang::EventLoop - self-hosted event loop for VM-internal I/O (stdin, timers)
  lang::EventLoop *eventLoop_{nullptr};
  // Watcher registration state. Atomic because park sites run on worker
  // threads while the main thread's event loop registers/unregisters the
  // underlying fd watches (registration itself is posted to the main loop).
  std::atomic<bool> stdinWatching_{false};       // STDIN_FILENO registered on lang::EventLoop
  std::atomic<bool> stdoutWatching_{false};      // STDOUT_FILENO registered on lang::EventLoop
  bool stdoutNonblocking_{false};                // fd 1 flipped to O_NONBLOCK (cooperative stdout writes)
  std::vector<HeapFrame *> stdoutBlockedCoros_;  // coroutines parked on a full stdout buffer
  // Coroutine with a stdout write in flight. Atomic: the ownership acquire is
  // a compare-exchange (exactly one writer), checked from worker threads while
  // the drain callback releases it on the main thread.
  std::atomic<HeapFrame *> stdoutWriteOwner_{nullptr};
  // Depth of nested ALang execution inside a native call (CallFunctionAndReturn
  // re-entered while an outer native invocation is still on the stack, e.g. a
  // chunk callback invoked from within http.post's blocked native frame). The
  // coroutine wait slot (retryPc + coroNativeContext) is single: a CoroBlock
  // while an outer native call is in flight overwrites the outer wait's state
  // and corrupts the resume. Blocking is therefore forbidden at depth > 0;
  // the cooperative-stdout parks degrade to a synchronous wait instead.
  // (The depth counter itself lives in VMExec - per executing thread.)

  // Serialize against an in-flight stdout write owned by another coroutine.
  // Returns true when the caller parked (the instruction re-dispatches on
  // wake; the caller must abandon the current dispatch). When parked inside a
  // nested native invocation is forbidden (E().nestedNativeDepth_ > 0), the wait
  // degrades to a bounded synchronous spin and this returns false.
  bool StdoutOwnershipWait();

  std::vector<HeapFrame *> stdoutLockWaiters_;  // coroutines parked waiting for stdout ownership
  // Conditional ownership release (compare-exchange; false when hf no longer
  // owns the stream) + FIFO waiter wake.
  bool ReleaseStdoutOwnership(HeapFrame *hf);
  void WakeNextStdoutWaiter();
  void EraseStdoutLockWaiter(HeapFrame *hf);
  // Watcher registration (posted to the main loop - park sites run on workers).
  void RegisterStdinWatcherOnLoop();
  void EnsureStdinWatcher();
  void RegisterStdoutWatcherOnLoop();
  void EnsureStdoutWatcher();
  // Container synchronization (parallel runtime): List/Dict/Set have no
  // internal locking, and cross-thread container ops from worker coroutines
  // (freeloop's shared-dict queues) tore object identity - the same dict key
  // returned different list objects to two threads. Every container access
  // path takes this recursive lock for the duration of ONE operation, so a
  // container op is atomic and identity is preserved; cross-coroutine update
  // ORDERING remains the user's responsibility (SPEC 13.5). Recursive: a
  // guarded instruction may fall through into a guarded handler. Uncontended
  // when the runtime is single-threaded (the guard is gated on mnParallel_).
  std::recursive_mutex containerMutex_;
  class ContainerGuard {
   public:
    explicit ContainerGuard(VM &vm) : vm_(vm) {
      if (vm_.mnParallel_) {
        vm_.containerMutex_.lock();
        held_ = true;
      }
    }
    ~ContainerGuard() {
      if (held_) {
        vm_.containerMutex_.unlock();
      }
    }
    ContainerGuard(const ContainerGuard &) = delete;
    ContainerGuard &operator=(const ContainerGuard &) = delete;

   private:
    VM &vm_;
    bool held_{false};
  };
  bool inputClosed_{false};                     // feedInput(void): EOF for every stdin reader
  std::vector<HeapFrame *> stdinBlockedCoros_;  // Coroutines blocked on stdin read
#ifdef _WIN32
  // Windows event-loop stdin path: strips a stream-head UTF-8 BOM that a
  // byte-mode pipe ReadFile may deliver split across reads (see stdin_bom.h).
  StdinBomStreamState stdinBomState_;
#endif
  // Starvation guard (RunAndBlock): steady-clock deadline (ms) for the next
  // time-gated PollStdinOnce while coroutine activity is continuous;
  // 0 = disarmed.
  uint64_t starvedStdinPollAtMs_{0};
  uint64_t starvedStdoutPollAtMs_{0};
  // The coroutine wrapping the entry module's code (created in Run()). While
  // main is parked (WAITING/SUSPENDED on time.sleep/yield), its live frames
  // sit in mainCoro_->stack; RunCoroSlice uses that frame as the module-var
  // sync partner so parked-regime coroutine writes reach main (and sibling
  // coroutines relay through it). Null outside Run(); mainCoro_ is never
  // E().currentCoro_'s sync partner (main is the sync authority).
  HeapFrame *mainCoro_ = nullptr;
  // Monotonic generator for HeapFrame::logCoroId (log C<id> tag); atomic so
  // ids stay unique once coroutine slices run on multiple scheduler threads.
  std::atomic<uint64_t> coroLogIdSeq_{0};

  // ==== M:N parallel runtime (AL_CO_MN / AL_CO_MAXPROCS) ====
  // AL_CO_MN=1 (default) enables the M:N runtime; AL_CO_MN=0 forces the legacy
  // single-threaded paths everywhere. AL_CO_MAXPROCS (1..64, default 1) sets the
  // worker count: 1 keeps the exact legacy inline loop on the main thread;
  // >1 spawns worker threads that execute slices on the shared heap while the
  // main thread coordinates (event loop pumps, I/O completion callbacks).
  bool mnEnabled_{false};   // AL_CO_MN != 0
  bool mnParallel_{false};  // mnEnabled_ && mnWorkers_ > 1
  // AL_CO_SCHED_STRESS=on: shrink slices + force worker hand-offs to widen race
  // windows (repro amplifier for low-probability M:N scheduling races).
  bool mnStress_{false};
  // Production: unbounded instruction budget (wall-clock + SysMon preemption
  // end the slice). Stress: tiny instruction slices as the race amplifier.
  int StressSliceSize() const { return mnStress_ ? kCoroYieldInterval / 8 : kCoroSliceUnbounded; }
  int mnWorkers_{1};  // AL_CO_MAXPROCS
  CoroScheduler *sched_{nullptr};
  std::vector<std::thread> mnThreads_;
  // Per-worker phase tag for hang diagnosis (watchdog dump): 0=pop-wait,
  // 1=safepoint-entry, 2=barrier-wait, 3=collecting, 4=running-slice,
  // 5=enqueue. Index = workerId-1.
  std::vector<std::atomic<int> *> mnWorkerPhase_;
  // Serializes module-global visibility in parallel mode: SyncModuleAttr,
  // moduleVarsMirror_ and the attribute reads that back LoadGlobal run with
  // the same semantics as the single-threaded sync-partner protocol (races
  // between ALang coroutines remain the user's responsibility per SPEC 13.5;
  // this lock only keeps the runtime's own store structures consistent).
  std::mutex globalVarsMutex_;
  // Serializes the cooperative stdout parking bookkeeping, which worker
  // threads (StdoutOwnershipWait/ReleaseStdoutOwnership) share with the
  // main-thread completion callbacks.
  std::mutex stdoutStateMutex_;
  // Guards orphanedTraces_ (side-exit evictions pushed from any executor).
  std::mutex jitOrphanMutex_;

  void MnConfigure();  // read AL_CO_MN / AL_CO_MAXPROCS (Run() start)
  void MnStartWorkers();
  void MnShutdownWorkers(bool drain = true);
  void MnWorkerLoop();
  void MnEnterSafepointIfRequested();
  // Pool-exec safepoint membership (called from the RAII guard in
  // CallFunctionAndReturn on non-executor threads). Join runs before any
  // heap-touching op of the call; Leave runs on every exit path, completes a
  // pending quorum exactly like Go's entersyscall P-handback (notify, never
  // collects), and tolerates shutdown/collecting states without blocking.
  void PoolQuorumJoin();
  void PoolQuorumLeave();
  // RAII: pool-exec safepoint membership spans the OUTERMOST
  // CallFunctionAndReturn on a non-executor thread (join before any heap op
  // of the call, leave on every exit path - normal return, yield
  // early-return, exception unwind). Nested calls skip it: the outer call
  // owns the membership. Executor threads (schedWorkerId >= 0) and runs
  // without a scheduler are no-ops.
  struct PoolQuorumGuard {
    VM *vm_;
    bool joined_{false};
    explicit PoolQuorumGuard(VM *vm) : vm_(vm) {
      if (vm_->sched_ == nullptr || vm_->E().schedWorkerId >= 0) {
        return;
      }
      if (vm_->E().poolQuorumDepth_++ != 0) {
        return;
      }
      vm_->PoolQuorumJoin();
      joined_ = true;
    }
    ~PoolQuorumGuard() {
      if (vm_->E().poolQuorumDepth_ > 0) {
        --vm_->E().poolQuorumDepth_;
      }
      if (joined_) {
        vm_->PoolQuorumLeave();
      }
    }
  };
  bool MnContainsRunnable(HeapFrame *hf) const;
  // Atomically remove hf from every scheduler queue (global + local deques).
  // Returns true when it was queued (the caller now owns its execution).
  bool MnPullIfQueued(HeapFrame *hf);
  bool MnCoroUnqueued(HeapFrame *hf);
  // Async preemption dispatcher (POSIX): raise SIGURG on every worker thread
  // and the VM thread. The handler flags each target thread's own TLS word;
  // interpreted slices end at the 64-instruction cadence check and compiled
  // traces yield at their next back-edge. Harmless for threads not running
  // VM code (the flag waits) and for native calls (deferred to completion).
  void SignalAllWorkersPreempt();
  // Park the current coroutine for a result wait WITHOUT touching
  // coroNativeContext: the waiter may be parked inside a native call that
  // needs its resume context preserved across the wait (http.serve).
  void MnParkForResult(HeapFrame *self);
  // Acquire-side completion check: reading a DONE coroutine's result slot
  // must be ordered after the worker's writes (mutex handoff in FinishCoro).
  bool MnIsDone(HeapFrame *hf);
  void EnqueueRunnable(HeapFrame *hf);
  void FinishCoro(HeapFrame *hf);  // DONE bookkeeping: wake result waiters, release queue ref
  // Primitive-state teardown without the ownership bookkeeping (the
  // classify-rethrow path; the queue sweep's FinishCoro completes the rest).
  void FinishCoroTeardownOnly(HeapFrame *hf);
  void MnWaitForResult(HeapFrame *hf, const std::chrono::steady_clock::time_point *deadline);
  // Release the observer pin this coroutine holds on hf (no-op unless pinned).
  void ReleaseResultPin(HeapFrame *self, HeapFrame *hf);
  // Timeout path: unregister self from hf.resultWaiters and drop the pin.
  void AbandonResultWait(HeapFrame *self, HeapFrame *hf);
  const std::vector<VMExec *> &RegisteredExecs();  // GC-root + introspection view (sched_ lock)
  std::vector<VMExec *> execSnapshot_;             // RegisteredExecs snapshot buffer (VM thread only)
  // Pool-thread execs (chunk callbacks on BlockingWorkQueue threads): lazily
  // created, traced as GC roots, freed at VM teardown.
  std::mutex poolExecMutex_;
  std::vector<VMExec *> poolExecs_;
  // Coroutines submitted for execution from non-executor threads (a pool
  // exec's RunFunctionToCompletion in single-worker mode, where readyQueue_
  // itself is coordinator-only). The coordinator merges these into
  // readyQueue_ at its next drive-loop top (every slice boundary); the
  // submitter also pokes the event loop so a pumping coordinator picks the
  // merge up immediately. Traced as GC roots while queued here.
  std::mutex externalSubmitMutex_;
  std::vector<HeapFrame *> externalSubmitCoros_;
  void DrainExternalSubmits();
  // Module-API host handshake: set (release) once Run() has published the
  // entry module, scheduler and mainCoro_; host threads driving ALang on
  // their own execs poll this (acquire) instead of racing those fields.
  // Tail-placed for the same reason as poolQuorumDepth_ above.
  std::atomic<bool> runReady_{false};
  std::thread::id mainThreadId_;
#ifndef _WIN32
  // pthread handle of the coordinator/main thread: the SIGURG target for
  // async preemption (std::thread::id is not convertible to a pthread).
  pthread_t vmPthread_{};
#endif
  // Safepoint GC rate limiting (parallel runtime): minimum interval between
  // stop-the-world collections, and timestamp of the last completed one.
  static constexpr int64_t kMinGcIntervalMs = 100;
  std::atomic<int64_t> lastGcCompletedMs_{0};
  // Deferred unobserved-fault record (parallel runtime): a faulted coroutine
  // whose handle nobody observed at completion. Reported at Run() end.
  std::atomic<bool> unobservedFault_{false};
  std::atomic<int> unobservedFaultCount_{0};
  // Coroutines currently mid-slice (claimed by a runner) across all threads.
  // The all-asleep deadlock check treats >1 as "a wakeup may still be
  // produced by another runner" and vetoes the verdict.
  std::atomic<int> mnRunningCoros_{0};
  // Workers inside the pop-run-post-slice window (the frame may be
  // re-enqueued but not yet visible in a queue): the quiescence check must
  // veto - a worker between slices is a waker in flight.
  std::atomic<int> mnWorkersBusy_{0};
  std::string unobservedFaultFile_;
  ssize_t unobservedFaultLine_{0};
  int unobservedFaultCol_{0};
  std::string unobservedFaultClass_;
  std::string unobservedFaultMsg_;  // RegisteredExecs snapshot buffer (VM thread only)
  // Guards the record fields above: a runner marks the fault while the
  // sysmon thread may snapshot it for the watchdog dump.
  std::mutex unobservedFaultMu_;

  // SysMon service thread (sysmon.h): the always-on 500us observation loop
  // (slice preemption / retake / GC nudge) plus the classic watchdog
  // hang-abort checks (AL_VM_WATCHDOG). Heartbeat() is called at the top of
  // every RunCoroUntilDone iteration; if the heartbeat goes stale (full
  // mode), the sysmon thread dumps full state and aborts after escalating
  // through its preempt rounds. sysmonActive_ is set once at Run() start and
  // never changes, so the Heartbeat() call site is a single
  // branch-prediction hit.
  SysMon sysmon_;
  bool sysmonActive_{false};

  // True while the coordinator thread is blocked inside a full event-loop
  // wait (VMBlockingPump / RunCoroUntilDone's blocking RunEventLoop). The
  // single-worker EnqueueRunnable path pushes readyQueue_ directly (no
  // concurrent access), but a push from an event-loop callback - timer or
  // native completion resuming a parked coroutine - lands while the
  // coordinator waits INSIDE RunEventLoop on this same thread; without a
  // stop the loop keeps waiting and the READY coroutine is undriven until
  // the next unrelated event (undriven waitAll worker, AL_CO_MAXPROCS=1).
  // Same-thread callbacks read this flag to decide on a stop kick.
  std::atomic<bool> coordinatorPumping_{false};

  // Coroutine exception info - preserved across stack swap for diagnostic propagation

  // Native module cache - maps module name to dlopen handle + namespace Object
  struct NativeModuleEntry {
    void *dlopenHandle{nullptr};
    Object *namespaceObj{nullptr};
    LangModuleApi *api{nullptr};  // Heap-allocated, persistent API struct for native func calls
  };
  std::unordered_map<std::string, NativeModuleEntry> nativeModuleCache_;

  // Input queue for testing - fed by feedInput(), consumed by input() / readLine() / >:
  mutable std::mutex stdinMutex_;  // guards inputQueue_ / inputClosed_ / stdinBlockedCoros_
  std::deque<std::string> inputQueue_;
  std::string ReadInputLine();
  // Atomically drain up to n bytes from inputQueue_ (parallel-safe); returns
  // [bytes, eofSeen].
  std::pair<std::string, bool> DrainInputQueueBytes(size_t n);
  QueueLineResult ConsumeInputQueueLine(std::string &out);
  // Lock-held cores of the two queue consumers above: callers that must make
  // their drain decision and the stdin park registration atomic against a
  // concurrent push call these with stdinMutex_ already acquired (the
  // lost-wakeup window otherwise sits between the drain and the registration).
  std::pair<std::string, bool> DrainInputQueueBytesLocked(size_t n);
  QueueLineResult ConsumeInputQueueLineLocked(std::string &out);
  // Synchronous stdin line read for contexts where event-driven waiting is
  // unavailable or wrong: sync-safe stdin on POSIX (StdinReadsSync --
  // regular files and non-tty char devices)
  // and the non-coroutine fallback. Drains queued feedInput bytes first
  // (FIFO before stream bytes), then reads the stream byte-by-byte until a
  // line terminator (\n, \r, or a kept \r\n/\n\r pair) or EOF. The returned
  // line KEEPS its terminator; "" means EOF with no bytes. Stream-sourced
  // bytes are BOM-stripped (queue bytes are not -- matching the queue path).
  std::string SyncReadLineKeepTerminator();

  // Builtin helpers for intrinsics
  std::string ReprValue(const Slot &val);
  bool IsTruthy(const Slot &val);
  // Shared truth table for condition contexts (JumpTrue/JumpFalse/unary-not);
  // defined inline next to UNARY_NOT_OP below. Returns false when the slot
  // type is not usable as a condition.
  static bool SlotConditionTruth(const Slot &val, bool &out);
  bool HasObjectAttr(Object *obj, const char *attrName);
  bool FindObjectAttr(Object *obj, const char *attrName, Slot &out);
  void SetObjectAttr(Object *obj, const char *attrName, const Slot &val);
  bool DelObjectAttr(Object *obj, const char *attrName);
  Slot CallSlotFunction(const Slot &funcSlot, const std::vector<Slot> &args);

  // === Optimized instructions (instruction_opt.list order) ===
  void InstBinaryAddConst(ssize_t offset) __attribute__((always_inline));
  void InstBinarySubConst(ssize_t offset);
  void InstBinaryMulConst(ssize_t offset);
  void InstBinaryDivConst(ssize_t offset);
  void InstCompareJumpTrue(ssize_t offset);
  void InstCompareJumpFalse(ssize_t offset);
  void InstCompareLocalConstJumpFalse(ssize_t offset);
  void InstLoadLocalReturn(ssize_t offset);
  void InstBinaryAddReturn(ssize_t offset);
  void InstIncLocal(ssize_t offset);
  void InstIncLocalInt(ssize_t offset) __attribute__((always_inline));
  void InstIncLocalFloat(ssize_t offset);
  void InstArithAddLocal(ssize_t offset) __attribute__((always_inline));
  void InstArithSubLocal(ssize_t offset);
  void InstArithMulLocal(ssize_t offset);
  void InstArithDivLocal(ssize_t offset);
  void InstDecLocalInt(ssize_t offset);
  void InstDecLocalFloat(ssize_t offset);
  void InstMulLocalInt(ssize_t offset);
  void InstMulLocalFloat(ssize_t offset);
  void InstDivLocalInt(ssize_t offset);
  void InstDivLocalFloat(ssize_t offset);
  void InstCompareLocalLocalJumpFalse(ssize_t offset) __attribute__((always_inline));
  void InstTailCallSelf(ssize_t offset);
  void InstStoreLocalFast(ssize_t offset) __attribute__((always_inline));
  void InstBinaryAddInt(ssize_t offset);
  void InstBinarySubInt(ssize_t offset);
  void InstBinaryMulInt(ssize_t offset);
  void InstBinaryModInt(ssize_t offset);
  void InstBinaryMulConstInt(ssize_t offset);
  void InstBinaryDivConstInt(ssize_t offset);
#pragma GCC diagnostic pop

  void PrepareArguments(Frame &topFrame, const std::vector<Argument> &args);

  SlotStack &CurrentStack();
  std::vector<Slot> &LocalVars();
  std::vector<Slot> &GlobalVars();

  std::unordered_map<std::string, Slot> &names();

  GcStringPool &stringPool();

  const StableVector<Code> &codes() const;
  const Code &code() const;

  const std::vector<std::string> &LocalSyms() const;
  uint32_t LocalSymInternId(ssize_t offset);
  const std::vector<std::string> &GlobalSyms() const;

  const std::vector<Constant> &consts() const;
  const std::vector<InstCall> &insts() const;

  Slot *FindLoadedName(const std::string &str, bool *fromFrameVars = nullptr);
  bool SetLoadedName(const std::string &str, Slot &&slot);

  const std::string &filename() const;

 public:
  friend int64_t lang::jit::JitCallMethodRuntime(int64_t, int64_t, int64_t, int64_t, int32_t *);
  friend int64_t lang::jit::JitLoadGlobal(int64_t, int32_t *);
  friend int64_t lang::jit::JitNewObject(int64_t, int64_t, int64_t, int32_t *);
  friend void lang::jit::JitSideExitHandler(size_t, uint32_t, uint32_t, uint32_t);
  const std::vector<std::string> &GetScriptOpts() const { return scriptOpts_; }
  // Public read-only access to the module registry (for sys.modules())
  const std::unordered_map<std::string, size_t> &GetModuleRegistry() const { return moduleRegistry_; }
  // Public read-only access to native module cache (for sys.modules())
  const std::unordered_map<std::string, NativeModuleEntry> &GetNativeModuleCache() const { return nativeModuleCache_; }
  // Public wrapper around the private CallNative for module-api helpers
  // (e.g. CallModuleFunction bridges into another native module's function).
  Slot CallNativePublic(LangNativeFunc nativeFunc, LangModuleApi *apiStruct, LangSlot *langArgs, int argc,
                        bool *yielded) {
    return CallNative(nativeFunc, apiStruct, langArgs, argc, yielded);
  }
  const std::string &GetScriptFilename() const { return scriptFilename_; }
  void SetScriptOpts(const std::vector<std::string> &opts) { scriptOpts_ = opts; }
  void SetScriptFilename(const std::string &fn) { scriptFilename_ = fn; }
  void SetJitEnabled(bool enabled) { jitEnabled_ = enabled; }
  bool IsJitEnabled() const { return jitEnabled_; }
  void SetJitDump(bool enabled) { jitDump_ = enabled; }
  bool IsJitDump() const { return jitDump_; }

  // True while ALang code executes inside a nested native invocation (a
  // callback such as a streaming chunkCb running on the caller's stack while
  // the outer native call is still in flight). Blocking is refused in that
  // state - see E().nestedNativeDepth_.
  int nestedNativeDepth() const { return E().nestedNativeDepth_; }

  // JIT back-edge tick (LangJitLoopTick): true when the enclosing coroutine
  // slice must yield - wall-time deadline exceeded or a nested native
  // callback blew the deadline. Sets E().coroYieldRequested_ when returning true.
  bool JitTickShouldYield();

  int GetCurrentLineno() {
    if (E().frame_ != nullptr && E().frame_->pc > 0 && E().frame_->pc <= insts().size()) {
      return insts()[E().frame_->pc - 1].lineno;
    }
    return 0;
  }

  int GetCurrentColStart() {
    if (E().frame_ != nullptr && E().frame_->pc > 0 && E().frame_->pc <= insts().size()) {
      return insts()[E().frame_->pc - 1].colStart;
    }
    return -1;
  }

  int GetCurrentColLen() {
    if (E().frame_ != nullptr && E().frame_->pc > 0 && E().frame_->pc <= insts().size()) {
      int len = insts()[E().frame_->pc - 1].colLen;
      return len >= 0 ? len : 1;
    }
    return 1;
  }

  const std::string &GetCurrentFileName() { return filename(); }

  // === Trace hook API (sys.setTrace) ===
  void SetTraceHook(const Slot &func);
  Slot GetTraceHook() const;
  void CallTraceHook(const char *event, const Slot &arg);

  // === Debug module API ===
  void SetBreakPoint(const std::string &filename, int lineno);
  void ClearBreakPoint(const std::string &filename, int lineno);
  void ClearAllBreakPoints();
  int GetBreakPointCount();
  Slot GetBreakPointAt(int index);
  int GetFrameDepth();
  int GetPausedFrameDepth() const { return debugPausedFrameDepth_; }
  Slot GetFrameInfo(int depth);
  Slot EvalInFrame(int depth, const std::string &expr);
  void SetDebugStepMode(int mode);
  void SetDebugCallback(const Slot &func);
  Slot GetDebugCallback() const;
  void CheckDebugBreak();
  void UpdateDebugActive();
  size_t LoadAlcBytecode(const std::string &alcPath, const std::string &moduleName, const std::string &sourcePath = "");

  void GcMarkRoots();
  // Trace every frame of a frame stack (shared by the main executor and the
  // parallel workers' registered executors; see GcMarkRoots sections 1/1c).
  void TraceFrameStack(GcCollector &gc, std::vector<Frame> &stack);
  // GC threshold callback from GcCollector::OnAlloc (public: the collector
  // calls it). Legacy mode collects inline; the parallel runtime requests a
  // safepoint barrier.
  void HandleGcThreshold();

  // Reap upvalues with refcount == 0. Called from GcCollector::Collect after
  // SweepPhase so the heapValue Slot's GcUnref runs on a still-marked (live)
  // captured object, not on already-swept memory.
  void ReapDeadUpvalues() { upvaluePool_.ReapDeadUpvalues(); }

  // Number of closure upvalues declared by the Code at codeIndex (freeVarNames
  // size). Used to size the upvalue array of a closure when reconstructing a
  // CallableExt from a native-held LangFuncRef, so the GC can walk upvalues
  // without trusting a count field carried through the opaque struct.
  size_t GetFreeVarCount(ssize_t codeIndex) const;

  // Emergency cleanup for exit() paths that skip ~VM(). Releases GC heap and
  // manually-refcounted extensions so ASAN does not report leaks on error exit.
  void EmergencyReleaseAll();

  // Free native-module context held in HeapFrames' coroNativeContext via the
  // per-call cleanup registered with CoroBlockWithCleanup. Called before ReleaseAll.
  void CleanupCoroNativeContexts();

  // Resume a coroutine from I/O-waiting state (called by native module API)
  // Wake a coroutine parked on a native I/O wait. Delivers (returns 0) only
  // when the target is CORO_WAITING and its pending native wait matches
  // io_context; a mismatch (the coroutine is parked on a different wait, e.g.
  // an inner cooperative-stdout park inside a callback invoked by an earlier
  // resume) or a non-WAITING state returns 1 so the module can re-post the
  // wakeup instead of hijacking the foreign wait (which corrupted the
  // coroutine's single retryPc/native-context slot and crashed the VM).
  int CoroUnblock(HeapFrame *hf, void *io_context);
  // Cancellation wakeup: READY regardless of the pending wait context (the
  // abandoned operation's late completion is rejected by CoroUnblock's
  // matching rule). See the definition for the contract.
  void CoroForceWake(HeapFrame *hf);

  // Register a blocking pump function (called by native module API during init)
  void RegisterBlockingPump(void (*pump)(void *ctx), void *ctx);

  // Call a function and collect its return value (local execution loop)
  // Made public for native module API (CallFunction).
  Slot CallFunctionAndReturn(size_t codeIndex, Object *moduleObject, Upvalue **upvalues,
                             const std::vector<Slot> &callArgs);

  // Run a function to completion as a fresh child coroutine and return its
  // result. Unlike CallFunctionAndReturn (which executes on the caller's
  // E().frameStack_ and cannot handle coroutine yields), this spawns a dedicated
  // HeapFrame coroutine and runs it via RunCoroUntilDone, so the function may
  // use async I/O (blocking natives like fs.readFile) that yields and resumes
  // through the event loop. Made public for native module API
  // (RunFunctionToCompletion).
  Slot RunFunctionToCompletion(size_t codeIndex, Object *moduleObject, Upvalue **upvalues,
                               const std::vector<Slot> &callArgs);

 private:
  Slot ConvertConstType(ConstType type, const std::string &value);
  Slot ConvertConstType(const Constant &cons);
  // Cold diagnostic builder for the fused binary-const handlers - kept out of
  // their always_inline bodies so the dispatcher loop does not absorb the
  // ToString/stringstream expansion.
  std::string __attribute__((noinline)) BuildBinopConstTypeMessage(const char *prefix, const Slot &lhs,
                                                                   const Constant &cons);
  static bool HasArgDefault(const Constant &cons);

  bool ReplaceEscapeStr(std::string &dst);

  void RunClassInit();  // Execute class initialization instructions

  // Class init vars fast path: if the class init bytecode was already run once
  // (cachedClassInitVars built), copy the cached vars (retaining closures) into
  // the current frame's vars and return true. Otherwise returns false.
  bool TryUseCachedClassInitVars(const Code &classCode);
  // After a class init bytecode run, snapshot the vars if all methods are
  // free-var-free (safe to reuse across instances). Returns whether snapshot was built.
  bool BuildClassInitVarsCache(const Code &classCode);

  bool SkipFuncDefine(const InstCall &inst, size_t &funcDefDepth);
  Slot ApplyModuleInitializerOverride(const std::string &name, Slot slot);
  void SyncModuleAttr(const std::string &name, const Slot &slot);
  // Lock guard for module-global state (namespace attrs + moduleVarsMirror_)
  // shared across parallel workers. Returns an unlocked guard when the
  // parallel runtime is off (legacy single-worker paths need no lock).
  std::unique_lock<std::mutex> LockGlobalVars();
  // Pull authoritative module-global values (namespace attrs) into a
  // coroutine's module-root frame (parallel runtime only; see SyncModuleAttr).
  // liveInExecutor: true when the caller knows the frame's live stack sits in
  // this executor's frameStack_ (mid-slice callers); false when the frames are
  // still parked in hf->stack (slice-start callers run before the stack swap).
  void SyncModuleRootFromAttrs(HeapFrame *hf, const char *site, bool liveInExecutor);
  // Sync a fused in-place arithmetic mutation of a module-frame local into the
  // module namespace attrs (module locals ARE module globals). Self-guarded:
  // non-module frames return without doing anything.
  void SyncMutatedModuleLocal(size_t localIndex, const Slot &slot);

  // Check private access restriction: _-prefix members blocked from outside
  void CheckPrivateAccess(Object *obj, const std::string &memberName);
  // True when the current frame owns the target object: same module namespace
  // or the method receiver itself (this). Single source of truth for the
  // allow-list shared by CheckPrivateAccess and the reflection builtins.
  bool IsInternalObjectAccess(Object *obj);

  // Find class code index by class name
  size_t FindClassCodeIndex(const std::string &className);

  // Lightweight args view - avoids heap allocation in hot method dispatch paths.
  // Points into the VM stack or a local buffer; does NOT own the slots.
  struct SlotArgsView {
    const Slot *data_;
    size_t size_;
    SlotArgsView(const Slot *data, size_t size) : data_(data), size_(size) {}
    bool empty() const { return size_ == 0; }
    size_t size() const { return size_; }
    const Slot &operator[](size_t i) const { return data_[i]; }
    const Slot *begin() const { return data_; }
    const Slot *end() const { return data_ + size_; }
    const Slot *data() const { return data_; }
  };

  // Handle string method dispatch
  Slot HandleStringMethod(GcString *gs, const std::string &method, const SlotArgsView &args);

  // Handle bytes method dispatch
  Slot HandleBytesMethod(GcBytes *gb, const std::string &method, const SlotArgsView &args);

  // Handle array/list method dispatch
  Slot HandleListMethod(Object *arr, const std::string &method, const SlotArgsView &args);

  // Handle dict/map method dispatch
  Slot HandleDictMethod(Object *dict, const std::string &method, const SlotArgsView &args);

  // Handle set method dispatch
  Slot HandleSetMethod(Object *set, const std::string &method, const SlotArgsView &args);
  Slot HandleWaitGroupMethod(Object *wg, const std::string &method, const SlotArgsView &args);
  // Coroutine-handle method dispatch (c.wait([timeoutMs])).
  Slot HandleCoroMethod(HeapFrame *hf, const std::string &method, const SlotArgsView &args);
  // Generator object method dispatch (next()/iter()) and the step driver.
  Slot HandleGeneratorMethod(Object *gen, const std::string &method, const SlotArgsView &args);
  // Runs a generator frame until its next `yield expr` (returns the yielded
  // value) or completion (throws StopIteration carrying the return value).
  // Pumps the event loop while the body blocks on I/O.
  Slot DriveGeneratorStep(HeapFrame *hf);
  // Builds the suspended generator HeapFrame + generator object for a call
  // to a Code.isGenerator function. callArgs are bound positionally (after
  // an optional self binding); missing parameters fall back to defaults.
  Slot MakeGeneratorFromCall(size_t codeIndex, Object *moduleObject, Upvalue **upvalues, Object *selfObj,
                             std::vector<Slot> &&callArgs);
  // Wraps a generator HeapFrame in an Iterator (IteratorGenerator) so for-in,
  // map/filter/zip/enumerate can consume it through the iterator protocol.
  Slot MakeGeneratorIteratorSlot(Object *genObj);
  // True when the slot is an object carrying a generator payload.
  static bool IsGeneratorObject(const Slot &slot);
  // Removes hf's channel waiter entries (cancellation cleanup).
  void ChannelDetachParked(HeapFrame *hf);
  // Dispose a coroutine's parked channelSelect state (cancel injection,
  // coroutine DONE teardown). Delete handshake identical to the in-intrinsic
  // paths - a poll timer may be firing concurrently.
  void ChannelSelectTeardown(HeapFrame *hf);
  // Channel method dispatch (send/recv/tryRecv/close/len/closed). Returns
  // false when the call parked the current coroutine (CoroBlock); the
  // caller must rewind the instruction like the CoroBlock pattern.
  Slot HandleChannelMethod(Object *chan, const std::string &method, const SlotArgsView &args, bool *parked);
  // channelSelect(cases[, timeoutMs]) intrinsic (SPEC 13.12).
  Slot IntrinsicChannelSelect(const SlotArgsView &args);
  // panic(value) / recover() (SPEC 13.6).
  [[noreturn]] void IntrinsicPanic(const Slot &value);
  // Spawns a coroutine from the stack layout `co f(args)` ([fn, args...]);
  // returns the spawned handle with the creation GcRef held by the caller.
  HeapFrame *SpawnCoroFromStack(size_t offset);
  // Spawn a child coroutine from (codeIndex, module, upvalues, args) without
  // an ALang stack: schedOwned, rooted by the scheduler, driven by workers.
  // onComplete (optional) fires exactly once at CORO_DONE with the result
  // slot, on the thread that ran the final slice. Returns the coro handle
  // slot (the scheduler's reference is balanced by the completion path).

  // Builds the module-context root frame shared by coroutine and generator
  // frame construction (globals access + copied global values).
  Frame MakeCoroRootFrame(Object *moduleObject);
  Slot IntrinsicRecover();
  // waitAll/waitAny intrinsics (see SPEC 13.2).
  Slot IntrinsicWaitAll(const SlotArgsView &args);
  Slot IntrinsicWaitAny(const SlotArgsView &args);
  enum class MultiWaitMode { kAny, kAll };
  // Worker-context multi-target result wait (see IntrinsicWaitAny /
  // IntrinsicWaitAny): parks the caller as a result observer of every
  // unfinished target instead of running a blocking pump inside its own
  // slice. The argument list pins every target for the whole call, so the
  // park only tracks waiter registrations plus the deadline timer - no
  // resultPinFor juggling. The park state lives for the whole call so the
  // cancel/DONE teardowns find it even when the frame dies mid-loop
  // unparked.
  Slot MultiTargetWorkerWait(MultiWaitMode mode, const std::vector<HeapFrame *> &targets,
                             const std::chrono::steady_clock::time_point *deadline);
  // Dispose a parked waitAny's deadline timer and waiter registrations
  // (FinishCoro DONE bookkeeping and the cancel injection).
  void WaitAnyParkTeardown(HeapFrame *hf);
  // Extract a coroutine handle slot, nullptr on anything else.
  static HeapFrame *CoroHandleFromSlot(const Slot &slot);
  // Wave 5: mutex/atomic/coScope method dispatch (SPEC 13.13).
  Slot HandleMutexMethod(Object *m, const std::string &method, const SlotArgsView &args, bool *parked);
  // FIFO ownership hand-off for an unlock or a dead-owner release (data->mu
  // held by the caller): the front live waiter acquires, or the lock frees.
  void MutexTransferOwnership(MutexData *data);
  Slot HandleAtomicMethod(Object *a, const std::string &method, const SlotArgsView &args);
  Slot HandleScopeMethod(Object *sc, const std::string &method, const SlotArgsView &args, bool *parked);
  // Optional trailing timeoutMs argument (int >= 0). Returns false when absent.
  bool ParseWaitTimeout(const SlotArgsView &args, std::chrono::steady_clock::time_point *outDeadline);
  void WakeWaitGroupWaiters(WaitGroupData *data);
  void MarkUnobservedFault(HeapFrame *hf);
  // Formats the deferred unobserved-fault record for the watchdog dump
  // (SysMon is a friend). Empty string when no unobserved fault is pending.
  std::string FormatUnobservedFaults();
  void WgWaitTeardown(HeapFrame *hf);
  // Drops a finished coroutine's stdout park registry entry and releases
  // stdout ownership if it died holding the stream (cancelled/faulted
  // writer). Idempotent; see FinishCoro.
  void StdoutTeardown(HeapFrame *hf);

  // Core eval/exec implementation with optional dict-based namespaces
  Slot EvalOrExec(const char *codeStr, Object *globalDict, Object *localDict, bool isEval);

  // Dynamically compile and execute a code string at runtime (eval intrinsic)
  Slot EvalString(const char *codeStr);

  // Execute code string for side effects (exec intrinsic)
  void ExecString(const char *codeStr, Object *globalDict, Object *localDict);

  void DumpStack();

  bool StartGraph(const Code &code);
  void FinishGraph(const Frame &frame);
  void AddGraphParameter(const Code &code, const Slot &arg);
  bool CallCode(size_t codeIndex, size_t argsSize, Object *moduleObject, Upvalue **upvalues);
  bool TryRunRecursiveAddSub(size_t codeIndex, const Slot &arg, Slot &result);

  // Sync eval frame's names dict entries to GlobalVars. Called on frame
  // exhaustion in EvalOrExec and also from the exception handler when a
  // throw/error escapes the eval's own try/catch.
  void SyncNamesToGlobalVars(size_t savedDepth);
  void SyncNamesToDict(Object *dict);

  // Deeply re-intern all strings inside an Object (dict keys/values, array elements, set members)
  void InternDeep(Object *obj);

  StableVector<Code> codes_;

  std::string filename_;

  // Native class registration.
  struct NativeClassEntry {
    std::string name;
    std::vector<std::string> attrNames;
    std::function<Slot(VM *, const std::vector<Slot> &, const std::string &, int, int, int)> factory;
  };
  std::unordered_map<std::string, size_t> nativeClassIndex_;
  std::vector<NativeClassEntry> nativeClasses_;

  parser::ModuleLoader nativeModuleLoader_;
  GcStringPool stringPool_;
  StringInternTable nameIntern_;
  UpvaluePool upvaluePool_;
  Upvalue *FindOrCreateOpenUpvalue(Slot *stackPtr);
  // Capture a free variable whose source is NOT a frame var slot (module or
  // object attrs maps - FlatHashMap bucket slots that Rehash/Erase invalid-
  // ate). Creates or reuses a cell upvalue that snapshots the value at capture
  // time; shared by sibling closures created during the same frame's execution
  // so get/set bindings observe one another.
  Upvalue *FindOrCreateCellUpvalue(uint32_t internId, const Slot &source);
  void InsertOpenUpvalue(Upvalue *uv);
  void CloseUpvaluesForFrame(Frame *frame);

  // Per-thread interpreter execution context (see VMExec). Single-threaded
  // runs use the embedded default; the parallel scheduler swaps execCtx_ to a
  // per-worker instance so each thread dispatches with its own frame stack,
  // caches and JIT state while sharing one heap.
  // E() binds per THREAD (t_exec), not per call site: parallel workers share
  // this VM object and each must observe its own execution state. A null
  // t_exec (every thread except spawned workers) falls back to execCtx_,
  // which points at the embedded default on the constructing thread.
  VMExec &E() const {
    VMExec *e = t_exec;
    return e != nullptr ? *e : *execCtx_;
  }

  static thread_local VMExec *t_exec;

 public:
  // Async preemption plumbing: FlagThreadAsyncPreempt is signal-safe (the
  // SIGURG handler runs on the target thread and only writes that thread's
  // own TLS word); ConsumeThreadAsyncPreempt runs on the interpreter's
  // slice-cadence check and converts the flag into a slice yield. Threads
  // not executing VM code keep the flag set until they do.
  static void FlagThreadAsyncPreempt();
  static bool ConsumeThreadAsyncPreempt();

 private:
  VMExec execDefault_;
  VMExec *execCtx_ = &execDefault_;
  // Bind this thread's execution context (worker threads call this once at
  // startup; exec must outlive the binding). Records the binding thread's
  // pthread handle in the exec: the SysMon's targeted-preemption SIGURG
  // destination (POSIX; the main thread is signaled via vmPthread_).
  void BindExec(VMExec *exec) {
    t_exec = exec;
#ifndef _WIN32
    if (exec != nullptr) {
      exec->sysThread = pthread_self();
    }
#endif
  }
  // Lazily bind a private exec for non-main threads that execute VM code
  // (BlockingWorkQueue pool threads running chunk callbacks). Registered for
  // GC-root tracing. No-op on the coordinator thread (uses execDefault_).
  void EnsureExecBound();

  // Frame pool - preallocated array for O(1) push/pop, no unique_ptr indirection.
  static constexpr size_t kFrameStackCap = 1024;
  // ALang function-recursion depth cap (AL_RECURSION_LIMIT, default 10000;
  // counts the entry frame). Frames are heap-backed, so without the cap a
  // runaway recursion would end in an undiagnosed memory-exhaustion abort.
  static constexpr size_t kDefaultMaxRecursionDepth = 10000;
  size_t maxFrameDepth_{kDefaultMaxRecursionDepth};

  // Nested wait-drive pump depth cap (AL_CO_WAIT_CHAIN_DEPTH). Sized for the
  // 8MB main-thread stack: each nested pump level pins ~90KB of native frames
  // (RunCoroUntilDone assist loop + RunCoroSlice giant frame), so 64 levels
  // leave ~2.5MB of headroom. 91 levels was the measured 8MB exhaustion point.
  static constexpr size_t kDefaultMaxWaitDriveDepth = 64;
  size_t maxWaitDriveDepth_{kDefaultMaxWaitDriveDepth};

  // Push a new frame for the given codeIndex. Returns pointer to the new frame.
  // Grows the executor frame stack if needed (rare after warmup due to reserve).
  Frame *PushFrame(size_t codeIndex);

  // Pop the current frame. No cleanup - caller must consume result before pop.
  void PopFrame() {
    CHECK_IF_FAIL(E().frameDepth_ > 0);
    --E().frameDepth_;
  }

  std::unique_ptr<runtime::GraphExecutor> graphExecutor_;  // Lazily initialized

  bool singleFunctionMode_{false};
  std::unordered_map<size_t, Slot> moduleCache_;

  std::vector<std::string> scriptOpts_;
  std::string scriptFilename_;

  // Single-char subscript cache state (the cache array itself lives in VMExec).

  // Method name cache for pointer-comparison dispatch in InstCallMethod.
  // Lazy-initialized via CachedMethodName(). Each entry is the interned char* for
  // a well-known built-in method name, enabling O(1) method dispatch.
  mutable const char *methodNameCache_[8]{nullptr};
  // GcString pointer -> interned name ID cache for InstCallMethod.
  // GcStrings are stable (interned in string pool), so the same method name
  // const always produces the same pointer. This avoids re-hashing the method
  // name string on every call. Pointer 0 (null) is never a valid GcString,
  // so "not found" from Find() correctly means "not cached".

  // Interned type-name strings for the type() intrinsic, keyed by literal pointer
  // (binary address, stable). Avoids rebuilding a temporary std::string + hash +
  // memcmp on every type() call. Non-literal pointers must not be passed.
  // Content-keyed (std::string) - a pointer-keyed cache here was unsound:
  // keys were ExceptionInfo className buffer addresses, and recycled GC
  // ExceptionInfo objects reuse addresses, so type(e).name could return a
  // previous exception's class name.
  std::unordered_map<std::string, GcString *> typeNameCache_;
  GcString *CachedTypeName(const char *name);
  // O(1) interned type-name lookup indexed by SlotType (excluding SlotObject
  // subtypes list/set/dict which are resolved via CachedTypeName). Filled lazily.
  GcString *slotTypeNameCache_[SlotEnd]{nullptr};
  GcString *SlotTypeName(SlotType t);
  uint32_t lenNameId_{0};
  uint32_t byteLenNameId_{0};
  uint32_t nameAttrId_{0};
  uint32_t resultAttrId_{0};
  uint32_t doneAttrId_{0};
  uint32_t stateAttrId_{0};
  uint32_t messageAttrId_{0};
  uint32_t filenameAttrId_{0};
  uint32_t linenoAttrId_{0};
  uint32_t colStartAttrId_{0};
  uint32_t colLenAttrId_{0};
  uint32_t classNameAttrId_{0};
  const char *CachedMethodName(int id) {
    if (methodNameCache_[id] == nullptr) {
      GcString *gs = stringPool_.Intern(kBuiltinMethodNames_[id]);
      methodNameCache_[id] = gs->data.c_str();
    }
    return methodNameCache_[id];
  }

  // Eval/exec compilation cache: key = code string, value = compiled codes.
  // Avoids re-lexing/re-parsing/re-compiling the same eval/exec string on
  // repeated calls (e.g., inside a loop or in a REPL).
  struct EvalCacheEntry {
    std::vector<Code> codes;  // Compiled codes (strings already interned)
    size_t moduleSymCount;    // codes_[0].symbols.size() at cache time
  };
  std::unordered_map<std::string, EvalCacheEntry> evalCache_;

  // Map: class code index -> defining module namespace object.
  // Used in InstCallMethod to set the correct moduleObject for instance method calls,
  // ensuring InstLoadGlobal resolves symbols against the defining module's symbol pool
  // rather than inheriting from the caller's module.
  Uint64FlatMap<Object *> classDefiningModule_;

  // Module registry: maps module name to its loaded code entry index in codes_.
  // Modules are loaded dynamically at runtime (like eval/exec), appended to codes_
  // with index remapping. Each module's .alc cache contains module-local indices only.
  std::unordered_map<std::string, size_t> moduleRegistry_;  // moduleName -> codeIndex of module entry code in codes_

  std::unordered_map<std::string, size_t>
    moduleSourcePathToIndex_;  // canonical .al path -> codeIndex (file-path dedup)

  // Keep BytecodeCache objects alive for standalone .alc module string lifetime
  std::vector<std::unique_ptr<compiler::BytecodeCache>> alcCachePool_;

  // Dynamically load a module's codes into codes_ and remap indices.
  // Returns the absolute code index of the module's entry code in codes_.
  // This follows the same pattern as EvalOrExec: append + remap.
  size_t LoadModuleCodes(const std::vector<Code> &moduleCodes, const std::string &moduleName);

  // Intern string constant pointers into VM's stringPool_ for lifetime stability.
  void StabilizeConstants(std::vector<Constant> &constants);

  // === Trace hook (sys.setTrace) ===
  Slot traceHook_;           // The installed trace function (SlotFunction when active, SlotVoid when not)
  bool traceActive_{false};  // Quick check - zero-cost branch when false
  // (The last-line tracker for redundant "line" event suppression lives in
  // VMExec - the hook fires on whichever thread executes the coroutine.)

  // Mirror of the main module frame's global variables, kept fresh by
  // MirrorMainModuleVar (hooked into InstStoreLocal/InstStoreGlobal for stores
  // that target the main module frame). The real module frame is cleared when
  // the main coroutine finishes (RunCoroSlice's DONE path), so exit handlers
  // copy globals from here. GC-rooted in GcMarkRoots and cleared before ReleaseAll.
  std::vector<Slot> moduleVarsMirror_;
  void MirrorMainModuleVar(ssize_t offset, const Slot &slot);

  // === Debug module (breakpoint, stepping) ===
  struct BreakPoint {
    std::string filename;
    int lineno;
  };
  std::vector<BreakPoint> breakPoints_;
  Slot debugCallback_;            // The debug hook function (called when breakpoint/step triggers)
  bool debugActive_{false};       // Quick check - zero-cost branch when no hook installed
  int debugStepMode_{0};          // 0=continue, 1=step into, 2=step over
  int stepOverFrameDepth_{0};     // For step-over: original frame depth at step command
  int debugPausedFrameDepth_{0};  // Frame depth at the point where debug paused (excluding callback frames)
  bool debugPaused_{false};       // True when VM is paused at a breakpoint/step

  // === JIT (Just-In-Time Compilation) ===
  // Config flags are VM-wide; the hot-path caches and the recorder live in
  // VMExec (each executor thread records/compiles its own traces). Evicted
  // traces from every executor are collected here for shutdown freeing.
  bool jitEnabled_{true};
  bool jitDump_{false};
  static constexpr uint32_t kHotThreshold = 1000;
  // Traces evicted from a VMExec jitTraceCache via a side exit. They cannot be
  // freed immediately: HandleJitSideExit runs from inside the trace's own
  // native code (the side-exit stub), so `delete` would munmap the code we
  // are returning into. They are freed at VM shutdown (~VM /
  // EmergencyReleaseAll) when no JIT code is executing.
  std::vector<jit::Trace *> orphanedTraces_;
  static thread_local VM *currentVmForJit_;
  static constexpr uint64_t JitHotKey(size_t codeIndex, size_t pc) {
    return (static_cast<uint64_t>(codeIndex) << 32) | static_cast<uint64_t>(pc);
  }
  // AL_JIT=0 escape hatch: disables trace recording without a rebuild
  // (diagnosing compiled-trace misbehavior against the interpreter).
  static bool JitDisabled() {
    static const bool disabled = [] {
      const char *env = std::getenv("AL_JIT");
      return env != nullptr && std::atoi(env) == 0;
    }();
    return disabled;
  }
  bool IsJitTraceableLoop(size_t codeIndex, size_t loopPc);

 public:
  static VM *GetCurrentVmForJit() { return currentVmForJit_; }
  void HandleJitSideExit(size_t codeIndex, uint32_t pc, uint32_t exitId, uint32_t tracePc);
};

#define BINARY_OP(OpName, OpSymbol)                                                                                  \
  void VM::InstBinary##OpName(ssize_t offset) {                                                                      \
    if (CurrentStack().Size() < 2) {                                                                                 \
      throw TypeError("stack too small for binary " #OpSymbol " (" #OpName ")", GetCurrentFileName(),                \
                      GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());                                 \
    }                                                                                                                \
    Slot rhs = std::move(CurrentStack().Back());                                                                     \
    CurrentStack().PopBack();                                                                                        \
    Slot lhs = std::move(CurrentStack().Back());                                                                     \
    if (lhs.IsInt() && rhs.IsInt()) {                                                                                \
      auto lhsVal = lhs.GetInt();                                                                                    \
      auto rhsVal = rhs.GetInt();                                                                                    \
      if (rhsVal == 0 && strcmp(#OpSymbol, "/") == 0) {                                                              \
        throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),  \
                                GetCurrentColLen());                                                                 \
      }                                                                                                              \
      if (strcmp(#OpSymbol, "/") == 0) {                                                                             \
        auto res = (double)lhsVal / (double)rhsVal;                                                                  \
        Slot slot = Slot::Float(res);                                                                                \
        LOG_D << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot); \
        CurrentStack().Back() = std::move(slot);                                                                     \
      } else {                                                                                                       \
        /* Unsigned arithmetic: well-defined two's-complement wraparound; */                                         \
        /* signed overflow would be UB now that full int64 values exist. */                                          \
        auto res = static_cast<int64_t>(static_cast<uint64_t>(lhsVal) OpSymbol static_cast<uint64_t>(rhsVal));       \
        Slot slot = Slot::Int(res);                                                                                  \
        LOG_D << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot); \
        CurrentStack().Back() = std::move(slot);                                                                     \
      }                                                                                                              \
    } else if (lhs.IsDouble() && rhs.IsDouble()) {                                                                   \
      auto lhsVal = lhs.GetFloat();                                                                                  \
      auto rhsVal = rhs.GetFloat();                                                                                  \
      if (rhsVal == 0.0 && strcmp(#OpSymbol, "/") == 0) {                                                            \
        throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),  \
                                GetCurrentColLen());                                                                 \
      }                                                                                                              \
      auto res = lhsVal OpSymbol rhsVal;                                                                             \
      Slot slot = Slot::Float(res);                                                                                  \
      LOG_D << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot);   \
      CurrentStack().Back() = std::move(slot);                                                                       \
    } else if (lhs.IsInt() && rhs.IsDouble()) {                                                                      \
      auto lhsVal = lhs.GetInt();                                                                                    \
      auto rhsVal = rhs.GetFloat();                                                                                  \
      if (rhsVal == 0.0 && strcmp(#OpSymbol, "/") == 0) {                                                            \
        throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),  \
                                GetCurrentColLen());                                                                 \
      }                                                                                                              \
      auto res = ((double)lhsVal)OpSymbol rhsVal;                                                                    \
      Slot slot = Slot::Float(res);                                                                                  \
      LOG_D << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot);   \
      CurrentStack().Back() = std::move(slot);                                                                       \
    } else if (lhs.IsDouble() && rhs.IsInt()) {                                                                      \
      auto lhsVal = lhs.GetFloat();                                                                                  \
      auto rhsVal = rhs.GetInt();                                                                                    \
      if (rhsVal == 0 && strcmp(#OpSymbol, "/") == 0) {                                                              \
        throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),  \
                                GetCurrentColLen());                                                                 \
      }                                                                                                              \
      auto res = lhsVal OpSymbol((double)rhsVal);                                                                    \
      Slot slot = Slot::Float(res);                                                                                  \
      LOG_D << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot);   \
      CurrentStack().Back() = std::move(slot);                                                                       \
    } else if (lhs.IsString() || rhs.IsString()) {                                                                   \
      if (strcmp(#OpSymbol, "+") != 0) {                                                                             \
        throw TypeError("only '+' is supported for string operation", GetCurrentFileName(), GetCurrentLineno(),      \
                        GetCurrentColStart(), GetCurrentColLen());                                                   \
      }                                                                                                              \
      GcGuard _g;                                                                                                    \
      std::string result;                                                                                            \
      result.reserve(GetSlotStrLen(lhs) + GetSlotStrLen(rhs));                                                       \
      AppendSlotStr(lhs, result);                                                                                    \
      AppendSlotStr(rhs, result);                                                                                    \
      GcString *gs = stringPool_.StoreUnique(std::move(result));                                                     \
      Slot slot = Slot::String(gs);                                                                                  \
      LOG_D << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot);   \
      CurrentStack().Back() = std::move(slot);                                                                       \
    } else {                                                                                                         \
      throw TypeError(                                                                                               \
        "unsupported types for binary operation[" #OpSymbol "]: {" + ToString(lhs) + ", " + ToString(rhs) + "}",     \
        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());                         \
    }                                                                                                                \
  }

// Unary minus operation (negate value)
#define UNARY_MINUS_OP()                                                                                     \
  void VM::InstUnaryMinus(ssize_t offset) {                                                                  \
    if (CurrentStack().Empty()) {                                                                            \
      throw TypeError("stack is empty for unary minus", GetCurrentFileName(), GetCurrentLineno(),            \
                      GetCurrentColStart(), GetCurrentColLen());                                             \
    }                                                                                                        \
    Slot val = std::move(CurrentStack().Back());                                                             \
    Slot result;                                                                                             \
    if (val.IsInt()) {                                                                                       \
      /* Unsigned negate: INT64_MIN wraps to itself (two's complement), not UB. */                           \
      result = Slot::Int(static_cast<int64_t>(0 - static_cast<uint64_t>(val.GetInt())));                     \
    } else if (val.IsFloat()) {                                                                              \
      result = Slot::Float(-val.GetFloat());                                                                 \
    } else {                                                                                                 \
      throw TypeError("unary minus only supports int or float, got: " + ToString(val), GetCurrentFileName(), \
                      GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());                         \
    }                                                                                                        \
    LOG_D << "unary minus: -" << ToString(val) << " = " << ToString(result);                                 \
    CurrentStack().Back() = std::move(result);                                                               \
  }

// Unary logical not operation (invert boolean)
// Shared truth table for condition contexts (InstJumpTrue / InstJumpFalse /
// InstUnaryNot): strings and bytes use the carried byte length (embedded NUL
// safety), containers stay rejected so every truthiness site agrees
// (SPEC 4.5.3/4.5.4). Returns false when the type is not usable as a
// condition, in which case the caller raises its own guiding TypeError.
inline bool VM::SlotConditionTruth(const Slot &val, bool &out) {
  switch (val.Type()) {
    case SlotBool: {
      out = val.GetBool();
      return true;
    }
    case SlotVoid: {
      out = false;
      return true;
    }
    case SlotInt: {
      out = (val.GetInt() != 0);
      return true;
    }
    case SlotFloat: {
      out = (val.GetFloat() != 0.0);
      return true;
    }
    case SlotString: {
      // Truthiness must use the carried byte length, not strlen: strings may
      // legally contain embedded NUL bytes (SPEC 9.3), and a NUL-leading
      // non-empty string would read as falsy through strlen.
      out = (val.GetString() != nullptr && val.GetString()->ByteLen() > 0);
      return true;
    }
    case SlotBytes: {
      out = (val.GetBytes() != nullptr && val.GetBytes()->ByteLen() > 0);
      return true;
    }
    case SlotTypeType: {
      out = true;
      return true;
    }
    case SlotException: {
      out = true;
      return true;
    }
    case SlotNativeClass: {
      out = true;
      return true;
    }
    case SlotPtr: {
      out = (val.GetPtr() != nullptr);
      return true;
    }
    default:
      return false;
  }
}

#define UNARY_NOT_OP()                                                                                                \
  void VM::InstUnaryNot(ssize_t offset) {                                                                             \
    if (CurrentStack().Empty()) {                                                                                     \
      throw TypeError("stack is empty for unary not", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), \
                      GetCurrentColLen());                                                                            \
    }                                                                                                                 \
    Slot val = std::move(CurrentStack().Back());                                                                      \
    Slot result;                                                                                                      \
    bool truth = false;                                                                                               \
    if (SlotConditionTruth(val, truth)) {                                                                             \
      result = Slot::Bool(!truth);                                                                                    \
    } else {                                                                                                          \
      throw TypeError("unary not only supports bool, int, float, string or bytes, got: " + ToString(val),             \
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());            \
    }                                                                                                                 \
    LOG_D << "unary not: not " << ToString(val) << " = " << ToString(result);                                         \
    CurrentStack().Back() = std::move(result);                                                                        \
  }

#define COMPARE_OP(CompareOpSymbol)                                                                                   \
  bool operator CompareOpSymbol(const Slot &lhs, const Slot &rhs) {                                                   \
    if (lhs.IsInlineInt() && rhs.IsInlineInt()) {                                                                     \
      /* Hot path: both inline Int47 - branch-free decode, no box test. */                                            \
      auto lhsVal = lhs.GetInlineInt();                                                                               \
      auto rhsVal = rhs.GetInlineInt();                                                                               \
      auto res = lhsVal CompareOpSymbol rhsVal;                                                                       \
      LOG_D << "compare II result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsInt() && rhs.IsInt()) {                                                                          \
      /* One or both heap-boxed int64 - box-aware decode. */                                                          \
      auto lhsVal = lhs.GetInt();                                                                                     \
      auto rhsVal = rhs.GetInt();                                                                                     \
      auto res = lhsVal CompareOpSymbol rhsVal;                                                                       \
      LOG_D << "compare II result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsDouble() && rhs.IsDouble()) {                                                                    \
      auto lhsVal = lhs.GetFloat();                                                                                   \
      auto rhsVal = rhs.GetFloat();                                                                                   \
      auto res = lhsVal CompareOpSymbol rhsVal;                                                                       \
      LOG_D << "compare FF result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsInt() && rhs.IsDouble()) {                                                                       \
      auto lhsVal = lhs.GetInt();                                                                                     \
      auto rhsVal = rhs.GetFloat();                                                                                   \
      auto res = ((double)lhsVal)CompareOpSymbol rhsVal;                                                              \
      LOG_D << "compare IF result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsDouble() && rhs.IsInt()) {                                                                       \
      auto lhsVal = lhs.GetFloat();                                                                                   \
      auto rhsVal = rhs.GetInt();                                                                                     \
      auto res = lhsVal CompareOpSymbol((double)rhsVal);                                                              \
      LOG_D << "compare FI result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsString() && rhs.IsString()) {                                                                    \
      int cmp_res;                                                                                                    \
      if (lhs.GetString() == rhs.GetString()) {                                                                       \
        cmp_res = 0;                                                                                                  \
      } else {                                                                                                        \
        /* NUL-safe full-content ordering; GcStrData is a */                                                          \
        /* basic_string, so compare() is char_traits memcmp semantics */                                              \
        cmp_res = lhs.GetString()->data.compare(rhs.GetString()->data);                                               \
      }                                                                                                               \
      auto res = cmp_res CompareOpSymbol 0;                                                                           \
      LOG_D << "compare STR result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsBool() && rhs.IsBool()) {                                                                        \
      auto lhsVal = lhs.GetBool();                                                                                    \
      auto rhsVal = rhs.GetBool();                                                                                    \
      auto res = lhsVal CompareOpSymbol rhsVal;                                                                       \
      LOG_D << "compare BB result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsTypeType() && rhs.IsTypeType()) {                                                                \
      auto res = strcmp(lhs.GetString()->c_str(), rhs.GetString()->c_str()) CompareOpSymbol 0;                        \
      LOG_D << "compare TT result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsVoid() && rhs.IsVoid()) {                                                                        \
      bool res = (strcmp(#CompareOpSymbol, "==") == 0);                                                               \
      LOG_D << "compare VV result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsBytes() && rhs.IsBytes()) {                                                                      \
      const auto *lgb = lhs.GetBytes();                                                                               \
      const auto *rgb = rhs.GetBytes();                                                                               \
      size_t lLen = (lgb != nullptr) ? lgb->ByteLen() : 0;                                                            \
      size_t rLen = (rgb != nullptr) ? rgb->ByteLen() : 0;                                                            \
      int cmpRes = 0;                                                                                                 \
      if (lgb == rgb) {                                                                                               \
        cmpRes = 0;                                                                                                   \
      } else {                                                                                                        \
        size_t minLen = (lLen < rLen) ? lLen : rLen;                                                                  \
        cmpRes = (minLen > 0) ? memcmp(lgb->data.data(), rgb->data.data(), minLen) : 0;                               \
        if (cmpRes == 0) {                                                                                            \
          cmpRes = (lLen < rLen) ? -1 : (lLen > rLen) ? 1 : 0;                                                        \
        }                                                                                                             \
      }                                                                                                               \
      bool res = (cmpRes CompareOpSymbol 0);                                                                          \
      LOG_D << "compare BTS result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsVoid() || rhs.IsVoid()) {                                                                        \
      bool res = (strcmp(#CompareOpSymbol, "!=") == 0);                                                               \
      LOG_D << "compare VX result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsException() && rhs.IsException()) {                                                              \
      bool res = (strcmp(#CompareOpSymbol, "==") == 0) ? (lhs.GetObject() == rhs.GetObject()) : true;                 \
      if (strcmp(#CompareOpSymbol, "!=") == 0) res = (lhs.GetObject() != rhs.GetObject());                            \
      LOG_D << "compare EX result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsPtr() && rhs.IsPtr()) {                                                                          \
      bool res = (strcmp(#CompareOpSymbol, "==") == 0) ? (lhs.GetObject() == rhs.GetObject()) : true;                 \
      if (strcmp(#CompareOpSymbol, "!=") == 0) res = (lhs.GetObject() != rhs.GetObject());                            \
      LOG_D << "compare PP result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.Tag() == rhs.Tag()) {                                                                              \
      /* Same unhandled type: compare by offset/addr */                                                               \
      bool res = (strcmp(#CompareOpSymbol, "==") == 0) ? (lhs.GetOffset() == rhs.GetOffset()) : true;                 \
      if (strcmp(#CompareOpSymbol, "!=") == 0) res = (lhs.GetOffset() != rhs.GetOffset());                            \
      LOG_D << "compare TT result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else {                                                                                                          \
      /* Different types: != is true, == is false, ordering is false */                                               \
      bool res = (strcmp(#CompareOpSymbol, "!=") == 0);                                                               \
      LOG_D << "compare XX result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    }                                                                                                                 \
  }
// Slot conversion helpers (defined in module_api.cc)
LangSlot ConvertVmSlotToLangSlot(VM *vm, const Slot &slot);
Slot ConvertLangSlotToVmSlot(VM *vm, const LangSlot &aslot);
void CleanupUnconsumedArgs(LangSlot *args, size_t count);
void FreeLangSlotString(const char *str);
void ConsumeLangSlotGCRef(const LangSlot &resultSlot, const LangSlot *langArgs, size_t argsSize);
void FreeLangSlotFunction(LangSlot &slot);
void GcTraceCallResultRetainers(GcCollector &gc);
void ClearCallResultRetainers();
void PushLangSlotScope();
void PopLangSlotScope();

// Crash-path terminal restore (defined in terminal.cc, one arm per platform): undoes
// setRawMode(true) from the signal/abort/SEH crash handlers before the
// forensics run. Those handlers _Exit past atexit, so without this a TUI app
// dying in raw mode leaves the user's terminal without echo or line
// discipline. Async-signal-safe on POSIX (tcsetattr + pthread_sigmask only);
// WinAPI-only on Windows.
void CrashRestoreTerminal();

// RAII guard for LangSlot scope - ensures PopLangSlotScope is called on scope exit
// (including exception paths).
class LangSlotScopeGuard {
 public:
  LangSlotScopeGuard() { PushLangSlotScope(); }
  ~LangSlotScopeGuard() { PopLangSlotScope(); }
  LangSlotScopeGuard(const LangSlotScopeGuard &) = delete;
  LangSlotScopeGuard &operator=(const LangSlotScopeGuard &) = delete;
};

}  // namespace vm
}  // namespace lang
#endif  // __VM_VM_H__
