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

// Class instructions and support: class init runner, const-type
// conversion, class definition, method-table linking, instance
// creation and lazy attribute fill, extracted verbatim from vm.cc.

#include "vm/vm.h"
#include "common/logger.h"

#include <vector>

namespace lang {
namespace vm {

void VM::RunClassInit() {
  // Cpp-transport region: this nested
  // dispatch loop runs instruction handlers for class-body initializers; a
  // TrThrow under it must keep the C++ unwind so the loop's frame-draining
  // contract holds and the enclosing dispatch's conversion catch routes the
  // exception.
  CppRegionGuard cppRegion{E()};
  const size_t initCodeIndex = static_cast<size_t>(E().frame_->code);
  const size_t initFrameDepth = E().frameDepth_;

  LOG_D << "RunClassInit: " << codes_[initCodeIndex].name << " has " << codes_[initCodeIndex].insts.size()
        << " instructions";

  while (true) {
    const auto &insts = codes_[initCodeIndex].insts;
    if (E().frame_->pc >= insts.size()) {
      break;
    }
    const InstCall &inst = insts[E().frame_->pc];
    LOG_D << "pc: " << E().frame_->pc << ", inst: " << GetInstStr(inst.inst) << ", offset: " << inst.offset;

    E().frame_->pc++;

    // Execute instruction using switch dispatch
    switch (inst.inst) {
#define INSTRUCTION(I)    \
  case Inst_##I:          \
    Inst##I(inst.offset); \
    break;
#include "compiler/instruction.list"
#include "compiler/instruction_opt.list"
#undef INSTRUCTION
      case Inst_End:
        break;
      default:
        throw RuntimeError("internal VM error", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                           GetCurrentColLen());
    }

    // Drain frames pushed by the instruction. A call-family instruction
    // targeting an ALang function pushes the callee frame (CallCode) whose
    // body only the enclosing dispatch loop would run -- this nested loop is
    // not that loop. Without draining, the next iteration reads the callee's
    // fresh pc (0) and executes the class init instruction list against the
    // wrong frame (observed as InstStoreLocal running with the callee's
    // symbol pool). Run the pushed frames to completion here: InstReturnVal
    // drops the result onto this frame's operand stack, so the initializer
    // expression continues exactly like the same call in a method body
    // (attribute initializers are ordinary per-instance
    // expressions).
    while (E().frameDepth_ > initFrameDepth && !E().coroYieldRequested_) {
      E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
      E().AnchorIP();
      while (E().frameDepth_ > initFrameDepth && E().ip_ < E().ipEnd_ && !E().coroYieldRequested_) {
        ssize_t offset = E().ip_->offset;
        int instType = E().ip_->inst;
        ++E().ip_;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;

        switch (instType) {
#define INSTRUCTION(I) \
  case Inst_##I:       \
    Inst##I(offset);   \
    break;
#include "compiler/instruction.list"
#include "compiler/instruction_opt.list"
#undef INSTRUCTION
          case Inst_End:
            break;
          default:
            throw RuntimeError("internal VM error", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                               GetCurrentColLen());
        }
      }
    }
    if (E().frameDepth_ > initFrameDepth && E().coroYieldRequested_) {
      // Async I/O yield inside an initializer call: the yield protocol parks
      // the coroutine for the scheduler, but this nested loop has no slice to
      // yield back to and the object cannot be completed. Fail with a
      // positioned diagnostic instead of spinning on the yielding native.
      throw RuntimeError("async I/O (blocking call) inside a class attribute initializer is not supported",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }

  LOG_D << "RunClassInit completed for " << codes_[initCodeIndex].name;
}

// Build a snapshot of a class's init vars after the init bytecode has run once.
// Subsequent instantiations skip re-running the bytecode and copy this snapshot
// instead. The snapshot holds borrowed refs: closures are kept alive by their
// cachedPlainMethodClosure refcount (>=1 for the VM's lifetime), and value slots
// (ints/bools/floats) are value types.
// Copies into vars use direct data_ assignment (NOT Slot::operator=): the slow
// path leaves vars slots as borrowed refs to cache-owned closures (refcount is
// owned by cachedPlainMethodClosure, not the vars slot), so re-retaining on
// copy would leak +1 per instance. The vars slot is subsequently move-assigned
// into flatAttrs and RawClear'd on GC, so no refcount churn is wanted.
bool VM::TryUseCachedClassInitVars(const Code &classCode) {
  Code &classCodeMut = const_cast<Code &>(classCode);
  auto *cached = static_cast<std::vector<Slot> *>(classCodeMut.cachedClassInitVars.Load());
  if (cached == nullptr) {
    return false;
  }
  if (cached->size() > E().frame_->vars.size()) {
    return false;
  }
  for (size_t i = 0; i < cached->size(); ++i) {
    // Plain retaining copy for every slot kind: the snapshot owns its
    // members (vector copy ctor retained each), this assignment takes one
    // more for the vars slot, the vars slot is move-assigned into
    // flatAttrs (transfer, no churn), and the instance's death releases
    // flatAttrs symmetrically. A direct data_ borrow here would make the
    // first UnrefChildSlots release steal the snapshot's ref and collapse
    // the refcount (the triple-free / poisoned-attrs family).
    E().frame_->vars[i] = (*cached)[i];
  }
  return true;
}

// Validate and store the class init vars snapshot. Returns true if the snapshot
// was built (subsequent instantiations can use the fast path). Only snapshots
// when every method slot references its cachedPlainMethodClosure (free-var-free);
// otherwise the class init stays on the slow path forever.
bool VM::BuildClassInitVarsCache(const Code &classCode) {
  Code &classCodeMut = const_cast<Code &>(classCode);
  if (classCodeMut.cachedClassInitVars.Load() != nullptr) {
    return true;
  }
  const auto &vars = E().frame_->vars;
  for (const Slot &s : vars) {
    if (s.Type() != SlotFunction && s.Type() != SlotClass && s.Type() != SlotGraph) {
      continue;
    }
    CallableExt *callable = s.GetCallable();
    if (callable == nullptr) {
      continue;
    }
    if (callable->codeIndex < 0 || static_cast<size_t>(callable->codeIndex) >= codes_.size()) {
      return false;
    }
    Code &methodCode = codes_[static_cast<size_t>(callable->codeIndex)];
    if (static_cast<CallableExt *>(methodCode.cachedPlainMethodClosure.Load()) != callable) {
      // Method has free variables (fresh closure per instance) -- unsafe to cache.
      return false;
    }
  }
  auto *snapshot = new std::vector<Slot>(vars);
  // Two workers can build the same snapshot at once: the first complete one
  // is published and owns its members, the other is destroyed here.
  if (!classCodeMut.cachedClassInitVars.Publish(snapshot)) {
    delete snapshot;
  }
  return true;
}

Slot VM::ConvertConstType(const Constant &cons) {
  Slot slot;
  switch (cons.type) {
    case ConstType_void:
      slot = Slot::Void();
      break;
    case ConstType_bool:
      slot = Slot::Bool(cons.value.bool_);
      break;
    case ConstType_int:
      slot = Slot::Int(cons.value.int_);
      break;
    case ConstType_float:
      slot = Slot::Float(cons.value.float_);
      break;
    case ConstType_str:
    case ConstType_fstr:
      // Length-aware: embedded NULs (\x00 escapes) must survive interning
      // ConstantString falls back to strlen for strLen==0
      // constants (identifier names -- no NUL possible, exact either way).
      slot = Slot::InternedString(stringPool_.Intern(ConstantString(cons)));
      return slot;
    case ConstType_bytes: {
      const char *raw = cons.value.str != nullptr ? cons.value.str : "";
      auto *gb = GcNew<GcBytes>(raw, cons.strLen > 0 ? cons.strLen : std::strlen(raw));
      slot = Slot::Bytes(gb);
      return slot;
    }
    case ConstType_list:
    case ConstType_set:
    case ConstType_dict:
      // Container-literal default: build a FRESH container on every fill so
      // each call observes its own value (the per-call new-value contract,
      // mutable defaults never alias across calls).
      slot = ConvertConstAggregate(cons);
      return slot;
    case ConstType_tensor:
      // A tensor-declared member or parameter cannot take its value from a
      // compile-time constant: the constant carries no tensor payload, and
      // the historical null-tensor placeholder was silent and unreachable
      // from the script side. A tensor value comes from the tensor()
      // intrinsic at runtime; fail loudly here.
      throw TypeError(
        "a tensor-declared target cannot be initialized from a compile-time constant; use the tensor() intrinsic",
        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    default:
      throw TypeError("unexpected constant type " + std::to_string(cons.type), GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
  }
  return slot;
}

Slot VM::ConvertConstAggregate(const Constant &cons) {
  // Same rooting discipline as the list/set/dict intrinsics: the container
  // object is a C++ local between GcNew<Object> and the data allocation -
  // root it as a temporary the moment it exists so a barrier collection may
  // run freely, and release the ref once the slot owns it.
  auto *obj = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(obj));
  GcCollector::TempRootGuard objGuard(reinterpret_cast<GcHeader *>(obj));
  obj->classCodeIndex = 0;
  const ConstantAggregate &agg = *cons.agg;
  if (agg.kind == ConstType_list) {
    obj->className = "list";
    auto *listData = GcNew<List>();
    obj->SetListData(listData);
    listData->intMode = false;
    listData->elements.reserve(agg.items.size());
    for (const auto &item : agg.items) {
      listData->elements.emplace_back(ConvertConstType(item));
    }
  } else if (agg.kind == ConstType_set) {
    obj->className = "set";
    auto *setData = GcNew<Set>();
    obj->SetSetData(setData);
    for (const auto &item : agg.items) {
      setData->members.Insert(ConvertConstType(item));
    }
  } else {
    obj->className = "dict";
    auto *dictData = GcNew<Dict>();
    obj->SetDictData(dictData);
    if (agg.items.size() % 2 != 0) {
      throw RuntimeError("corrupt dict constant: odd item count", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    for (size_t i = 0; i < agg.items.size(); i += 2) {
      dictData->entries.Insert(ConvertConstType(agg.items[i]), ConvertConstType(agg.items[i + 1]));
    }
  }
  Slot slot = Slot::MakeObject(obj);
  GcUnref(reinterpret_cast<GcHeader *>(obj));
  return slot;
}

bool VM::HasArgDefault(const Constant &cons) {
  if (cons.type == ConstType_list || cons.type == ConstType_set || cons.type == ConstType_dict) {
    return cons.agg != nullptr;
  }
  return cons.type == ConstType_int || cons.type == ConstType_float || cons.type == ConstType_bool ||
         cons.type == ConstType_void ||
         ((cons.type == ConstType_str || cons.type == ConstType_fstr) && cons.value.str != nullptr);
}

bool VM::CallCode(size_t codeIndex, size_t argsSize, Object *moduleObject, Upvalue **upvalues, Slot *closureAnchor) {
  const auto &callCode = codes()[codeIndex];
  if (StartGraph(callCode)) {
    return false;
  }

  // Generator function call: do not run the body - build the suspended
  // generator frame and push the generator object as the call result.
  if (callCode.isGenerator) {
    auto &stack = CurrentStack();
    std::vector<Slot> callArgs(argsSize);
    for (size_t i = 0; i < argsSize; ++i) {
      callArgs[i] = *(stack.rbegin() + static_cast<ptrdiff_t>(argsSize - 1 - i));
    }
    // Anchor the called closure. The generator frame borrows the closure's
    // upvalue array; a call site that popped the func slot first (keyword
    // calls, direct self-calls) may have dropped the last reference, and the
    // array would be deleted under the suspended generator (the resume reads
    // freed memory in InstLoadUpvalue).
    Slot closure;
    if (closureAnchor != nullptr) {
      closure = std::move(*closureAnchor);
      stack.Resize(stack.Size() - argsSize);  // pop args only (func slot already popped)
    } else {
      closure = *(stack.rbegin() + static_cast<ptrdiff_t>(argsSize));
      stack.Resize(stack.Size() - argsSize - 1);  // pop args + func slot
    }
    Slot genSlot =
      MakeGeneratorFromCall(codeIndex, moduleObject, upvalues, nullptr, std::move(callArgs), std::move(closure));
    stack.EmplaceBack(std::move(genSlot));
    return false;
  }

  // Capture the caller's stack SIZE as a value and REBIND the caller-stack
  // reference after PushFrame: PushFrame may reallocate the executor's frame
  // array (it grows on demand), which would leave any reference taken here
  // pointing into the freed array. The dangling read surfaced as a caller
  // stack size of 0, an underflowed arg-pop index, and an eventual opaque
  // std::bad_alloc from the SlotStack growth - deterministic at the first
  // push past the coroutine shell pre-allocation (frame 33 of a sliced
  // coroutine, whose stack is pre-sized to 32).
  const size_t callerDepth = E().frameDepth_;
  const size_t callerStackSize = CurrentStack().Size();
  // Capture the caller's call-site position before the frame switch:
  // after PushFrame the position helpers read the callee frame.
  const std::string callerFileName = GetCurrentFileName();
  const int callerLineno = GetCurrentLineno();
  const int callerColStart = GetCurrentColStart();
  const int callerColLen = GetCurrentColLen();
  E().frame_ = PushFrame(codeIndex);
  auto &callerStack = E().frameStack_[callerDepth - 1].slots;
  E().frame_->moduleObject = moduleObject;
  E().frame_->upvalues = upvalues;
  // A caller that hands an anchor keeps the callee's closure identity on the
  // frame (keyword-argument calls, name-dispatched callables, direct
  // self-calls): an own-name read inside the body loads it. InstDoCall passes
  // no anchor and moves its stack slot in after this push; the generator
  // branch above consumes the anchor instead.
  if (closureAnchor != nullptr) {
    E().frame_->retainedCallable = *closureAnchor;
  }
  // Trace hook: "call" event for function call via CallCode
  if (traceActive_) {
    E().lastTraceLineno_ = 0;  // Reset so first line in callee triggers "line" event
    CallTraceHook("call", Slot::String(InternString(callCode.name.c_str())));
  }
  auto paramsSize = callCode.argNames.size();
  if (argsSize > paramsSize) {
    std::stringstream ss;
    ss << (callCode.type == CodeGraph ? "graph" : "function");
    ss << " arguments size(" << argsSize << ") should not exceed parameters size(" << paramsSize << ").";
    throw TypeError(ss.str(), callerFileName, callerLineno, callerColStart, callerColLen);
  }

  if (argsSize > 0) {  // Has arguments.
    // Move all arguments from caller stack into callee names map.
    auto argStartIndex = callerStackSize - argsSize;
    if (argsSize > callerStackSize) {
      // The caller's operand stack holds fewer slots than this call pops:
      // argStartIndex underflowed (it wrapped below the buffer). This is
      // always a VM bug - a stack-depth contract violation upstream of the
      // call - and the silent underflow both corrupts memory before the
      // buffer and makes the trailing Resize allocate from a garbage size
      // (the bad_alloc family). Bust here with the call site's identity.
      const char *callerNm = CodeNameForDump(E().frameStack_[callerDepth - 1].code);
      std::fprintf(stderr,
                   "[CALL-UNDERFLOW] callee=%s code=%zu argsSize=%zu callerStackSize=%zu callerPc=%zu caller=%s "
                   "depth=%zu\n",
                   callCode.name.c_str(), codeIndex, argsSize, callerStackSize,
                   static_cast<size_t>(E().frameStack_[callerDepth - 1].pc), callerNm != nullptr ? callerNm : "?",
                   callerDepth);
      std::fflush(stderr);
      abort();
    }
    for (size_t i = 0; i < argsSize; ++i) {
      const auto &arg = callerStack[argStartIndex + i];

      // If call a graph.
      AddGraphParameter(callCode, arg);

      LOG_D << "vars offset: " << i << ", name: " << code().symbols[i] << ", arg: " << ToString(arg)
            << ", the same as StoreLocal.";
      E().frame_->vars[i] = std::move(arg);  // The argument name must be at the front.
    }
    callerStack.Resize(argStartIndex);
  }

  // Append default parameters for omitted arguments.
  for (size_t i = argsSize; i < paramsSize; ++i) {
    const auto &defaultValue = callCode.argDefaults[i];
    // Check if default value exists - for pre-converted, check union value based on type
    if (!HasArgDefault(defaultValue)) {
      throw TypeError("missing required argument '" + callCode.argNames[i] + "' for " + callCode.name + ".",
                      callerFileName, callerLineno, callerColStart, callerColLen);
    }
    E().frame_->vars[i] = ConvertConstType(defaultValue);
    LOG_D << "default arg offset: " << i << ", name: " << callCode.symbols[i]
          << ", arg: " << ToString(E().frame_->vars[i]);
  }
  ValidateParamTypes(callCode, *E().frame_, argsSize, callerLineno, callerColStart, callerColLen);

  E().AnchorIP();
  return true;
}

void VM::InstDefineClass(ssize_t offset) {
  LOG_D << "offset: " << offset;
  Slot classSlot;
  classSlot = Slot::Class(new CallableExt());
  classSlot.GetCallable()->codeIndex = offset;
  classSlot.GetCallable()->module = E().frame_->moduleObject;
  // Bind the class's captured variables from the compile-time records: the
  // defining frame's slots (EnclosingLocal) or the defining frame's own
  // upvalues (EnclosingUpvalue). Instance initialization shares this array
  // with the init frame, so a method closure created during initialization
  // binds the same slot its capture site resolved to. Runtime-lookup records
  // (module-level classes) bind nothing here; method captures fall back to a
  // name search as before.
  classSlot.GetCallable()->upvalues = BindClosureUpvalues(codes_[offset]);
  if (classSlot.GetCallable()->upvalues != nullptr) {
    classSlot.GetCallable()->upvalueCount = static_cast<int>(codes_[offset].freeVarNames.size());
  }
  // Classes can be defined inside functions, so parallel workers insert the
  // same class code index concurrently; the map rehash must not tear.
  {
    ContainerGuard containerGuard(*this);
    classDefiningModule_.Insert(offset, E().frame_->moduleObject);
  }
  codes_[offset].definingModulePtr_ = reinterpret_cast<uintptr_t>(E().frame_->moduleObject);
  codes_[offset].classCounterId_ = GcCollector::instance().RegisterClassCounterId(codes_[offset].name);
  LinkClassMethods(offset);
  CurrentStack().EmplaceBack(std::move(classSlot));
}

// One-time method-table link for a class with base classes (called from
// InstDefineClass). Same-module bases are already merged into the class's
// methodTable at compile time; this pass adds methods inherited from
// cross-module bases, which the compiler cannot express as module-local code
// indexes. Walks the base chain (MRO: DFS left-to-right, first wins) through
// the defining module's namespace attrs, where import statements bound the
// base class slots, and inserts missing entries. Values in an ancestor's
// methodTable are already absolute (its module was loaded and remapped first,
// guaranteed by import order). All later dispatch goes through the regular
// methodTable fast path; nothing here runs per call.
void VM::LinkClassMethods(size_t classCodeIndex) {
  // Mutates per-Code methodTableFlat / baseClassCodeIndexes / methodsLinked.
  // Classes can be defined inside functions, so InstDefineClass runs on
  // parallel workers and the per-Code state must not tear.
  ContainerGuard containerGuard(*this);
  Code &code = codes_[classCodeIndex];
  if (code.methodsLinked || code.baseClassNames.empty()) {
    return;
  }
  code.methodsLinked = true;

  std::vector<size_t> toSearch;
  std::set<size_t> visited;
  toSearch.push_back(classCodeIndex);
  while (!toSearch.empty()) {
    size_t cur = toSearch.front();
    toSearch.erase(toSearch.begin());
    if (visited.count(cur) > 0) {
      continue;
    }
    visited.insert(cur);
    const Code &curCode = codes_[cur];

    // Merge this ancestor's methods (skip the class itself; own and
    // same-module-inherited entries are already present and win).
    if (cur != classCodeIndex) {
      for (const auto &kv : curCode.methodTable) {
        if (code.methodTable.find(kv.first) == code.methodTable.end()) {
          code.methodTable[kv.first] = kv.second;
          uint32_t id = InternName(kv.first);
          code.methodTableFlat.Insert(id, kv.second);
        }
      }
    }

    // Resolve base classes and continue the walk.
    for (const auto &baseName : curCode.baseClassNames) {
      size_t baseCodeIdx = FindBaseClassCodeIndex(cur, baseName);
      if (baseCodeIdx != SIZE_MAX) {
        // Cache for other walkers (attr hierarchy search).
        bool known = false;
        for (size_t existing : code.baseClassCodeIndexes) {
          if (existing == baseCodeIdx) {
            known = true;
            break;
          }
        }
        if (!known) {
          code.baseClassCodeIndexes.push_back(baseCodeIdx);
        }
        toSearch.push_back(baseCodeIdx);
      }
    }
  }
}

// Resolve a base class binding to its class code index (SIZE_MAX when the
// binding is missing or not a class). Cross-module aware: base bindings live
// in the defining module's namespace attrs (import statements / class
// definitions); the entry-globals scan remains as a fallback for classes
// whose defining module was not recorded.
size_t VM::FindBaseClassCodeIndex(size_t classCodeIndex, const std::string &baseName) {
  const Code &code = codes_[classCodeIndex];
  Object *defModule = nullptr;
  if (code.definingModulePtr_ != 0) {
    defModule = reinterpret_cast<Object *>(code.definingModulePtr_);
  } else {
    {
      ContainerGuard containerGuard(*this);
      auto *modPtr = classDefiningModule_.Find(classCodeIndex);
      if (modPtr != nullptr) {
        defModule = *modPtr;
      }
    }
  }
  if (defModule != nullptr) {
    // Module attrs are owned by the global-vars lock (InstStoreGlobal and the
    // resume-path var sync write them under it).
    auto globalLock = LockGlobalVars();
    auto *found = defModule->attrs.Find(InternName(baseName));
    if (found != nullptr && found->Type() == SlotClass && found->GetCallable() != nullptr) {
      size_t idx = static_cast<size_t>(found->GetCallable()->codeIndex);
      if (idx < codes_.size() && codes_[idx].type == CodeClass) {
        return idx;
      }
    }
  }
  // Fall back to the entry-module globals scan (legacy path).
  auto globalVarIter = GlobalVars().begin();
  for (size_t gi = 0; gi < GlobalSyms().size() && globalVarIter != GlobalVars().end(); ++gi, ++globalVarIter) {
    if (GlobalSyms()[gi] == baseName && globalVarIter->IsClass()) {
      size_t idx = static_cast<size_t>(globalVarIter->GetCallable()->codeIndex);
      if (idx < codes_.size() && codes_[idx].type == CodeClass) {
        return idx;
      }
      break;
    }
  }
  return SIZE_MAX;
}

// ========== Native bindings on classes (module API) ==========

// Key of one native method binding: the class code index in the high half
// and the interned method-name id in the low half.
static uint64_t NativeMethodKey(size_t classCodeIndex, uint32_t methodId) {
  return (static_cast<uint64_t>(classCodeIndex) << 32) | methodId;
}

LangStatus VM::BindNativeMethod(size_t classCodeIndex, const std::string &name, uint32_t methodId, Slot value) {
  ContainerGuard containerGuard(*this);
  if (classCodeIndex >= codes_.size() || codes_[classCodeIndex].type != CodeClass) {
    return LANG_INVALID_ARG;
  }
  // An ALang method anywhere in the class chain keeps its name: the binding
  // would never be selected behind it, so a clash is rejected here.
  const Code &code = codes_[classCodeIndex];
  const uint64_t key = NativeMethodKey(classCodeIndex, methodId);
  if (code.methodTable.count(name) != 0 || code.methodTableFlat.Find(methodId) != nullptr ||
      nativeClassMethods_.count(key) != 0) {
    return LANG_INVALID_ARG;
  }
  nativeClassMethods_[key] = std::move(value);
  nativeClassBindings_.store(true, std::memory_order_release);
  return LANG_OK;
}

LangStatus VM::BindNativeConstructor(size_t classCodeIndex, Slot value) {
  ContainerGuard containerGuard(*this);
  if (classCodeIndex >= codes_.size() || codes_[classCodeIndex].type != CodeClass ||
      nativeClassConstructors_.count(classCodeIndex) != 0) {
    return LANG_INVALID_ARG;
  }
  nativeClassConstructors_[classCodeIndex] = std::move(value);
  nativeClassBindings_.store(true, std::memory_order_release);
  return LANG_OK;
}

const Slot *VM::FindNativeClassMethod(size_t classCodeIndex, uint32_t methodId) {
  const auto own = nativeClassMethods_.find(NativeMethodKey(classCodeIndex, methodId));
  if (own != nativeClassMethods_.end()) {
    return &own->second;
  }
  // The cached base indexes list every ancestor the method link resolved.
  for (const size_t baseIndex : codes_[classCodeIndex].baseClassCodeIndexes) {
    if (baseIndex >= codes_.size()) {
      continue;
    }
    const auto inherited = nativeClassMethods_.find(NativeMethodKey(baseIndex, methodId));
    if (inherited != nativeClassMethods_.end()) {
      return &inherited->second;
    }
  }
  return nullptr;
}

Slot VM::FindBoundNativeMethod(Object *obj, uint32_t methodId) {
  if (!nativeClassBindings_.load(std::memory_order_acquire)) {
    return Slot();
  }
  if (obj == nullptr || obj->classCodeIndex >= codes_.size() || codes_[obj->classCodeIndex].type != CodeClass) {
    return Slot();
  }
  ContainerGuard containerGuard(*this);
  // An ALang method of the class chain wins over a binding.
  const Code &code = codes_[obj->classCodeIndex];
  if (code.methodTableFlat.Find(methodId) != nullptr || code.methodTable.count(NameFromId(methodId)) != 0) {
    return Slot();
  }
  const Slot *bound = FindNativeClassMethod(obj->classCodeIndex, methodId);
  return bound != nullptr ? *bound : Slot();
}

void VM::CallNativeBound(const Slot &nativeValue, Object *receiver, const Slot *args, size_t argc) {
  auto *ext = nativeValue.GetNativeFunc();
  if (ext == nullptr || ext->func == nullptr) {
    return;
  }
  // Scope wrap and GC guard: the same discipline as the native method call
  // path (handouts release here, and the receiver is referenced only from
  // C++ locals while the native function runs).
  LangSlotScopeGuard lsg;
  std::vector<LangSlot> langArgs(argc);
  for (size_t i = 0; i < argc; ++i) {
    langArgs[i] = ConvertVmSlotToLangSlot(this, args[i]);
  }
  GcGuard gcGuard;
  // CallNative reads the receiver from the api struct it is given: run on
  // the thread's clone with the receiver set for the duration of the call.
  auto *callState = ModuleApiState::From(CloneApiForThread(static_cast<LangModuleApi *>(ext->api)));
  struct ReceiverRestore {
    ModuleApiState *state;
    void *saved;
    ~ReceiverRestore() { state->receiver = saved; }
  } receiverRestore{callState, callState->receiver};
  callState->receiver = receiver;
  GateNativeCall(ext, langArgs.data(), static_cast<int>(argc));
  bool yielded = false;
  Slot result;
  try {
    result = CallNative(reinterpret_cast<LangNativeFunc>(ext->func), callState->Public(), ext->data, langArgs.data(),
                        static_cast<int>(argc), &yielded);
  } catch (const Exception &) {
    CleanupUnconsumedArgs(langArgs.data(), argc);
    throw;
  } catch (const std::exception &e) {
    CleanupUnconsumedArgs(langArgs.data(), argc);
    throw RuntimeError(std::string("a bound native function failed: ") + e.what(), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  // A bound function that parks its coroutine cannot be re-dispatched from
  // here: the construction or binding site has no instruction to rewind to.
  if (yielded) {
    CleanupUnconsumedArgs(langArgs.data(), argc);
    throw RuntimeError("a bound native function may not wait for I/O", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  if (callState->pendingErrorMsg != nullptr || callState->pendingErrorTypeName != nullptr) {
    CleanupUnconsumedArgs(langArgs.data(), argc);
    RaisePendingNativeError(callState->Public());
  }
  CleanupUnconsumedArgs(langArgs.data(), argc);
}

void VM::RunNativeConstructors(Object *obj, size_t classCodeIndex, const Slot *args, size_t argc) {
  if (!nativeClassBindings_.load(std::memory_order_acquire)) {
    return;
  }
  std::vector<Slot> constructors;
  {
    ContainerGuard containerGuard(*this);
    if (classCodeIndex >= codes_.size()) {
      return;
    }
    // Base classes run first: the cached base indexes follow discovery from
    // the class downward, so the farthest ancestor comes first when read
    // backwards, and the class itself runs last.
    const Code &code = codes_[classCodeIndex];
    for (auto baseIndex = code.baseClassCodeIndexes.rbegin(); baseIndex != code.baseClassCodeIndexes.rend();
         ++baseIndex) {
      auto found = nativeClassConstructors_.find(*baseIndex);
      if (found != nativeClassConstructors_.end()) {
        constructors.push_back(found->second);
      }
    }
    auto own = nativeClassConstructors_.find(classCodeIndex);
    if (own != nativeClassConstructors_.end()) {
      constructors.push_back(own->second);
    }
  }
  for (const Slot &constructor : constructors) {
    CallNativeBound(constructor, obj, args, argc);
  }
}

void VM::AddShutdownCallback(LangModuleApi *api, void (*cb)(LangModuleApi *api, void *ctx), void *ctx) {
  std::lock_guard<std::mutex> lock(shutdownMutex_);
  if (cb == nullptr) {
    // Cancellation: every registration that carries the same context goes away.
    shutdownCallbacks_.erase(std::remove_if(shutdownCallbacks_.begin(), shutdownCallbacks_.end(),
                                            [ctx](const ModuleShutdownCallback &entry) { return entry.ctx == ctx; }),
                             shutdownCallbacks_.end());
    return;
  }
  if (!shutdownCallbacksRun_) {
    shutdownCallbacks_.push_back(ModuleShutdownCallback{api, cb, ctx});
  }
}

void VM::RunShutdownCallbacks() {
  std::vector<ModuleShutdownCallback> callbacks;
  {
    std::lock_guard<std::mutex> lock(shutdownMutex_);
    if (shutdownCallbacksRun_) {
      return;
    }
    shutdownCallbacksRun_ = true;
    callbacks.swap(shutdownCallbacks_);
  }
  // The VM is shutting down: values a callback creates release with its scope.
  for (auto callback = callbacks.rbegin(); callback != callbacks.rend(); ++callback) {
    LangSlotScopeGuard lsg;
    callback->cb(callback->api, callback->ctx);
    CleanupUnconsumedArgs(nullptr, 0);
  }
}

// Locate the attribute's init segment inside a class's bytecode: the
// instruction group ending at the StoreLocal that targets the attribute's
// symbol. Callable slots (methods / nested classes) are not attribute
// initializers, and a group carrying the inherited-init marker means this
// class itself inherited the initializer from a higher ancestor rather than
// declaring it. The last matching group wins (redeclaration semantics).
static bool FindAttrInitSegment(const Code &code, const std::string &attrName, size_t &segStart, size_t &segEnd,
                                size_t &segSymIndex) {
  const auto &insts = code.insts;
  const auto &syms = code.symbols;
  ssize_t groupStart = 0;
  bool found = false;
  for (size_t ii = 0; ii < insts.size(); ++ii) {
    const auto &inst = insts[ii];
    if (inst.inst != Inst_StoreLocal && inst.inst != Inst_StoreLocalFast) {
      continue;
    }
    const ssize_t curGroupStart = groupStart;
    groupStart = static_cast<ssize_t>(ii) + 1;
    if (inst.offset < 0 || static_cast<size_t>(inst.offset) >= syms.size()) {
      continue;
    }
    if (syms[static_cast<size_t>(inst.offset)] != attrName) {
      continue;
    }
    if (code.classMethodNames.count(attrName) > 0 ||
        (ii > 0 && (insts[ii - 1].inst == Inst_DefineClass || insts[ii - 1].inst == Inst_DefineFunc))) {
      continue;
    }
    bool hasMarker = false;
    for (ssize_t k = curGroupStart; k <= static_cast<ssize_t>(ii); ++k) {
      if (insts[k].inst == Inst_InheritAttrInit) {
        hasMarker = true;
        break;
      }
    }
    if (hasMarker) {
      continue;
    }
    segStart = static_cast<size_t>(curGroupStart);
    segEnd = ii;
    segSymIndex = static_cast<size_t>(inst.offset);
    found = true;
  }
  return found;
}

bool VM::FindInheritedAttrInitSegment(size_t classCodeIndex, const std::string &attrName, size_t &segCodeIndex,
                                      size_t &segStart, size_t &segEnd, size_t &segSymIndex) {
  // DFS pre-order over the base chain (left-to-right, diamonds deduped):
  // the nearest declaration along the inheritance chain wins, matching the
  // method-resolution order the runtime uses for inherited methods.
  auto resolveBases = [this](size_t codeIdx, std::vector<size_t> &out) {
    for (const auto &baseName : codes_[codeIdx].baseClassNames) {
      size_t idx = FindBaseClassCodeIndex(codeIdx, baseName);
      if (idx != SIZE_MAX && idx < codes_.size() && codes_[idx].type == CodeClass) {
        out.push_back(idx);
      }
    }
  };
  std::set<size_t> visited;
  std::vector<size_t> seed;
  resolveBases(classCodeIndex, seed);
  std::vector<size_t> stack;
  for (size_t i = seed.size(); i > 0; --i) {
    stack.push_back(seed[i - 1]);  // reversed so the leftmost base pops first
  }
  while (!stack.empty()) {
    const size_t cur = stack.back();
    stack.pop_back();
    if (cur >= codes_.size() || visited.count(cur) > 0) {
      continue;
    }
    visited.insert(cur);
    if (FindAttrInitSegment(codes_[cur], attrName, segStart, segEnd, segSymIndex)) {
      segCodeIndex = cur;
      return true;
    }
    std::vector<size_t> bases;
    resolveBases(cur, bases);
    for (size_t i = bases.size(); i > 0; --i) {
      stack.push_back(bases[i - 1]);
    }
  }
  return false;
}

void VM::InstInheritAttrInit(ssize_t offset) {
  LOG_D << "offset: " << offset;
  Frame *initFrame = E().frame_;
  const size_t initFrameDepth = E().frameDepth_;
  CHECK_IF_FAIL(initFrame != nullptr && initFrame->type == CodeClass);
  const Code &subCode = codes_[initFrame->code];
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < subCode.symbols.size());
  const auto &attrName = subCode.symbols[static_cast<size_t>(offset)];

  size_t segCodeIndex = 0;
  size_t segStart = 0;
  size_t segEnd = 0;
  size_t segSymIndex = 0;
  if (!FindInheritedAttrInitSegment(initFrame->code, attrName, segCodeIndex, segStart, segEnd, segSymIndex)) {
    throw RuntimeError(
      "internal error: no initializer found for inherited attribute '" + attrName + "' of class '" + subCode.name + "'",
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const Code &segCode = codes_[segCodeIndex];

  // The segment must run under the DECLARING ancestor's module semantics:
  // its module-symbol offsets and module-local code indexes belong to the
  // ancestor's unit, so the frame resolves through the ancestor's defining
  // module namespace (the same module object class definition recorded).
  Object *defModule = nullptr;
  if (segCode.definingModulePtr_ != 0) {
    defModule = reinterpret_cast<Object *>(segCode.definingModulePtr_);
  } else {
    ContainerGuard containerGuard(*this);
    auto *modPtr = classDefiningModule_.Find(segCodeIndex);
    if (modPtr != nullptr) {
      defModule = *modPtr;
    }
  }
  if (defModule == nullptr) {
    throw RuntimeError("internal error: inherited attribute '" + attrName + "' has no defining module",
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Push the ancestor frame and pre-fill vars from its constants, mirroring
  // InstNewObject's default fill (no init arguments here). The segment's
  // loads then observe exactly what a direct instantiation of the ancestor
  // would observe.
  E().frame_ = PushFrame(segCodeIndex);
  E().frame_->type = CodeClass;
  E().frame_->moduleObject = defModule;
  const auto &segConstants = segCode.constants;
  for (size_t i = 0; i < segCode.symbols.size() && i < segConstants.size(); ++i) {
    if (segConstants[i].type != End) {
      E().frame_->vars[i] = ConvertConstType(segConstants[i]);
    }
  }
  E().frame_->pc = segStart;
  const size_t ancDepth = E().frameDepth_;

  // Bounded run of the ancestor's init segment [segStart, segEnd], draining
  // callee frames exactly like RunClassInit does. The segment ends at its
  // StoreLocal; once the ancestor frame's pc passes segEnd the evaluated
  // value sits in the ancestor frame's vars.
  while (true) {
    if (E().coroYieldRequested_) {
      throw RuntimeError("async I/O (blocking call) inside an inherited class attribute initializer is not supported",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    Frame &topFrame = *E().frame_;
    if (E().frameDepth_ == ancDepth && topFrame.pc > segEnd) {
      break;
    }
    const auto &insts = codes_[topFrame.code].insts;
    if (topFrame.pc >= insts.size()) {
      throw RuntimeError("internal error: inherited attribute initializer segment ran past its end",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    const InstCall inst = insts[topFrame.pc];
    topFrame.pc++;
    switch (inst.inst) {
#define INSTRUCTION(I)    \
  case Inst_##I:          \
    Inst##I(inst.offset); \
    break;
#include "compiler/instruction.list"
#include "compiler/instruction_opt.list"
#undef INSTRUCTION
      case Inst_End:
        break;
      default:
        throw RuntimeError("internal VM error", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                           GetCurrentColLen());
    }
    while (E().frameDepth_ > ancDepth && !E().coroYieldRequested_) {
      E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
      E().AnchorIP();
      while (E().frameDepth_ > ancDepth && E().ip_ < E().ipEnd_ && !E().coroYieldRequested_) {
        ssize_t off = E().ip_->offset;
        int instType = E().ip_->inst;
        ++E().ip_;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        switch (instType) {
#define INSTRUCTION(I) \
  case Inst_##I:       \
    Inst##I(off);      \
    break;
#include "compiler/instruction.list"
#include "compiler/instruction_opt.list"
#undef INSTRUCTION
          case Inst_End:
            break;
          default:
            throw RuntimeError("internal VM error", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                               GetCurrentColLen());
        }
      }
    }
  }

  // The segment's StoreLocal landed the initializer value in the ancestor
  // frame's vars. Transfer it onto the class-init frame's operand stack
  // (the following StoreLocal binds it to the attribute slot) while the
  // ancestor frame still roots it, then pop back to the init frame.
  Frame &ancFrame = E().frameStack_[ancDepth - 1];
  SlotStack &initStack = E().frameStack_[initFrameDepth - 1].slots;
  CHECK_IF_FAIL(segSymIndex < ancFrame.vars.size());
  initStack.EmplaceBack(ancFrame.vars[segSymIndex]);
  if (E().openUpvalues_ != nullptr) {
    CloseUpvaluesForFrame(&ancFrame);
  }
  PopFrame();
  E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
}

// Typed catch filter for SlotObject values (rule 2). The
// resolution mirrors the type() intrinsic exactly so the filter matches the
// names users see from type(e).name: container subtypes first, then module /
// class code kinds, with the "declared class or subclass" contract honored by
// walking the base-class chain.
bool VM::ObjectTypeMatchesCatchFilter(Object *obj, const std::string &expectedType) {
  if (obj == nullptr) {
    return false;
  }
  if (obj->listData) {
    return expectedType == "list";
  }
  if (obj->setData) {
    return expectedType == "set";
  }
  if (obj->dictData) {
    return expectedType == "dict";
  }
  if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() &&
      codes_[obj->classCodeIndex].type == CodeModule) {
    return expectedType == "module";
  }
  if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() && codes_[obj->classCodeIndex].type == CodeClass) {
    // Walk the chain: the instance's own class or any ancestor matches.
    std::vector<size_t> toVisit{obj->classCodeIndex};
    std::set<size_t> visited;
    while (!toVisit.empty()) {
      size_t cur = toVisit.back();
      toVisit.pop_back();
      if (cur == 0 || cur >= codes_.size() || visited.count(cur) > 0) {
        continue;
      }
      visited.insert(cur);
      const Code &code = codes_[cur];
      if (code.name == expectedType) {
        return true;
      }
      for (const auto &baseName : code.baseClassNames) {
        size_t baseIdx = FindBaseClassCodeIndex(cur, baseName);
        if (baseIdx != SIZE_MAX) {
          toVisit.push_back(baseIdx);
        }
      }
    }
    return false;
  }
  // Remaining SlotObject kinds report "object" from type() as well.
  return expectedType == "object";
}

// Create a new object instance from class (new design: directly bind attrs, no constructor frame needed)
void VM::InstNewObject(ssize_t offset) {
  LOG_D << "offset: " << offset;
  // Arg count arrives straight from the bytecode operand. Cap it at the
  // 24-bit arg-count width used by the VM's other call instructions: values
  // beyond that can never sit on a real operand stack, and an unbounded range
  // here makes new[] overflow when multiplied by sizeof(Slot)
  // (-Walloc-size-larger-than under LTO).
  if (offset < 0 || offset > 0xFFFFFF) {
    throw RuntimeError("invalid argument count for NewObject", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  size_t argsSize = static_cast<size_t>(offset);

  if (CurrentStack().Size() < argsSize + 1) {
    throw RuntimeError("not enough slots for NewObject. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // 1. Read initialization parameters from stack (analogous to DoCall reading args)
  Slot initArgsBuf[8];
  Slot *initArgs = initArgsBuf;
  if (argsSize > 8) {
    initArgs = new Slot[argsSize];
  }
  auto argStartIndex = CurrentStack().Size() - argsSize;
  for (size_t i = 0; i < argsSize; ++i) {
    initArgs[i] = std::move(CurrentStack()[argStartIndex + i]);
  }
  // Erase args
  CurrentStack().Erase(CurrentStack().begin() + argStartIndex, CurrentStack().end());

  // 2. Pop class slot (analogous to DoCall pop function slot)
  // Must copy before pop_back - pop_back destroys the element and releases
  // its callable, which may free it if refcount drops to zero (e.g., class
  // slots created on-the-fly by the hierarchy search).
  Slot classSlot = CurrentStack().Back();
  CurrentStack().PopBack();

  if (classSlot.Type() == SlotNativeClass) {
    // Native class instantiation - call registered factory directly.
    size_t ncIndex = static_cast<size_t>(classSlot.GetNativeClassIndex());
    if (ncIndex >= nativeClasses_.size()) {
      throw RuntimeError("invalid native class index", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    auto &entry = nativeClasses_[ncIndex];
    std::vector<Slot> initArgsVec(initArgs, initArgs + argsSize);
    // Native constructors receive the call site for their exception metadata:
    // filename() resolves the executing frame's module file, while filename_
    // is the entry script and goes stale for calls from imported modules.
    Slot result;
    try {
      result =
        entry.factory(this, initArgsVec, filename(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    } catch (const Exception &) {
      if (argsSize > 8) {
        delete[] initArgs;
      }
      throw;
    } catch (const std::exception &e) {
      // Convert non-ALang std exceptions escaping a native factory into a
      // catchable RuntimeError - never let them reach std::terminate.
      if (argsSize > 8) {
        delete[] initArgs;
      }
      throw RuntimeError(std::string("native class constructor failed: ") + e.what(), GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    } catch (...) {
      if (argsSize > 8) {
        delete[] initArgs;
      }
      throw RuntimeError("native class constructor failed: unknown error", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    if (argsSize > 8) {
      delete[] initArgs;
    }
    CurrentStack().EmplaceBack(std::move(result));
    return;
  }

  if (classSlot.Type() != SlotClass) {
    throw TypeError("expected class slot for NewObject, got: " + std::string(GetSlotTypeStr(classSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  size_t classCodeIndex = classSlot.GetCallable()->codeIndex;
  const Code &classCode = codes_[classCodeIndex];
  const std::string &className = classCode.name;

  // 3. Push a frame for class initialization
  E().frame_ = PushFrame(classCodeIndex);
  E().frame_->type = CodeClass;
  E().frame_->moduleObject = static_cast<Object *>(classSlot.GetCallable()->module);
  // The init frame shares the class's captured variables: method closures
  // created during initialization record EnclosingUpvalue against the
  // class's capture list, and this array is what those records index.
  E().frame_->upvalues = classSlot.GetCallable()->upvalues;

  // Initialize vars with initArgs (bind by attribute order)
  // Use classCode.constants for default values when the call site passed
  // nothing (void slots - the class-call handler only forwards user-provided
  // values; declared defaults bypass the accessor setter, see the pass below).
  for (size_t i = 0; i < classCode.symbols.size(); ++i) {
    Slot varSlot;
    if (i < argsSize && initArgs[i].Type() != SlotVoid) {
      varSlot = initArgs[i];
    } else if (i < classCode.constants.size() && classCode.constants[i].type != End) {
      // Use default value from constants (pre-converted). A tensor-declared
      // member cannot take its value from a compile-time constant: the
      // compiler records the literal's own type, the constant carries no
      // tensor payload, and silently binding the raw value was the
      // null-tensor placeholder face - the member walks around as a plain
      // value under a tensor annotation. The tensor() intrinsic at runtime
      // is the only producer; fail loudly.
      if (i < classCode.varTypes.size() && classCode.varTypes[i] == ConstType_tensor) {
        throw TypeError(
          "a tensor-declared member cannot be initialized from a compile-time constant; use the tensor() intrinsic",
          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      varSlot = ConvertConstType(classCode.constants[i]);
    } else {
      // No value - use default (void)
      varSlot = Slot::Void();
    }
    E().frame_->vars[i] = varSlot;
  }

  // 4. Execute class initialization instructions
  LOG_D << "Executing class " << className << " initialization instructions, vars: " << E().frame_->vars.size();

  // Execute all instructions in class bytecode
  RunClassInit();

  // 5. Restore initArgs that were user-provided (non-void)
  // RunClassInit may have overwritten them with non-literal default expressions
  for (size_t i = 0; i < argsSize && i < E().frame_->vars.size(); ++i) {
    if (initArgs[i].Type() != SlotVoid) {
      E().frame_->vars[i] = initArgs[i];
    }
  }

  // 6. Get vars from the frame (before popping) and create object
  Object *obj = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(obj));
  obj->className = className;
  obj->classCodeIndex = classCodeIndex;
  obj->classCounterId = classCode.classCounterId_;
  if (obj->classCounterId != 0) {
    GcCollector::instance().AddClassLive(obj->classCounterId);
  }

  // Populate flat attr array directly from frame vars (fast path for class methods)
  // Note: attrs hash map is lazily populated on first use in InstLoadAttr/InstStoreAttr
  // to avoid O(N) hash table inserts per object when flatAttrs + cache is sufficient.
  obj->flatAttrs.resize(classCode.symbols.size());
  for (size_t i = 0; i < E().frame_->vars.size() && i < classCode.symbols.size(); ++i) {
    // A positional constructor argument can land on a `weak` attribute slot:
    // wrap it like a dotted store would (void stays void - unwritten weak
    // slots hold no holder).
    if (E().frame_->vars[i].Type() != SlotVoid && i < classCode.symInternIds.size() &&
        classCode.weakAttrInternIds.Find(classCode.symInternIds[i]) != nullptr) {
      E().frame_->vars[i] = WeakAttrWrap(E().frame_->vars[i]);
    }
    obj->flatAttrs[i] = std::move(E().frame_->vars[i]);
    obj->NoteAttrValue(obj->flatAttrs[i]);
  }

  // Accessor properties take user-provided constructor arguments through the
  // setter (C# object-initializer semantics): the declared default filled the
  // backing slot directly during the default fill, but a caller-supplied
  // value goes through the user code. Run after the flat array is complete so
  // the hidden accessor closures are in place, and after PopFrame-equivalent
  // bookkeeping is unnecessary - the nested call re-enters with its own
  // frames (CallSlotFunction contract). Deferred to the temp-root guarded
  // zone below via pendingSetterCalls.
  {
    std::vector<std::pair<uint32_t, Slot>> pendingSetterCalls;
    for (size_t i = 0; i < argsSize && i < classCode.symInternIds.size(); ++i) {
      if (initArgs[i].Type() == SlotVoid) {
        continue;
      }
      uint32_t setSlotFlat = 0;
      uint32_t unusedGet = 0;
      const int accFlags = PropertyAccessorLookup(obj, classCode.symInternIds[i], unusedGet, setSlotFlat);
      if ((accFlags & 2) != 0) {
        pendingSetterCalls.emplace_back(setSlotFlat, initArgs[i]);
        // The accessor property's own backing slot stays void: the setter
        // owns where the value lands.
        obj->flatAttrs[i] = Slot::Void();
      }
    }
    if (!pendingSetterCalls.empty()) {
      GcCollector::TempRootGuard objGuard(reinterpret_cast<GcHeader *>(obj));
      for (auto &call : pendingSetterCalls) {
        std::vector<Slot> setterArgs;
        setterArgs.emplace_back(Slot::MakeObject(obj));
        setterArgs.emplace_back(std::move(call.second));
        CallPropertyAccessor(obj, call.first, std::move(setterArgs));
      }
    }
  }

  // Pop init frame
  if (E().openUpvalues_ != nullptr) {
    CloseUpvaluesForFrame(E().frame_);
  }
  PopFrame();
  E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
  // Re-anchor the dispatch registers to the caller frame. RunClassInit's
  // callee-drain loop re-anchors E().ip_/ipEnd_ onto the init (and callee)
  // frames, so the caller's anchor is stale on return here - without this
  // the hot inner loop resumes into the init instruction stream against the
  // caller's frame (observed as BinaryAddConst reading the fresh object as
  // its lhs operand). Every other PopFrame site re-anchors the same way.
  E().AnchorIP();

  // The constructors bound to the class chain through the module API run
  // once the object and its attributes exist: base classes first, each with
  // the construction arguments and the new instance as the receiver.
  try {
    RunNativeConstructors(obj, classCodeIndex, initArgs, argsSize);
  } catch (...) {
    // The construction failed: the object never reaches the caller, so it
    // gives up the creation reference here instead of with the push below.
    GcUnref(reinterpret_cast<GcHeader *>(obj));
    if (argsSize > 8) {
      delete[] initArgs;
    }
    throw;
  }

  Slot objSlot = Slot::MakeObject(obj);
  GcUnref(reinterpret_cast<GcHeader *>(obj));

  // 7. Push object to caller stack
  CurrentStack().EmplaceBack(std::move(objSlot));
  if (argsSize > 8) {
    delete[] initArgs;
  }
}

// Refresh the attrs hash mirror of declared attributes from flatAttrs.
// Called by the name-keyed reflection surfaces (dir/vars/len) and the
// generic attr fallback before they read the hash. Insert replaces existing
// entries, so the mirror always matches the current flat slots: a value
// captured before a later store (such as an `attr = void` clear) can never
// surface. Dynamic attrs are untouched - they are not declared symbols and
// never live in flatAttrs.
void LazyPopulateAttrs(struct Object *obj, const struct Code &classCode) {
  // Guarded: callers vary (some hold the container mutex already - the
  // recursive mutex makes the nesting safe; unguarded callers get the same
  // serialization). Without the guard a concurrent Insert on another worker
  // can Rehash the map between our Find and Insert. The guard is a no-op
  // outside M:N mode.
  VM::ContainerGuard containerGuard(*GcCollector::instance().vm());
  for (size_t i = 0; i < obj->flatAttrs.size() && i < classCode.symInternIds.size(); ++i) {
    obj->attrs.Insert(classCode.symInternIds[i], obj->flatAttrs[i]);
    obj->NoteAttrValue(obj->flatAttrs[i]);
  }
}

// Load attribute from object (obj.attr)

}  // namespace vm
}  // namespace lang
