#ifndef __JIT_RUNTIME_H__
#define __JIT_RUNTIME_H__

#include "vm/exceptions.h"
#include <atomic>
#include <cstdint>
#include <cstddef>

namespace lang {
namespace jit {

// Compiled loop traces carry a per-trace tick counter (a register reserved
// from the allocator pool). Every back-edge decrements it; when it drains,
// the slow path calls LangJitLoopTick, which checks the enclosing coroutine
// slice's wall-time deadline. This bounds how long a traced hot loop can
// run without letting the scheduler run sibling coroutines (the interpreter
// path is bounded by the instruction-count slice; the trace's internal loop
// previously bypassed it entirely).
constexpr int64_t kJitLoopTickInterval = 4096;

// Global back-edge tick counter (defined in jit_runtime.cc): decremented by
// the compiled check at every loop iteration; LangJitLoopTick re-arms it on
// every slow-path entry (a counter left drained after a yield exit would
// silence every future tick - the check fires on equality with zero).
// Atomic relaxed: two M:N workers entering the slow path (and the JIT-side
// plain RMW the emitters inline, which TSan cannot instrument) race the
// word, and the drift is heuristic-only - a lost decrement or a foreign
// re-arm delays one worker's next tick, nothing else. The atomic keeps the
// C++-side accesses well-formed; the object representation is unchanged
// (lock-free 64-bit atomics have the same layout), so the emitted check
// code needs no rework. Per-scheduler-thread counters remain the complete
// M:N shape and stay deferred (emitter surgery on both arches for a
// best-effort yield heuristic).
extern std::atomic<int64_t> gJitLoopTickCounter;

// Fallback method-call status codes (JitCallMethodRuntime writes them; the
// compiled three-way check dispatches on them).
constexpr int32_t kJitParkStatus = 2;       // the callee parked (coroYieldRequested_)
constexpr int32_t kJitExceptionStatus = 3;  // the callee raised (stashed exception)

// Pseudo exit-id used by the back-edge yield path. Regular guard exits use
// small sequential ids; the yield exit must be distinguishable so
// VM::HandleJitSideExit can keep the trace cached instead of evicting it
// (evicting on every scheduler yield would force constant re-recording).
constexpr uint32_t kJitLoopTickYieldExitId = 0x7FFFFFFFu;

// Pseudo exit-id for a park detected after a fallback method call: the
// helper saw E().coroYieldRequested_ set, so the callee frames are parked
// with the continuation pc inside them and E().frame_ points at the callee -
// the exit path must NOT rewrite frame_->pc (that would overwrite the
// parked continuation) and must keep the trace cached.
constexpr uint32_t kJitParkYieldExitId = 0x7FFFFFFEu;

// Pseudo exit-id for an exception raised inside a fallback method call: the
// helper stashed the exception (the compiled trace cannot unwind C++
// exceptions); the exit path re-raises it so the script's handlers run with
// the callee's committed side effects executed exactly once.
constexpr uint32_t kJitExceptionExitId = 0x7FFFFFFDu;

// Stash the exception a fallback method call raised (the compiled trace
// cannot propagate C++ exceptions). The exit stub takes it back via
// TakeStashedJitException and re-raises it in the interpreter. Thread-local:
// the stash and the exit stub run on the same thread.
void StashJitException(lang::vm::Exception &&ex);
lang::vm::Exception TakeStashedJitException();

// Called from compiled trace back-edges every kJitLoopTickInterval
// iterations. Returns nonzero when the current slice must yield (deadline
// exceeded or a nested native callback blew the deadline); in that case the
// VM's E().coroYieldRequested_ is set and the caller must take the yield side
// exit. Returns 0 otherwise (the caller re-runs the check, which now falls
// through into the loop body). In both cases the counter is re-armed here.
int64_t LangJitLoopTick(void);

// codeIndex/pc/exitId describe the exit; tracePc is the trace's loopStartPc
// so the handler can evict the trace under its real cache key (the trace is
// cached under its loop-start pc, not under the exit's resume pc).
void JitSideExitHandler(size_t codeIndex, uint32_t pc, uint32_t exitId, uint32_t tracePc);

// Commit a local store whose value does not fit the inline Int47 encoding.
// Called from the store-overflow side-exit stub BEFORE the interpreter is
// resumed: the JIT's fast pack (zero-extend + tag OR) would truncate, so the
// stub first commits the boxed representation via Slot::Int. The exit's
// resume pc is the instruction after the store, so this commit is the only
// chance to keep the update (the interpreter will not re-execute the store).
// varsBase is the JIT frame's vars.data() pointer (live in the body base
// register); localIndex follows the same unchecked contract as the fast-path
// store itself.
void JitCommitBoxedLocalAt(int64_t varsBase, int64_t localIndex, int64_t value);

// Store raw slot bits into a persistent Slot (frame var) while adopting the
// reference they imply: trace registers hold non-owning aliases, but every
// persistent Slot must own its reference so its teardown's release stays
// balanced. Storeless values (inline ints, doubles, bools, void) are stored
// as-is.
void LangJitStoreSlotRaw(uint64_t *dst, uint64_t raw);

// Drop one reference on an object pointer a compiled trace no longer uses:
// JitNewObject hands the trace a construction pin (the helper's GcRef) that
// has no owner once the value's last consumer ran - the storing path adopts
// its own reference, and borrow-only consumers hold nothing. The compiled
// code emits a call to this at the constructed value's last-use node (or
// immediately when the result is dead), balancing the construction pin.
void LangJitReleaseObjectRef(void *obj);

int64_t JitLoadSubscriptInt(int64_t entityPtr, int64_t index, int32_t *status);
double JitLoadSubscriptFloat(int64_t entityPtr, int64_t index, int64_t *status);

// Dict subscript for compiled traces (int-key fast path). The LOAD helper
// returns the inline-int payload of d[key]; any mismatch - not a dict,
// missing key, or a value whose slot is not an inline int (float, boxed
// int64, object) - reports status != 0 so the compiled trace side-exits and
// the interpreter re-runs the subscript with its full semantics (KeyError,
// heterogeneous values). The STORE helper inserts/overwrites the int-keyed
// entry; rehash inside it may allocate, so it runs under the same
// ContainerGuard the interpreter's dict store holds, and callers must keep
// live registers in the spill frame across the call (the standard
// save/restore pair). status: 0 = ok, 1 = not a dict, 2 = key missing,
// 3 = value not an inline int.
int64_t JitLoadSubscriptDict(int64_t objPtr, int64_t keyInt, int32_t *status);
void JitStoreSubscriptDict(int64_t objPtr, int64_t keyInt, int64_t valueInt, int32_t *status);

// String ASCII subscript for compiled traces: mirrors the hot interpreter
// handler (ASCII shape check via CodepointCount == ByteLen, bounds check)
// and returns the borrowed intern-pool member for the character (the
// single-char cache / InternChar semantics) as a bare GcString pointer.
// Returns 0 on any mismatch - empty string, non-ASCII (multi-byte UTF-8)
// content, negative or out-of-range index, or no current VM - which the
// compiled trace turns into a side exit; the interpreter re-runs the
// subscript with its full semantics (UTF-8 codepoint indexing, negative
// wrap, IndexError). The result pointer is a borrowed reference (intern
// pool members are permanent): storing it into a frame var must produce a
// kTagInternedString slot WITHOUT any refcount adoption.
uint64_t LangJitSubscriptString(int64_t gsPtr, int64_t index);

int64_t JitLoadAttrInt(int64_t objPtr, int64_t flatIdx, int64_t recordedClassCodeIndex, int32_t *status);
double JitLoadAttrFloat(int64_t objPtr, int64_t flatIdx, int64_t recordedClassCodeIndex, int64_t *status);

void JitStoreAttrInt(int64_t objPtr, int64_t flatIdx, int64_t value, int64_t recordedClassCodeIndex, int32_t *status);
void JitStoreAttrFloat(int64_t objPtr, int64_t flatIdx, double value, int64_t recordedClassCodeIndex, int32_t *status);
// Re-arm a failed compiled attr store for interpreter execution: pushes the
// value and object slots back onto the interpreter's operand stack so the
// store instruction itself can re-run with its full semantics (flat remap,
// dictionary and hash fallbacks). Called from the store's side-exit stub
// before the interpreter resumes at the store's own pc.
void JitReplayStoreAttr(int64_t objRawSlot, int64_t valueRawSlot, int32_t isFloat);

struct JitObjectOffsets {
  size_t listDataOff;
  size_t elementsDataOff;
  size_t elementsSizeOff;
  size_t slotDataOff;
  size_t flatAttrsDataOff;
  size_t flatAttrsSizeOff;
  // Pure-int list representation (List::intElements + List::intMode): the
  // compiled int-mode subscript reads the elements through these offsets and
  // re-checks the intMode byte at runtime, side-exiting when a flush since
  // recording moved the elements into the generic vector.
  size_t intElementsDataOff;
  size_t intElementsSizeOff;
  size_t intModeOff;
};

const JitObjectOffsets &GetJitObjectOffsets();

struct JitMethodResult {
  int64_t slotData;
};

// Fallback method call: full dispatch. Bytecode methods run through the flat
// method table; every other form (native module methods, container/weak/coro/
// exception methods, dynamic attrs) delegates to the interpreter's own
// dispatch with the operands re-pushed on the interpreter stack, so the
// fallback and the interpreter agree on every method shape. Returns the raw
// Slot data_ (NaN-boxed value).
// status: 0 = success, kJitParkStatus = the dispatch parked (resume the
// interpreter per the park contract), kJitExceptionStatus = the dispatch
// raised (stashed exception), other non-zero = failure (guard exit).
// resumePc = the traced frame's post-call pc: the park path points the traced
// frame there so the interpreter continues after the call instead of
// replaying the committed loop-head window.
int64_t JitCallMethodRuntime(int64_t objPtr, int64_t methodNameId, int64_t argCount, int64_t argValuesPtr,
                             int32_t *status, int64_t resumePc);

int64_t JitLoadGlobal(int64_t symIdx, int32_t *status);

int64_t JitNewObject(int64_t classSlotData, int64_t argCount, int64_t argValuesPtr, int32_t *status);

}  // namespace jit
}  // namespace lang

#endif  // __JIT_RUNTIME_H__
