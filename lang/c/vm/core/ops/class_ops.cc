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
  // Cpp-transport region (docs/design/exception_transport.md): this nested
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
    // (SPEC 7.2: attribute initializers are ordinary per-instance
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
//
// Copies into vars use direct data_ assignment (NOT Slot::operator=): the slow
// path leaves vars slots as borrowed refs to cache-owned closures (refcount is
// owned by cachedPlainMethodClosure, not the vars slot), so re-retaining on
// copy would leak +1 per instance. The vars slot is subsequently move-assigned
// into flatAttrs and RawClear'd on GC, so no refcount churn is wanted.
bool VM::TryUseCachedClassInitVars(const Code &classCode) {
  Code &classCodeMut = const_cast<Code &>(classCode);
  auto *cached = static_cast<std::vector<Slot> *>(classCodeMut.cachedClassInitVars);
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
  if (classCodeMut.cachedClassInitVars != nullptr) {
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
    if (static_cast<CallableExt *>(methodCode.cachedPlainMethodClosure) != callable) {
      // Method has free variables (fresh closure per instance) -- unsafe to cache.
      return false;
    }
  }
  auto *snapshot = new std::vector<Slot>(vars);
  classCodeMut.cachedClassInitVars = snapshot;
  return true;
}

Slot VM::ConvertConstType(ConstType type, const std::string &value) {
  Slot slot;
  switch (type) {
    case ConstType_void: {
      slot = Slot::Void();
      return slot;
    }
    case ConstType_bool: {
      slot = Slot::Bool(value == "true" ? true : false);
      return slot;
    }
    case ConstType_int: {
      slot = Slot::Int(ParseInt64Literal(value));
      return slot;
    }
    case ConstType_float: {
      slot = Slot::Float(std::stof(value));
      return slot;
    }
    case ConstType_str: {
      GcString *gs = stringPool_.Intern(value);
      slot = Slot::String(gs);
      return slot;
    }
    case ConstType_fstr: {
      // F-string constants are handled by fstr intrinsic, not as regular constants
      GcString *gs = stringPool_.Intern(value);
      slot = Slot::String(gs);
      return slot;
    }
    case ConstType_bytes: {
      auto *gb = GcNew<GcBytes>(value);
      slot = Slot::Bytes(gb);
      return slot;
    }
    case ConstType_list:
    case ConstType_set:
    case ConstType_dict: {
      // These types are not used as constants, they are created via intrinsics
      throw TypeError("unexpected constant type " + std::to_string(type), GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
      slot = Slot();
      return slot;
    }
    case ConstType_tensor: {
      slot = Slot::Tensor(nullptr);  // string-valued members convert to a null tensor (reviews/issues/issue_294)
      return slot;
    }
    default:
      throw TypeError("unexpected constant type " + std::to_string(type), GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
      slot = Slot();
      return slot;
  }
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
      // SPEC sec 6.2.1) - mutable defaults never alias across calls.
      slot = ConvertConstAggregate(cons);
      return slot;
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

bool VM::CallCode(size_t codeIndex, size_t argsSize, Object *moduleObject, Upvalue **upvalues) {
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
    stack.Resize(stack.Size() - argsSize - 1);  // pop args + func slot
    Slot genSlot = MakeGeneratorFromCall(codeIndex, moduleObject, upvalues, nullptr, std::move(callArgs));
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
  const int callerLineno = GetCurrentLineno();
  const int callerColStart = GetCurrentColStart();
  const int callerColLen = GetCurrentColLen();
  E().frame_ = PushFrame(codeIndex);
  auto &callerStack = E().frameStack_[callerDepth - 1].slots;
  E().frame_->moduleObject = moduleObject;
  E().frame_->upvalues = upvalues;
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
    throw TypeError(ss.str(), GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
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
                      GetCurrentFileName(), callerLineno, callerColStart, callerColLen);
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

// Typed catch filter for SlotObject values (SPEC sec.18.1.5 rule 2). The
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

  // Initialize vars with initArgs (bind by attribute order)
  // Use classCode.constants for default values if not provided
  for (size_t i = 0; i < classCode.symbols.size(); ++i) {
    Slot varSlot;
    if (i < argsSize) {
      varSlot = initArgs[i];
    } else if (i < classCode.constants.size() && classCode.constants[i].type != End) {
      // Use default value from constants (pre-converted)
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

  Slot objSlot = Slot::MakeObject(obj);
  GcUnref(reinterpret_cast<GcHeader *>(obj));

  // 7. Push object to caller stack
  CurrentStack().EmplaceBack(std::move(objSlot));
  if (argsSize > 8) {
    delete[] initArgs;
  }
}

// Lazy-populate attrs hash map from flatAttrs when first accessed by name lookup.
// This avoids O(N) hash table inserts per object when all attr access goes through
// InstLoadAttrImm (which uses flatAttrs directly) or the inline method cache.
void LazyPopulateAttrs(struct Object *obj, const struct Code &classCode) {
  // Guarded: callers vary (some hold the container mutex already - the
  // recursive mutex makes the nesting safe; unguarded callers get the same
  // serialization). Without the guard a concurrent Insert on another worker
  // can Rehash the map between our Find and Insert. The guard is a no-op
  // outside M:N mode.
  VM::ContainerGuard containerGuard(*GcCollector::instance().vm());
  for (size_t i = 0; i < obj->flatAttrs.size() && i < classCode.symInternIds.size(); ++i) {
    if (obj->attrs.Find(classCode.symInternIds[i]) == nullptr) {
      obj->attrs.Insert(classCode.symInternIds[i], obj->flatAttrs[i]);
      obj->NoteAttrValue(obj->flatAttrs[i]);
    }
  }
}

// Load attribute from object (obj.attr)

}  // namespace vm
}  // namespace lang
