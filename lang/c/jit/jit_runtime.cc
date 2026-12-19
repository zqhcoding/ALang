#include "jit/jit_runtime.h"
#include "vm/vm.h"
#include "vm/gc.h"
#include <cstdio>
#include <optional>
#include <cstdlib>
#include <vector>

namespace lang {
namespace jit {

using namespace lang::vm;

const JitObjectOffsets &GetJitObjectOffsets() {
  static JitObjectOffsets offsets = [] {
    JitObjectOffsets o;
    Object dummyObj;
    List dummyList;
    Slot dummySlot;
    o.listDataOff = reinterpret_cast<const char *>(&dummyObj.listData) - reinterpret_cast<const char *>(&dummyObj);
    o.elementsDataOff =
      reinterpret_cast<const char *>(&dummyList.elements) - reinterpret_cast<const char *>(&dummyList);
    // The vector's end pointer sits one word past the begin pointer (libc++
    // __begin_/__end_ and libstdc++ _M_start/_M_finish share the layout), so
    // the compiled subscript bounds guard reads it directly and compares the
    // element address against it: byte length = end - begin, and the guard
    // exits whenever the element address is at or past the end (an unsigned
    // compare that also catches wrapped negative offsets).
    o.elementsSizeOff = o.elementsDataOff + sizeof(void *);
    o.slotDataOff = 0;
    o.flatAttrsDataOff =
      reinterpret_cast<const char *>(&dummyObj.flatAttrs) - reinterpret_cast<const char *>(&dummyObj);
    o.flatAttrsSizeOff = o.flatAttrsDataOff + sizeof(void *);
    o.intElementsDataOff =
      reinterpret_cast<const char *>(&dummyList.intElements) - reinterpret_cast<const char *>(&dummyList);
    o.intElementsSizeOff = o.intElementsDataOff + sizeof(void *);
    o.intModeOff = reinterpret_cast<const char *>(&dummyList.intMode) - reinterpret_cast<const char *>(&dummyList);
    return o;
  }();
  return offsets;
}

void JitSideExitHandler(size_t codeIndex, uint32_t pc, uint32_t exitId, uint32_t tracePc) {
  lang::vm::VM *vm = lang::vm::VM::GetCurrentVmForJit();
  if (vm == nullptr) {
    abort();
  }
  vm->HandleJitSideExit(codeIndex, pc, exitId, tracePc);
}

// Global back-edge tick counter, decremented by the compiled check at every
// loop iteration; LangJitLoopTick re-arms it on every slow-path entry (both
// the no-yield and the yield path - a counter left drained would silence
// every future tick, since the check fires on equality with zero).
// Process-global is correct while a single VM thread executes traces (the
// N:1 model); the M:N parallel runtime replaces it with a per-scheduler-
// thread counter.
std::atomic<int64_t> gJitLoopTickCounter = kJitLoopTickInterval;

// Exception stash for fallback method calls (see jit_runtime.h).
static thread_local std::optional<lang::vm::Exception> gJitStashedException;

void StashJitException(lang::vm::Exception &&ex) { gJitStashedException.emplace(std::move(ex)); }

lang::vm::Exception TakeStashedJitException() {
  lang::vm::Exception ex = std::move(*gJitStashedException);
  gJitStashedException.reset();
  return ex;
}
static_assert(std::atomic<int64_t>::is_always_lock_free, "the JIT emitters inline the counter's address");

int64_t LangJitLoopTick(void) {
  gJitLoopTickCounter.store(kJitLoopTickInterval, std::memory_order_relaxed);
  VM *vm = VM::GetCurrentVmForJit();
  if (vm != nullptr && vm->JitTickShouldYield()) {
    return 1;
  }
  return 0;
}

void JitCommitBoxedLocalAt(int64_t varsBase, int64_t localIndex, int64_t value) {
  using lang::vm::Slot;
  if (varsBase == 0 || localIndex < 0) {
    return;
  }
  Slot *vars = reinterpret_cast<Slot *>(static_cast<uintptr_t>(varsBase));
  // Same write target as the JIT fast-path store (vars.data() + localIndex).
  // Slot::Int heap-boxes values outside [-2^47, 2^47-1] and produces the
  // inline encoding otherwise; move-assign releases any old boxed value.
  // No GC hazard: the box is rooted by vars as soon as it is assigned, and
  // nothing between MakeInt64Box and the assignment can trigger a collection.
  vars[static_cast<size_t>(localIndex)] = Slot::Int(value);
}

// LangJitStoreSlotRaw: called from compiled traces for every store of raw
// slot bits into a persistent Slot (frame var). The trace registers hold
// non-owning aliases, but the target Slot's teardown releases what it holds,
// so the bits must arrive owning their implied reference: adopt through the
// same copy path a Slot copy uses (+1 for GC payloads, no-op for storeless
// tags), move the bits into the target, then park the temporary on a
// storeless tag so its destructor does not release the transferred
// reference. Overwriting the target's previous bits without releasing them
// stays as-is (masked leak, tolerated by the sweep's unreachable-object
// reclamation).
void LangJitStoreSlotRaw(uint64_t *dst, uint64_t raw) {
  Slot tmp = Slot::FromRawAdoptRef(raw);
  *dst = tmp.data_;
  tmp.data_ = Slot::kTagMisc;
}

void LangJitReleaseObjectRef(void *obj) {
  if (obj == nullptr) {
    return;
  }
  GcUnref(reinterpret_cast<GcHeader *>(obj));
}

int64_t JitLoadSubscriptInt(int64_t entityPtr, int64_t index, int32_t *status) {
  using lang::vm::List;
  using lang::vm::Object;
  // Reader-side container lock: the elements read must not race a
  // cross-worker append's vector realloc (same lock the mutation ops and the
  // interpreter's guarded loads hold). No VM on this thread means no parallel
  // runtime, so the lock is skipped there.
  std::optional<VM::ContainerGuard> containerGuard;
  if (VM *guardVm = VM::GetCurrentVmForJit()) {
    containerGuard.emplace(*guardVm);
  }
  Object *obj = reinterpret_cast<Object *>(entityPtr);
  if (obj->listData == nullptr) {
    *status = 1;
    return 0;
  }
  List *arr = obj->listData;
  if (index < 0 || static_cast<size_t>(index) >= arr->elements.size()) {
    *status = 2;
    return 0;
  }
  *status = 0;
  return arr->elements[static_cast<size_t>(index)].GetInt();
}

// status is written as a full 64-bit zero/failure code so the compiled
// status check (an 8-byte load) never sees stack padding bytes.
double JitLoadSubscriptFloat(int64_t entityPtr, int64_t index, int64_t *status) {
  using lang::vm::List;
  using lang::vm::Object;
  using lang::vm::Slot;
  // Same reader-side container lock as JitLoadSubscriptInt.
  std::optional<VM::ContainerGuard> containerGuard;
  if (VM *guardVm = VM::GetCurrentVmForJit()) {
    containerGuard.emplace(*guardVm);
  }
  Object *obj = reinterpret_cast<Object *>(entityPtr);
  if (obj->listData == nullptr) {
    *status = 1;
    return 0.0;
  }
  List *arr = obj->listData;
  if (index < 0 || static_cast<size_t>(index) >= arr->elements.size()) {
    *status = 2;
    return 0.0;
  }
  const Slot &elem = arr->elements[static_cast<size_t>(index)];
  // The element must actually be a double: a heap-boxed int64 (kTagInt64Box)
  // or any NaN-boxed non-float read as raw double bits returns garbage.
  if (!elem.IsDouble()) {
    *status = 3;
    return 0.0;
  }
  *status = 0;
  return elem.GetFloat();
}

uint64_t LangJitSubscriptString(int64_t gsPtr, int64_t index) {
  using lang::vm::GcString;
  using lang::vm::VM;
  // Local loads carry the string tag. Nested subscripts supply a bare interned pointer.
  GcString *gs = reinterpret_cast<GcString *>(static_cast<uint64_t>(gsPtr) & lang::vm::Slot::kPtrMask);
  if (gs == nullptr || gs->data.empty()) {
    return 0;
  }
  // ASCII fast path only: the borrowed intern result and the O(1) byte
  // index are only valid when every codepoint is one byte.
  if (gs->CodepointCount() != gs->ByteLen()) {
    return 0;
  }
  if (index < 0 || index >= static_cast<int64_t>(gs->ByteLen())) {
    return 0;
  }
  VM *vm = VM::GetCurrentVmForJit();
  if (vm == nullptr) {
    return 0;
  }
  GcString *ch = vm->InternChar(gs->data[static_cast<size_t>(index)]);
  return reinterpret_cast<uint64_t>(ch);
}

int64_t JitLoadSubscriptDict(int64_t objPtr, int64_t keyInt, int32_t *status) {
  using lang::vm::Object;
  using lang::vm::Slot;
  using lang::vm::VM;
  std::optional<VM::ContainerGuard> containerGuard;
  if (VM *guardVm = VM::GetCurrentVmForJit()) {
    containerGuard.emplace(*guardVm);
  }
  Object *obj = reinterpret_cast<Object *>(objPtr);
  if (obj == nullptr || obj->dictData == nullptr) {
    *status = 1;
    return 0;
  }
  // An observed container must go through the interpreter's notify layer:
  // side exit so the subscript re-executes with the read event.
  if ((reinterpret_cast<GcHeader *>(obj)->sweepGrace.load(std::memory_order_relaxed) & kContainerTrackedFlag) != 0) {
    *status = 4;
    return 0;
  }
  const Slot *found = obj->dictData->entries.Find(Slot::Int(keyInt));
  if (found == nullptr) {
    *status = 2;
    return 0;
  }
  // Only an inline int payload is trace-shaped: a float, a heap-boxed int64
  // (kTagInt64Box) or any other representation would be read as garbage
  // bits - side exit instead.
  if (found->Type() != lang::vm::SlotInt) {
    *status = 3;
    return 0;
  }
  *status = 0;
  return found->GetInt();
}

void JitStoreSubscriptDict(int64_t objPtr, int64_t keyInt, int64_t valueInt, int32_t *status) {
  using lang::vm::Object;
  using lang::vm::Slot;
  using lang::vm::VM;
  std::optional<VM::ContainerGuard> containerGuard;
  if (VM *guardVm = VM::GetCurrentVmForJit()) {
    containerGuard.emplace(*guardVm);
  }
  Object *obj = reinterpret_cast<Object *>(objPtr);
  if (obj == nullptr || obj->dictData == nullptr) {
    *status = 1;
    return;
  }
  // An observed container must go through the interpreter's notify layer:
  // side exit so the store re-executes with the write event (op, key, value,
  // oldValue).
  if ((reinterpret_cast<GcHeader *>(obj)->sweepGrace.load(std::memory_order_relaxed) & kContainerTrackedFlag) != 0) {
    *status = 4;
    return;
  }
  // int keys are always legal container keys (the generic IsLegalContainerKey
  // check only rejects containers/objects that are not class instances).
  obj->dictData->entries[Slot::Int(keyInt)] = Slot::Int(valueInt);
  *status = 0;
}

int64_t JitLoadAttrInt(int64_t objPtr, int64_t flatIdx, int64_t recordedClassCodeIndex, int32_t *status) {
  using lang::vm::Object;
  Object *obj = reinterpret_cast<Object *>(objPtr);
  if (obj == nullptr || flatIdx < 0 || static_cast<size_t>(flatIdx) >= obj->flatAttrs.size()) {
    *status = 1;
    return 0;
  }
  // A receiver of a different class must not take the recorded flat index:
  // a divergent (multiple-inheritance) layout would redirect the read to
  // whatever attr sits at that index in the receiver's layout - a value-tag
  // match would let the wrong slot's contents through unchallenged. The side
  // exit resumes at a stack-neutral pc so the interpreter re-runs the load
  // with its full layout-remap semantics (status=2, same classification as
  // the store's class redo).
  if (recordedClassCodeIndex > 0 && obj->classCodeIndex != static_cast<size_t>(recordedClassCodeIndex)) {
    *status = 2;
    return 0;
  }
  const lang::vm::Slot &attr = obj->flatAttrs[static_cast<size_t>(flatIdx)];
  // The attribute must actually be an int (inline Int47 or heap-boxed int64 -
  // GetInt handles both): a slot that transitioned to a double since recording
  // would decode as garbage through the inline-int path.
  if (!attr.IsInt()) {
    *status = 3;
    return 0;
  }
  *status = 0;
  int64_t rv = attr.GetInt();
  return rv;
}

double JitLoadAttrFloat(int64_t objPtr, int64_t flatIdx, int64_t recordedClassCodeIndex, int64_t *status) {
  using lang::vm::Object;
  using lang::vm::Slot;
  Object *obj = reinterpret_cast<Object *>(objPtr);
  if (obj == nullptr || flatIdx < 0 || static_cast<size_t>(flatIdx) >= obj->flatAttrs.size()) {
    *status = 1;
    return 0.0;
  }
  // Class flip guard, same rationale as the int variant above.
  if (recordedClassCodeIndex > 0 && obj->classCodeIndex != static_cast<size_t>(recordedClassCodeIndex)) {
    *status = 2;
    return 0.0;
  }
  const Slot &attr = obj->flatAttrs[static_cast<size_t>(flatIdx)];
  // The attribute must actually be a double: a heap-boxed int64
  // (kTagInt64Box) or any NaN-boxed non-float read as raw double bits
  // returns garbage.
  if (!attr.IsDouble()) {
    *status = 3;
    return 0.0;
  }
  *status = 0;
  return attr.GetFloat();
}

void JitStoreAttrInt(int64_t objPtr, int64_t flatIdx, int64_t value, int64_t recordedClassCodeIndex, int32_t *status) {
  using lang::vm::Object;
  using lang::vm::Slot;
  Object *obj = reinterpret_cast<Object *>(objPtr);
  if (obj == nullptr || flatIdx < 0 || static_cast<size_t>(flatIdx) >= obj->flatAttrs.size()) {
    *status = 1;
    return;
  }
  // A receiver of a different class must not take the recorded flat index:
  // a divergent (multiple-inheritance) layout would redirect the write to
  // whatever attr sits at that index in the receiver's layout. The redo
  // re-executes the store interpreted, which applies the layout remap.
  if (recordedClassCodeIndex > 0 && obj->classCodeIndex != static_cast<size_t>(recordedClassCodeIndex)) {
    *status = 2;
    return;
  }
  *status = 0;
  obj->flatAttrs[static_cast<size_t>(flatIdx)] = Slot::Int(value);
}

void JitStoreAttrFloat(int64_t objPtr, int64_t flatIdx, double value, int64_t recordedClassCodeIndex, int32_t *status) {
  using lang::vm::Object;
  using lang::vm::Slot;
  Object *obj = reinterpret_cast<Object *>(objPtr);
  if (obj == nullptr || flatIdx < 0 || static_cast<size_t>(flatIdx) >= obj->flatAttrs.size()) {
    *status = 1;
    return;
  }
  if (recordedClassCodeIndex > 0 && obj->classCodeIndex != static_cast<size_t>(recordedClassCodeIndex)) {
    *status = 2;
    return;
  }
  *status = 0;
  obj->flatAttrs[static_cast<size_t>(flatIdx)] = Slot::Float(value);
}

void JitReplayStoreAttr(int64_t objRawSlot, int64_t valueRawSlot, int32_t isFloat) {
  VM *vm = VM::GetCurrentVmForJit();
  if (vm == nullptr) {
    return;
  }
  vm->JitReplayStoreAttrFromJit(static_cast<uint64_t>(objRawSlot), static_cast<uint64_t>(valueRawSlot), isFloat);
}

// Delegate a fallback method dispatch to the interpreter's own
// InstCallMethod: every dispatch form the flat method table does not cover
// (native module methods, container/weak/coro/exception methods, dynamic
// attrs) is implemented there, and duplicating it here would let the compiled
// trace disagree with the interpreter. The operands are re-pushed in the
// interpreter's stack layout ([obj, methodName, args...]), dispatched, and
// the result read back. A park inside the dispatch follows the interpreter's
// own park contract (pc rewound to the call, operands left on the stack), so
// the re-dispatch continues exactly where the interpreter would.
int64_t JitDelegateMethodDispatch(VM *vm, uint32_t internId, int64_t argCount, int64_t argValuesPtr, int32_t *status) {
  auto &stack = vm->CurrentStack();
  try {
    // Slot::String adopts its own reference on the interned name; the dispatch
    // pops obj + name + args off the stack on every completed path.
    stack.PushBack(Slot::String(vm->InternString(vm->NameFromId(internId).c_str())));
    if (argCount > 0 && argValuesPtr != 0) {
      uint64_t *rawArgs = reinterpret_cast<uint64_t *>(argValuesPtr);
      for (int64_t i = 0; i < argCount; ++i) {
        stack.PushBack(Slot::FromRawAdoptRef(rawArgs[i]));
      }
    }
    vm->CallMethodFromJit(static_cast<ssize_t>(argCount));
  } catch (lang::vm::Exception &ex) {
    // The dispatch committed its side effects before raising (the same
    // exactly-once contract as the bytecode path): stash and report the
    // exception status so the compiled site resumes past the call and
    // re-raises. Leftover operand slots are reclaimed by the handler
    // landing's stack restore (or by the unwind on an uncaught throw).
    StashJitException(std::move(ex));
    *status = kJitExceptionStatus;
    return 0;
  } catch (...) {
    *status = 1;
    return 0;
  }
  if (vm->E().coroYieldRequested_) {
    // The dispatch parked the coroutine (rendezvous send/recv, waitGroup
    // wait, native blocking): the interpreter rewound the traced frame's pc
    // to the call and left the operands on the stack for the re-dispatch.
    // Report the park status so the compiled site exits via the park stub,
    // which keeps the trace cached and does not rewrite the pc.
    *status = kJitParkStatus;
    return 0;
  }
  if (stack.Empty()) {
    *status = 1;
    return 0;
  }
  Slot result = std::move(stack.Back());
  stack.PopBack();
  *status = 0;
  // Same reference discipline as the bytecode path below: the trace gets its
  // own adopted reference; a discarded result leaves it to the sweep.
  Slot traceResult = Slot::FromRawAdoptRef(result.data_);
  uint64_t raw = traceResult.data_;
  traceResult.data_ = Slot::kTagMisc;
  return static_cast<int64_t>(raw);
}

// JitCallMethodRuntime: called from JIT-compiled code to execute a method call.
// Bytecode methods dispatch through the flat method table; every other form
// delegates to the interpreter's InstCallMethod. Returns the raw Slot data_
// (NaN-boxed value).
// status: 0 = success, kJitParkStatus = the dispatch parked, kJitExceptionStatus
// = the dispatch raised (stashed exception), other non-zero = failure.
int64_t JitCallMethodRuntime(int64_t objPtr, int64_t methodNameId, int64_t argCount, int64_t argValuesPtr,
                             int32_t *status, int64_t resumePc) {
  VM *vm = VM::GetCurrentVmForJit();
  Object *obj = reinterpret_cast<Object *>(objPtr);

  if (obj == nullptr || obj->classCodeIndex == 0) {
    *status = 1;
    return 0;
  }
  if (obj->classCodeIndex >= vm->codes().size()) {
    *status = 1;
    return 0;
  }

  // Look up method in class method table
  uint32_t internId = static_cast<uint32_t>(methodNameId);
  auto *methodCodeIdx = vm->codes()[obj->classCodeIndex].methodTableFlat.Find(internId);
  if (methodCodeIdx == nullptr) {
    // Not a bytecode method: native module methods, builtin container/coro/
    // exception methods and dynamic attribute callables all live outside the
    // flat table. Delegate to the interpreter's dispatch instead of failing -
    // a failure here would side-exit to the loop head and replay the
    // committed window (observed as a rendezvous channel send applied twice).
    return JitDelegateMethodDispatch(vm, internId, argCount, argValuesPtr, status);
  }
  // The traced frame: CallFunctionAndReturn pushes callee frames above it and
  // leaves a parked callee's continuation inside those frames, so the caller
  // pointer must be captured before the call.
  Frame *callerFrame = vm->E().frame_;

  // Get module object from the class that OWNS the method. For own and
  // same-module-inherited methods that is the receiver's class; for
  // cross-module inherited methods (linked into the receiver's method table
  // by VM::LinkClassMethods) it is the parent's class, whose global table the
  // body was compiled against. Using the receiver's class here would resolve
  // the body's LoadGlobal slots against the caller module's globals.
  Object *moduleObject = nullptr;
  {
    size_t ownerIdx = obj->classCodeIndex;
    size_t methodCodeIdxVal = static_cast<size_t>(*methodCodeIdx);
    if (methodCodeIdxVal < vm->codes().size()) {
      size_t methodOwner = vm->codes()[methodCodeIdxVal].parentClassCodeIndex;
      if (methodOwner != 0 && methodOwner < vm->codes().size() &&
          vm->codes()[methodOwner].type == compiler::CodeType::CodeClass) {
        ownerIdx = methodOwner;
      }
    }
    if (ownerIdx < vm->codes().size() && vm->codes()[ownerIdx].definingModulePtr_ != 0) {
      moduleObject = reinterpret_cast<Object *>(vm->codes()[ownerIdx].definingModulePtr_);
    }
  }

  // Build call args: [self, args...]
  std::vector<Slot> callArgs;
  callArgs.reserve(static_cast<size_t>(argCount) + 1);
  callArgs.emplace_back(Slot::MakeObject(obj));
  // argValuesPtr points to an array of raw Slot data_ values on the native stack
  if (argCount > 0 && argValuesPtr != 0) {
    uint64_t *rawArgs = reinterpret_cast<uint64_t *>(argValuesPtr);
    for (int64_t i = 0; i < argCount; ++i) {
      // The spilled argv hold raw non-owning slot bits (the compiled trace
      // never refcounts), so each reconstructed Slot must adopt its own
      // reference - released by the callArgs teardown below. A bare data_
      // reconstruction would GcUnref a reference nobody took, dropping the
      // live argument's count once per fallback call.
      callArgs.emplace_back(Slot::FromRawAdoptRef(rawArgs[i]));
    }
  }

  // Execute the method via CallFunctionAndReturn (handles frame push/pop internally)
  // No closure anchor: this dispatch passes null upvalues (captured methods
  // resolve through the interpreter's closure search), so there is no
  // closure identity to hand to a generator target here.
  Slot result;
  try {
    result = vm->CallFunctionAndReturn(*methodCodeIdx, moduleObject, nullptr, callArgs, Slot());
  } catch (lang::vm::Exception &ex) {
    // The callee was entered - the throw unwound its frames after its side
    // effects ran, so the call is committed. Stash the exception and report
    // the exception status: the compiled site branches to the exception
    // stub, which resumes the interpreter past the call and re-raises with
    // the callee's side effects executed exactly once. A plain failure
    // status here would resume at the loop head and re-run the committed
    // window, replaying the callee a second time.
    StashJitException(std::move(ex));
    *status = kJitExceptionStatus;
    return 0;
  } catch (...) {
    *status = 1;
    return 0;
  }
  if (vm->E().coroYieldRequested_) {
    // The callee parked: its frames stay pushed with its own continuation pc
    // inside them. Point the traced frame past the call - resuming at the
    // loop head would re-run the committed loop window when the callee
    // completes (observed as a stale-value accumulator applied twice).
    callerFrame->pc = static_cast<uint32_t>(resumePc);
    *status = kJitParkStatus;
    return 0;
  }

  *status = 0;
  // `result` owns the callee's transferred return reference, but the compiled
  // trace consumes only the raw bits and cannot own a reference (registers
  // hold aliases; the store target's own Slot teardown releases what it
  // holds). Hand the trace its own reference so the consuming var's later
  // release stays balanced; a discarded result leaves that single reference
  // to the sweep's unreachable-object reclamation instead of dropping a live
  // owner's count.
  Slot traceResult = Slot::FromRawAdoptRef(result.data_);
  uint64_t raw = traceResult.data_;
  traceResult.data_ = Slot::kTagMisc;
  return static_cast<int64_t>(raw);
}

int64_t JitLoadGlobal(int64_t symIdx, int32_t *status) {
  VM *vm = VM::GetCurrentVmForJit();
  if (vm == nullptr) {
    *status = 1;
    return 0;
  }
  try {
    ssize_t offset = static_cast<ssize_t>(symIdx);
    // Directly look up from module object attributes (avoids VM stack manipulation)
    if (vm->E().frame_->moduleObject != nullptr) {
      const auto &moduleCode = vm->codes_[vm->E().frame_->moduleObject->classCodeIndex];
      if (offset >= 0 && offset < static_cast<ssize_t>(moduleCode.symbols.size())) {
        uint32_t nameId = vm->SymInternId(vm->E().frame_->moduleObject->classCodeIndex, offset);
        auto *found = vm->E().frame_->moduleObject->attrs.Find(nameId);
        if (found != nullptr) {
          *status = 0;
          return static_cast<int64_t>(found->data_);
        }
      }
    }
    // Fall back to global vars
    if (offset < 0 || offset >= static_cast<ssize_t>(vm->GlobalSyms().size())) {
      *status = 1;
      return 0;
    }
    if (offset >= static_cast<ssize_t>(vm->GlobalVars().size())) {
      vm->GlobalVars().resize(offset + 1);
    }
    Slot *slot = &vm->GlobalVars()[offset];
    if (slot->Type() == SlotInvalid || slot->Type() == SlotEnd) {
      const auto &name = vm->GlobalSyms()[offset];
      auto ncIt = vm->nativeClassIndex_.find(name);
      if (ncIt != vm->nativeClassIndex_.end()) {
        Slot ncSlot = Slot::NativeClass(static_cast<int64_t>(ncIt->second));
        *slot = ncSlot;
        *status = 0;
        return static_cast<int64_t>(ncSlot.data_);
      }
      *status = 1;
      return 0;
    }
    *status = 0;
    return static_cast<int64_t>(slot->data_);
  } catch (...) {
    *status = 1;
    return 0;
  }
}

int64_t JitNewObject(int64_t classSlotData, int64_t argCount, int64_t argValuesPtr, int32_t *status) {
  VM *vm = VM::GetCurrentVmForJit();
  if (vm == nullptr) {
    *status = 1;
    return 0;
  }
  try {
    GcGuard gcGuard;  // Prevent GC during object construction -- the Object
                      // is not yet in any GC root, so sweep could free it.
    // Extract the class callable directly from the raw slot data. We must NOT
    // store the value into a local Slot: the Slot destructor would release()
    // the CallableExt, dropping the global refcount to zero and freeing the
    // class while GlobalVars still references it (use-after-free on the next
    // JIT iteration).
    const uint64_t classData = static_cast<uint64_t>(classSlotData);
    if ((classData & Slot::kTopMask) != Slot::kTagClass) {
      *status = 1;
      return 0;
    }
    CallableExt *callable = reinterpret_cast<CallableExt *>(classData & Slot::kPtrMask);
    if (callable == nullptr) {
      *status = 1;
      return 0;
    }
    size_t classCodeIndex = callable->codeIndex;
    if (classCodeIndex >= vm->codes().size()) {
      *status = 1;
      return 0;
    }
    const auto &classCode = vm->codes()[classCodeIndex];

    // Inline PushFrame logic (PushFrame is always_inline, not linkable from jit_obj)
    if (vm->E().frameDepth_ >= vm->E().frameStack_.size()) {
      vm->E().frameStack_.resize(vm->E().frameStack_.size() * 2 + 1);
    }
    Frame &newFrame = vm->E().frameStack_[vm->E().frameDepth_];
    ++vm->E().frameDepth_;
    const auto &callCode = vm->codes_[classCodeIndex];
    newFrame.type = CodeClass;
    newFrame.code = classCodeIndex;
    newFrame.pc = 0;
    newFrame.slots.Clear();
    size_t nVars = callCode.symbols.size();
    size_t oldVars = newFrame.vars.size();
    newFrame.vars.resize(nVars);
    size_t needReset = std::min(nVars, oldVars);
    for (size_t i = 0; i < needReset; ++i) {
      newFrame.vars[i] = Slot();
    }
    newFrame.names.reset();
    newFrame.moduleObject = reinterpret_cast<Object *>(callable->module);
    newFrame.returnModuleToCaller = false;
    newFrame.cacheModule = false;
    newFrame.initializerOverrides.reset();
    newFrame.usedInitializerOverrides.reset();
    newFrame.instsBase = callCode.insts.data();
    newFrame.instsCount = callCode.insts.size();
    newFrame.numVars = nVars;
    newFrame.numArgs = callCode.argNames.size();
    newFrame.symbolIndex.reset();
    newFrame.returnStack.reset();
    newFrame.savedVars.reset();
    vm->E().frame_ = &newFrame;

    for (size_t i = 0; i < classCode.symbols.size(); ++i) {
      Slot varSlot;
      if (i < static_cast<size_t>(argCount) && argValuesPtr != 0) {
        uint64_t *rawArgs = reinterpret_cast<uint64_t *>(argValuesPtr);
        // The spilled argv hold raw non-owning slot bits (the compiled trace
        // never refcounts), so the reconstructed Slot must adopt its own
        // reference: the copy-assign below gives the frame var a second one
        // and this temporary's destructor would otherwise release a reference
        // nobody took.
        varSlot = Slot::FromRawAdoptRef(rawArgs[i]);
      } else if (i < classCode.constants.size() && classCode.constants[i].type != End) {
        varSlot = vm->ConvertConstType(classCode.constants[i]);
      } else {
        varSlot = Slot::Void();
      }
      vm->E().frame_->vars[i] = varSlot;
    }

    if (!vm->TryUseCachedClassInitVars(classCode)) {
      vm->RunClassInit();
      vm->BuildClassInitVarsCache(classCode);
    }

    for (size_t i = 0; i < static_cast<size_t>(argCount) && i < vm->E().frame_->vars.size(); ++i) {
      if (argValuesPtr != 0) {
        uint64_t *rawArgs = reinterpret_cast<uint64_t *>(argValuesPtr);
        // Same adopt as the init loop above: raw argv bits are non-owning
        // aliases, so the temporary must own its reference before the copy
        // into the frame var (whose assign takes another one for the var).
        Slot argSlot = Slot::FromRawAdoptRef(rawArgs[i]);
        if (argSlot.Type() != SlotVoid) {
          vm->E().frame_->vars[i] = argSlot;
        }
      }
    }

    Object *obj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(obj));
    obj->className = classCode.name;
    obj->classCodeIndex = classCodeIndex;
    obj->classCounterId = classCode.classCounterId_;
    if (obj->classCounterId != 0) {
      GcCollector::instance().AddClassLive(obj->classCounterId);
    }

    obj->flatAttrs.resize(classCode.symbols.size());
    for (size_t i = 0; i < vm->E().frame_->vars.size() && i < classCode.symbols.size(); ++i) {
      // A positional constructor argument can land on a `weak` attribute
      // slot: wrap it like the interpreter's InstNewObject does (void stays
      // void - unwritten weak slots hold no holder). Without the wrap a
      // compiled construction keeps the argument alive through its weak
      // attribute, silently defeating the escape hatch.
      if (vm->E().frame_->vars[i].Type() != SlotVoid && i < classCode.symInternIds.size() &&
          classCode.weakAttrInternIds.Find(classCode.symInternIds[i]) != nullptr) {
        vm->E().frame_->vars[i] = VM::WeakAttrWrap(vm->E().frame_->vars[i]);
      }
      obj->flatAttrs[i] = std::move(vm->E().frame_->vars[i]);
    }

    // Accessor properties take user-provided constructor arguments through
    // the setter (same contract as InstNewObject; declared defaults land in
    // the backing slot directly). The scan is skipped outright for classes
    // without accessors - the overwhelmingly common shape.
    if (!classCode.getterSlotFlat.Empty() || !classCode.setterSlotFlat.Empty()) {
      for (size_t i = 0; i < static_cast<size_t>(argCount) && i < classCode.symInternIds.size(); ++i) {
        if (argValuesPtr == 0) {
          break;
        }
        uint64_t *rawArgs = reinterpret_cast<uint64_t *>(argValuesPtr);
        Slot argSlot = Slot::FromRawAdoptRef(rawArgs[i]);
        if (argSlot.Type() == SlotVoid) {
          continue;
        }
        uint32_t setHandle = 0;
        uint32_t unusedGet = 0;
        const int accFlags = vm->PropertyAccessorLookup(obj, classCode.symInternIds[i], unusedGet, setHandle);
        if ((accFlags & 2) != 0) {
          obj->flatAttrs[i] = Slot::Void();
          std::vector<Slot> setterArgs;
          setterArgs.emplace_back(Slot::MakeObject(obj));
          setterArgs.emplace_back(std::move(argSlot));
          vm->CallPropertyAccessor(obj, setHandle, std::move(setterArgs));
        }
      }
    }

    // Pop init frame -- close any open upvalues before popping, matching
    // InstNewObject (vm.cc:7225-7229). Class init bytecode may open upvalues
    // (e.g., closures capturing enclosing scope); skipping the close would
    // leave dangling upvalue pointers into the recycled frame.
    if (vm->E().openUpvalues_ != nullptr) {
      vm->CloseUpvaluesForFrame(vm->E().frame_);
    }
    --vm->E().frameDepth_;
    vm->E().frame_ = &vm->E().frameStack_[vm->E().frameDepth_ - 1];
    Slot result = Slot::MakeObject(obj);
    // Don't call GcUnref here -- the JIT code still accesses obj's flatAttrs
    // via JitStoreAttrInt/JitLoadAttrInt after this function returns.
    // GcUnref would destruct the Object (freeing flatAttrs data),
    // causing use-after-free when JIT code writes to flatAttrs.
    // The object is kept alive (refcount=1 from GcRef); it will be
    // collected by the GC sweep when no longer reachable.

    *status = 0;
    return static_cast<int64_t>(result.data_);
  } catch (...) {
    *status = 1;
    return 0;
  }
}

}  // namespace jit
}  // namespace lang
