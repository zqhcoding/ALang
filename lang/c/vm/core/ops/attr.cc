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

// Attribute and subscript access instructions: load/store attr
// (flat, inline-cache and generic paths), subscript, slice and the
// for-in advance, extracted verbatim from vm.cc.

#include "vm/vm.h"
#include "common/logger.h"
#include "common/spell.h"
#include "vm/core/coro/coro_internal.h"
#include "vm/core/builtin/builtin_internal.h"

#include <vector>

// Branch-hint macro (hot attribute-access fast paths).
#ifdef _WIN32
#define ALANG_LIKELY(x) (x)
#else
#define ALANG_LIKELY(x) __builtin_expect(!!(x), 0)
#endif

// Ceiling for the gap-fill auto-extent in InstStoreSubscript.
constexpr ssize_t kListMaxElements = 1000000;

// RemapAttrFlatIdx failure sentinel: the receiver's class layout has no slot
// for the attribute the fused site was compiled against. Fused handlers treat
// it as their slow-path trigger; the value can never collide with a real
// instruction offset (flat attr indexes are small non-negative numbers).
constexpr size_t kInvalidAttrFlatIdx = static_cast<size_t>(-1);

namespace lang {
namespace vm {

// RAII guard for the per-executor notify set: the container is marked while
// its observer callback runs, and unmarked on every exit path (including a
// callback that throws).
struct ContainerNotifyGuard {
  VMExec &exec;
  const void *key;
  ContainerNotifyGuard(VMExec &e, const void *k) : exec(e), key(k) { exec.notifyingContainers_.insert(key); }
  ~ContainerNotifyGuard() { exec.notifyingContainers_.erase(key); }
};

void VM::SetContainerTracked(GcHeader *h, bool on) {
  if (on) {
    const bool alreadyTracked =
      (h->sweepGrace.fetch_or(kContainerTrackedFlag, std::memory_order_relaxed) & kContainerTrackedFlag) != 0;
    // Compiled subscript traces bypass the observation layer (they read and
    // write storage directly). A container becoming tracked invalidates
    // every compiled trace. Registration is rare, and eviction is
    // conservative-but-correct; a container that is already tracked (a
    // child inheriting its parent's observers a second time) changes
    // nothing and requests no eviction.
    if (!alreadyTracked) {
      EvictJitTracesForDebug();
    }
  } else {
    h->sweepGrace.fetch_and(~kContainerTrackedFlag, std::memory_order_relaxed);
  }
}

void VM::DetachObserversFromChild(Object *parent, Object *child) {
  if (parent == nullptr || child == nullptr || !ContainerTracked(reinterpret_cast<GcHeader *>(child))) {
    return;
  }
  ContainerGuard containerGuard(*this);
  ContainerObservers *pobs = nullptr;
  if (parent->listData != nullptr) {
    pobs = parent->listData->observers;
  } else if (parent->dictData != nullptr) {
    pobs = parent->dictData->observers;
  } else if (parent->setData != nullptr) {
    pobs = parent->setData->observers;
  }
  if (pobs == nullptr) {
    return;
  }
  ContainerObservers *cobs = nullptr;
  if (child->listData != nullptr) {
    cobs = child->listData->observers;
  } else if (child->dictData != nullptr) {
    cobs = child->dictData->observers;
  } else if (child->setData != nullptr) {
    cobs = child->setData->observers;
  }
  if (cobs == nullptr) {
    return;
  }
  // Clear exactly the inherited copies: the propagated fill-if-absent wrote
  // the parent's function objects into the child's empty slots, so identity
  // comparison separates inherited copies from the child's own registrations.
  bool anyLeft = false;
  if (cobs->writeFn.Type() == SlotFunction && cobs->writeFn.GetCallable() == pobs->writeFn.GetCallable()) {
    cobs->writeFn = Slot::Void();
  }
  if (cobs->writeFn.Type() == SlotFunction) {
    anyLeft = true;
  }
  if (cobs->readFn.Type() == SlotFunction && cobs->readFn.GetCallable() == pobs->readFn.GetCallable()) {
    cobs->readFn = Slot::Void();
  }
  if (cobs->readFn.Type() == SlotFunction) {
    anyLeft = true;
  }
  if (!anyLeft) {
    SetContainerTracked(reinterpret_cast<GcHeader *>(child), false);
  }
}

void VM::NotifyContainerWrite(Object *container, const char *op, const Slot &key, const Slot &newValue,
                              const Slot &oldValue, bool detachChild) {
  if (container == nullptr || !ContainerTracked(reinterpret_cast<GcHeader *>(container))) {
    return;
  }
  ContainerObservers *obs = nullptr;
  if (container->listData != nullptr) {
    obs = container->listData->observers;
  } else if (container->dictData != nullptr) {
    obs = container->dictData->observers;
  } else if (container->setData != nullptr) {
    obs = container->setData->observers;
  }
  if (obs == nullptr || obs->writeFn.Type() != SlotFunction) {
    return;
  }
  // Reentrancy guard: a write of the same container inside its own write
  // callback would recurse forever (the callback's write fires the same
  // notify). Point the user at a different container or at deferring the
  // mutation until after the callback returns.
  if (E().notifyingContainers_.count(container) > 0) {
    throw RuntimeError(
      "cannot modify this container inside its own observeWrite callback; modify a different container or wait "
      "until the callback returns",
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  // Deep state tracking: a container value written INTO a tracked parent
  // joins the observation set (the parent's callbacks propagate). A removal
  // event carries the REMOVED value - the detach semantics clear the
  // observers the child inherited from this parent instead of re-attaching
  // them to a value that just left the container.
  if (detachChild) {
    DetachObserversFromChild(container,
                             newValue.Type() == SlotObject ? static_cast<Object *>(newValue.GetPtr()) : nullptr);
  } else {
    PropagateObserversToChild(container, newValue);
  }
  std::vector<Slot> args;
  args.emplace_back(Slot::MakeObject(container));
  args.emplace_back(Slot::String(InternString(op)));
  args.emplace_back(key);
  args.emplace_back(newValue);
  args.emplace_back(oldValue);
  ContainerNotifyGuard notifyGuard(E(), container);
  CallSlotFunction(obs->writeFn, args);
}

void VM::NotifyContainerRead(Object *container, const Slot &key) {
  if (container == nullptr || !ContainerTracked(reinterpret_cast<GcHeader *>(container))) {
    return;
  }
  ContainerObservers *obs = nullptr;
  if (container->listData != nullptr) {
    obs = container->listData->observers;
  } else if (container->dictData != nullptr) {
    obs = container->dictData->observers;
  } else if (container->setData != nullptr) {
    obs = container->setData->observers;
  }
  if (obs == nullptr || obs->readFn.Type() != SlotFunction) {
    return;
  }
  // Same reentrancy contract as the write path.
  if (E().notifyingContainers_.count(container) > 0) {
    throw RuntimeError(
      "cannot read this container inside its own observeRead callback; read a different container or wait until "
      "the callback returns",
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  std::vector<Slot> args;
  args.emplace_back(Slot::MakeObject(container));
  args.emplace_back(key);
  ContainerNotifyGuard notifyGuard(E(), container);
  CallSlotFunction(obs->readFn, args);
}

void VM::NotifyContainerElementRead(Object *container, const Slot &key, const Slot &element) {
  // The child is taken from the element before the callback runs: the
  // callback is user code, and the element slot may live in storage that the
  // callback changes. The slot's own reference keeps the child alive.
  Object *child = element.Type() == SlotObject ? static_cast<Object *>(element.GetPtr()) : nullptr;
  NotifyContainerRead(container, key);
  PropagateObserversToChild(container, child);
}

void VM::NotifyContainerLen(Object *container) {
  // A length read depends on the container as a whole: the "#len" key (the
  // container observation rules) lets a dependency tracker express "depends on the size".
  NotifyContainerRead(container, Slot::String(InternString("#len")));
}

void VM::NotifyContainerContentRead(Object *container) {
  if (container == nullptr || !ContainerTracked(reinterpret_cast<GcHeader *>(container))) {
    return;
  }
  // Diagnostic rendering of a container inside its own observeRead callback
  // (building an error message with str(container), the mainstream shape)
  // cannot deliver per-element read events: each one would re-enter the
  // callback and the re-entrancy guard would replace the callback's own
  // exception with the re-entrancy error. Render silently instead - the
  // programmatic re-entrant read contract (the guiding RuntimeError) stays
  // with the subscript/get/len read paths.
  if (E().notifyingContainers_.count(container) > 0) {
    return;
  }
  ContainerGuard containerGuard(*this);
  if (container->listData != nullptr) {
    container->listData->FlushIntElements();
    const size_t len = container->listData->Len();
    for (size_t i = 0; i < len; ++i) {
      NotifyContainerRead(container, Slot::Int(static_cast<ssize_t>(i)));
    }
  } else if (container->dictData != nullptr) {
    for (auto entry = container->dictData->entries.begin(); entry != container->dictData->entries.end(); ++entry) {
      NotifyContainerRead(container, entry.Key());
    }
  } else if (container->setData != nullptr) {
    for (auto member = container->setData->members.begin(); member != container->setData->members.end(); ++member) {
      NotifyContainerRead(container, *member);
    }
  }
}

void VM::AttachContainerObservers(Object *container, bool isWrite, const Slot &fn) {
  // Allocation, registration and the tracked-flag flip run under the
  // container lock (recursive: dispatch callers already hold it).
  ContainerGuard containerGuard(*this);
  ContainerObservers *obs = nullptr;
  if (container->listData != nullptr) {
    if (container->listData->observers == nullptr) {
      container->listData->observers = new ContainerObservers();
    }
    obs = container->listData->observers;
    container->listData->FlushIntElements();
  } else if (container->dictData != nullptr) {
    if (container->dictData->observers == nullptr) {
      container->dictData->observers = new ContainerObservers();
    }
    obs = container->dictData->observers;
  } else if (container->setData != nullptr) {
    if (container->setData->observers == nullptr) {
      container->setData->observers = new ContainerObservers();
    }
    obs = container->setData->observers;
  } else {
    throw TypeError("observeWrite/observeRead require a list, dict or set receiver", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  Slot &dst = isWrite ? obs->writeFn : obs->readFn;
  dst = fn;
  if (fn.Type() == SlotFunction) {
    GcRef(reinterpret_cast<GcHeader *>(container));
    SetContainerTracked(reinterpret_cast<GcHeader *>(container), true);
    GcUnref(reinterpret_cast<GcHeader *>(container));
  }
}

void VM::PropagateObserversToChild(Object *parent, const Slot &value) {
  Object *child = value.Type() == SlotObject ? static_cast<Object *>(value.GetPtr()) : nullptr;
  PropagateObserversToChild(parent, child);
}

void VM::PropagateObserversToChild(Object *parent, Object *child) {
  if (parent == nullptr || child == nullptr || !ContainerTracked(reinterpret_cast<GcHeader *>(parent))) {
    return;
  }
  // Same lock discipline as AttachContainerObservers: the child's observer
  // payload is allocated and registered here.
  ContainerGuard containerGuard(*this);
  ContainerObservers *pobs = nullptr;
  if (parent->listData != nullptr) {
    pobs = parent->listData->observers;
  } else if (parent->dictData != nullptr) {
    pobs = parent->dictData->observers;
  } else if (parent->setData != nullptr) {
    pobs = parent->setData->observers;
  }
  if (pobs == nullptr) {
    return;
  }
  ContainerObservers **cobs = nullptr;
  if (child->listData != nullptr) {
    if (child->listData->observers == nullptr) {
      child->listData->observers = new ContainerObservers();
    }
    cobs = &child->listData->observers;
  } else if (child->dictData != nullptr) {
    if (child->dictData->observers == nullptr) {
      child->dictData->observers = new ContainerObservers();
    }
    cobs = &child->dictData->observers;
  } else if (child->setData != nullptr) {
    if (child->setData->observers == nullptr) {
      child->setData->observers = new ContainerObservers();
    }
    cobs = &child->setData->observers;
  } else {
    return;
  }
  if ((*cobs) == nullptr) {
    (*cobs) = new ContainerObservers();
  }
  if ((*cobs)->writeFn.Type() != SlotFunction && pobs->writeFn.Type() == SlotFunction) {
    (*cobs)->writeFn = pobs->writeFn;
    GcRef(reinterpret_cast<GcHeader *>(child));
    SetContainerTracked(reinterpret_cast<GcHeader *>(child), true);
    GcUnref(reinterpret_cast<GcHeader *>(child));
  }
  if ((*cobs)->readFn.Type() != SlotFunction && pobs->readFn.Type() == SlotFunction) {
    (*cobs)->readFn = pobs->readFn;
    GcRef(reinterpret_cast<GcHeader *>(child));
    SetContainerTracked(reinterpret_cast<GcHeader *>(child), true);
    GcUnref(reinterpret_cast<GcHeader *>(child));
  }
}

Slot VM::CallPropertyAccessor(Object *obj, uint32_t accessorHandle, std::vector<Slot> &&args) {
  Slot funcSlot;
  if ((accessorHandle & kAccessorViaCodeFlag) != 0) {
    // Free-variable-less accessor: resolve the shared per-class-code closure
    // (built on first use with the class's defining module, mirroring the
    // DefineFunc cache shape).
    const size_t codeIdx = accessorHandle & ~kAccessorViaCodeFlag;
    if (codeIdx == 0 || codeIdx >= codes_.size()) {
      throw RuntimeError("property accessor code index is out of range", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    Code &accCode = const_cast<Code &>(codes_[codeIdx]);
    auto *cached = static_cast<CallableExt *>(accCode.cachedPlainMethodClosure.Load());
    if (cached == nullptr) {
      auto *built = new CallableExt();
      built->codeIndex = codeIdx;
      built->module = accCode.definingModulePtr_ != 0 ? reinterpret_cast<Object *>(accCode.definingModulePtr_)
                                                      : E().frame_->moduleObject;
      built->upvalues = nullptr;
      // The first complete build becomes the shared closure; its initial
      // refcount is the cache's ref. A build that lost the publication is
      // released here and the shared one is used instead.
      if (accCode.cachedPlainMethodClosure.Publish(built)) {
        cached = built;
      } else {
        built->release();
        cached = static_cast<CallableExt *>(accCode.cachedPlainMethodClosure.Load());
      }
    }
    // Every handout owns its reference: the local slot's destructor releases
    // it (Slot::Function does not retain; the slot inherits the handout).
    cached->retain();
    funcSlot = Slot::Function(cached);
  } else {
    if (accessorHandle >= obj->flatAttrs.size()) {
      throw RuntimeError("property accessor closure is missing on the instance (class init did not run?)",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    // Borrow the closure: the args vector retains the receiver for the whole
    // nested execution, and CallSlotFunction copies the callable slot.
    funcSlot = obj->flatAttrs[accessorHandle];
    if (funcSlot.Type() != SlotFunction) {
      throw RuntimeError("property accessor slot does not hold a function closure", GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }
  return CallSlotFunction(funcSlot, args);
}

void VM::InstLoadAttr(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < LocalSyms().size());
  uint32_t attrId = SymInternId(offset);
  const std::string &attrName = LocalSyms()[offset];
  LOG_D << "offset: " << offset << ", attrName: " << attrName;

  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for LoadAttr", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }

  const auto &objSlot = CurrentStack().Back();

  // Fast path: .len attribute - handle immediately for all supported types
  if (ALANG_LIKELY(attrId == lenNameId_)) {
    if (objSlot.IsString()) {
      // s.len returns codepoint count.
      // For byte length use s.byteLen.
      Slot lenSlot = Slot::Int(objSlot.GetString() ? static_cast<ssize_t>(objSlot.GetString()->CodepointCount()) : 0);
      CurrentStack().Back() = lenSlot;
      return;
    }
    if (objSlot.IsBytes()) {
      Slot lenSlot = Slot::Int(objSlot.GetBytes() ? static_cast<ssize_t>(objSlot.GetBytes()->ByteLen()) : 0);
      CurrentStack().Back() = lenSlot;
      return;
    }
    if (objSlot.IsObject() && objSlot.GetPtr() != nullptr) {
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      // The container length reads take the container lock: another worker's
      // append/rehash may be mid-realloc on the same object, and an unlocked
      // size() read races the vector end-pointer store (use-after-poison
      // when the storage moves). Strings/bytes are immutable - no guard.
      if (obj->listData != nullptr) {
        ContainerGuard containerGuard(*this);
        if (ContainerTracked(reinterpret_cast<GcHeader *>(obj))) {
          NotifyContainerLen(obj);
        }
        Slot lenSlot = Slot::Int(static_cast<ssize_t>(obj->listData->Len()));
        CurrentStack().Back() = lenSlot;
        return;
      }
      if (obj->dictData != nullptr) {
        ContainerGuard containerGuard(*this);
        if (ContainerTracked(reinterpret_cast<GcHeader *>(obj))) {
          NotifyContainerLen(obj);
        }
        Slot lenSlot = Slot::Int(static_cast<ssize_t>(obj->dictData->entries.Size()));
        CurrentStack().Back() = lenSlot;
        return;
      }
      if (obj->setData != nullptr) {
        ContainerGuard containerGuard(*this);
        if (ContainerTracked(reinterpret_cast<GcHeader *>(obj))) {
          NotifyContainerLen(obj);
        }
        Slot lenSlot = Slot::Int(static_cast<ssize_t>(obj->setData->members.Size()));
        CurrentStack().Back() = lenSlot;
        return;
      }
    }
  }
  if (ALANG_LIKELY(attrId == byteLenNameId_)) {
    if (objSlot.IsBytes()) {
      Slot lenSlot = Slot::Int(objSlot.GetBytes() ? static_cast<ssize_t>(objSlot.GetBytes()->ByteLen()) : 0);
      CurrentStack().Back() = lenSlot;
      return;
    }
    if (objSlot.IsString()) {
      // s.byteLen returns the raw byte length of the UTF-8 encoding.
      Slot lenSlot = Slot::Int(objSlot.GetString() ? static_cast<ssize_t>(objSlot.GetString()->ByteLen()) : 0);
      CurrentStack().Back() = lenSlot;
      return;
    }
  }
  if (objSlot.IsTypeType()) {
    if (attrId == nameAttrId_) {
      Slot nameSlot = Slot::String(objSlot.GetString());
      CurrentStack().Back() = std::move(nameSlot);
      return;
    }
    throw AttributeError("type descriptor has no attribute '" + attrName + "'", GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (objSlot.IsException()) {
    auto *ex = static_cast<ExceptionInfo *>(objSlot.GetPtr());
    if (ex == nullptr) {
      throw RuntimeError("invalid exception info", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    Slot result;
    if (attrId == messageAttrId_) {
      result = Slot::InternedString(stringPool_.Intern(ex->message));
    } else if (attrId == filenameAttrId_) {
      result = Slot::InternedString(stringPool_.Intern(ex->filename));
    } else if (attrId == linenoAttrId_) {
      result = Slot::Int(ex->lineno);
    } else if (attrId == colStartAttrId_) {
      result = Slot::Int(ex->colStart);
    } else if (attrId == colLenAttrId_) {
      result = Slot::Int(ex->colLen);
    } else if (attrId == ClassNameAttrId()) {
      std::string cn = ex->className.empty() ? std::string("exception") : ex->className;
      result = Slot::InternedString(stringPool_.Intern(cn));
    } else if (attrId == StackAttrId()) {
      // e.stack: the captured ALang call chain as a list of per-frame dicts.
      result = ExceptionStackToSlots(ex->stack);
    } else {
      // Extension attributes set by typed throws (.path, .errno, .position, ...)
      auto it = ex->extAttrs.find(attrName);
      if (it != ex->extAttrs.end()) {
        const ExceptionAttrValue &v = it->second;
        switch (v.kind) {
          case ExceptionAttrValue::INT: {
            result = Slot::Int(v.intVal);
            break;
          }
          case ExceptionAttrValue::FLOAT: {
            result = Slot::Float(v.floatVal);
            break;
          }
          case ExceptionAttrValue::STR: {
            result = Slot::InternedString(stringPool_.Intern(v.strVal));
            break;
          }
        }
      } else {
        throw AttributeError("exception info has no attribute '" + attrName + "'", GetCurrentFileName(),
                             GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
    }
    CurrentStack().Back() = std::move(result);
    return;
  }
  if (objSlot.IsString() && attrId == lenNameId_) {
    // s.len returns codepoint count.
    Slot lenSlot = Slot::Int(objSlot.GetString() ? static_cast<ssize_t>(objSlot.GetString()->CodepointCount()) : 0);
    CurrentStack().Back() = lenSlot;
    return;
  }
  if (objSlot.IsClass()) {
    const Code &classCode = codes_[objSlot.GetCallable()->codeIndex];
    auto symIter = std::find(classCode.symbols.cbegin(), classCode.symbols.cend(), attrName);
    if (symIter != classCode.symbols.cend()) {
      auto attrIndex = static_cast<ssize_t>(std::distance(classCode.symbols.cbegin(), symIter));
      const auto &insts = classCode.insts;
      for (size_t i = 1; i < insts.size(); ++i) {
        if (insts[i].inst == Inst_StoreLocal && insts[i].offset == attrIndex && insts[i - 1].inst == Inst_LoadConst) {
          CurrentStack().Back() = ConvertConstType(classCode.constants[insts[i - 1].offset]);
          return;
        }
      }
    }
    throw AttributeError("class has no attribute '" + attrName + "'", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
  }
  if (objSlot.Tag() == Slot::kTagCoro) {
    HeapFrame *coroHf = static_cast<HeapFrame *>(objSlot.GetPtr());
    if (coroHf == nullptr) {
      throw RuntimeError("invalid coroutine handle", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    if (attrId == resultAttrId_) {
      Slot result;
      if (coroHf->state != CORO_DONE) {
        result = RunCoroUntilDone(coroHf);
      } else {
        // Acquire-side fence: order the worker's result writes before the
        // read (see MnIsDone).
        while (!MnIsDone(coroHf)) {
          std::this_thread::yield();
        }
        // Parallel runtime: the observer resumes mid-slice with no other
        // sync point - refresh its module-root vars from the namespace
        // attrs (workers may have stored globals while this coroutine ran).
        if (mnParallel_ && E().currentCoro_ != nullptr) {
          SyncModuleRootFromAttrs(E().currentCoro_, "attr-result", true);
        }
        if (coroHf->faulted) {
          // Idempotent rethrow: every observation of a faulted coroutine
          // throws the same catchable RuntimeError, never the raw value.
          ThrowCoroFault(coroHf);
        } else {
          result = coroHf->result;
        }
      }
      CurrentStack().Back() = std::move(result);
      return;
    }
    if (attrId == doneAttrId_) {
      Slot doneSlot;
      doneSlot = Slot::Bool((coroHf->state == CORO_DONE));
      CurrentStack().Back() = doneSlot;
      return;
    }
    if (attrId == stateAttrId_) {
      const char *stateStr = "";
      switch (coroHf->state) {
        case CORO_READY:
          stateStr = "ready";
          break;
        case CORO_RUNNING:
          stateStr = "running";
          break;
        case CORO_SUSPENDED:
          stateStr = "suspended";
          break;
        case CORO_WAITING:
          stateStr = "waiting";
          break;
        case CORO_DONE:
          stateStr = "done";
          break;
        default:
          stateStr = "unknown";
          break;
      }
      if (CoroTraceEnabled()) {
        std::fprintf(stderr, "[COROTRACE] state-read hf=%p id=%llu -> %s (reader=%p)\n", (void *)coroHf,
                     (unsigned long long)coroHf->logCoroId, stateStr, (void *)E().currentCoro_);
      }
      Slot stateSlot = Slot::InternedString(stringPool_.Intern(stateStr));
      CurrentStack().Back() = stateSlot;
      return;
    }
    throw AttributeError("coroutine has no attribute '" + attrName + "'", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
  }

  if (!objSlot.IsObject()) {
    // Diagnostic context for the flaky handle-slot report (the interleaved
    // .state read that arrived as a str): name the attribute, the receiver's
    // slot tag and the observing frame so a suite stress round that hits the
    // shape can be attributed without a standalone repro.
    std::fprintf(stderr, "[LOADATTR-DIAG] non-object receiver: attr=%s slot=%s reader=%s pc=%lld\n", attrName.c_str(),
                 GetSlotTypeStr(objSlot), E().frame_ != nullptr ? CodeNameForDump(E().frame_->code) : "none",
                 static_cast<long long>(E().frame_ != nullptr ? E().frame_->pc : -1));
    throw TypeError("expected object slot for LoadAttr, got: " + std::string(GetSlotTypeStr(objSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (objSlot.GetPtr() != nullptr) {
    Object *attrObj = static_cast<Object *>(objSlot.GetPtr());
    if (attrObj->chanData != nullptr) {
      // Channel attributes: ch.len / ch.closed (read-only views). Under the
      // channel mutex: parallel workers mutate buffer/closed under it
      // (serialization contract); an unlocked read races torn
      // deque updates.
      if (attrId == nameIntern_.Intern("len")) {
        size_t len = 0;
        {
          std::lock_guard<std::mutex> lock(attrObj->chanData->mu);
          len = attrObj->chanData->buffer.size() + attrObj->chanData->orphanQueue.size();
        }
        CurrentStack().Back() = Slot::Int(static_cast<int64_t>(len));
        return;
      }
      if (attrId == nameIntern_.Intern("closed")) {
        bool closed = false;
        {
          std::lock_guard<std::mutex> lock(attrObj->chanData->mu);
          closed = attrObj->chanData->closed;
        }
        CurrentStack().Back() = Slot::Bool(closed);
        return;
      }
      throw AttributeError("channel has no attribute '" + attrName + "'", GetCurrentFileName(), GetCurrentLineno(),
                           GetCurrentColStart(), GetCurrentColLen());
    }
  }

  if (objSlot.GetPtr() == nullptr) {
    throw RuntimeError("null object in LoadAttr", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }

  Object *obj = static_cast<Object *>(objSlot.GetPtr());

  // `weak` attribute: reads unwrap the stored holder back to its target
  // (void once the target is gone). Only declared-weak attrs ever hold a
  // holder, so non-weak loads take zero extra work beyond the flag check.
  const bool isWeakAttr = WeakAttrOn(obj, attrId);

  // Private access check: _-prefix members blocked from outside
  // Inline private access check: skip function call for public members
  if (!attrName.empty() && attrName[0] == '_') {
    CheckPrivateAccess(obj, attrName);
  }

  // Property accessor dispatch (checked before every storage path: the
  // backing slot must stay reachable only through the getter, so the flat
  // fast path / inline cache / symbol scan below must never see an accessor
  // name -- the compiler keeps accessor names off the flat map for all
  // scopes except the accessor's own body).
  {
    uint32_t getSlotFlat = 0;
    uint32_t setSlotFlat = 0;
    const int accFlags = PropertyAccessorLookup(obj, attrId, getSlotFlat, setSlotFlat);
    if ((accFlags & 1) != 0) {
      std::vector<Slot> args;
      args.emplace_back(objSlot);
      Slot result = CallPropertyAccessor(obj, getSlotFlat, std::move(args));
      CurrentStack().Back() = std::move(result);
      return;
    }
    if ((accFlags & 2) != 0) {
      throw AttributeError("property '" + attrName + "' is write-only: it declares a setter but no getter",
                           GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }

  // Handle list.len specially (list elements stored in listData)
  if (attrId == lenNameId_ && obj->listData != nullptr) {
    ContainerGuard containerGuard(*this);
    if (ContainerTracked(reinterpret_cast<GcHeader *>(obj))) {
      NotifyContainerLen(obj);
    }
    Slot lenSlot = Slot::Int(static_cast<ssize_t>(obj->listData->Len()));
    CurrentStack().Back() = lenSlot;
    LOG_D << "Loaded list len: " << lenSlot.GetInt();
    return;
  }

  // Handle dict.len specially (dict entries stored in dictData)
  if (attrId == lenNameId_ && obj->dictData != nullptr) {
    ContainerGuard containerGuard(*this);
    if (ContainerTracked(reinterpret_cast<GcHeader *>(obj))) {
      NotifyContainerLen(obj);
    }
    Slot lenSlot = Slot::Int(static_cast<ssize_t>(obj->dictData->entries.Size()));
    CurrentStack().Back() = lenSlot;
    LOG_D << "Loaded dict len: " << lenSlot.GetInt();
    return;
  }

  // Handle set.len specially (set members stored in setData)
  if (attrId == lenNameId_ && obj->setData != nullptr) {
    ContainerGuard containerGuard(*this);
    if (ContainerTracked(reinterpret_cast<GcHeader *>(obj))) {
      NotifyContainerLen(obj);
    }
    Slot lenSlot = Slot::Int(static_cast<ssize_t>(obj->setData->members.Size()));
    CurrentStack().Back() = lenSlot;
    LOG_D << "Loaded set len: " << lenSlot.GetInt();
    return;
  }

  // Flat attr array fast path (compile-time-known index, works across objects)
  // The recorded index is only trusted when the receiver's layout still
  // names the same attr at that slot: a receiver class compiled against a
  // different layout of this class would otherwise read a same-numbered
  // slot of a different attr (stale-cache layouts, divergent inheritance).
  if (!obj->flatAttrs.empty()) {
    auto *flatVal = codes_[E().frame_->code].symIdxToFlatAttrIndex.Find(static_cast<uint32_t>(offset));
    if (flatVal != nullptr) {
      size_t flatIdx = *flatVal;
      if (flatIdx < obj->flatAttrs.size() && obj->classCodeIndex < codes_.size() &&
          flatIdx < codes_[obj->classCodeIndex].symInternIds.size() &&
          codes_[obj->classCodeIndex].symInternIds[flatIdx] == attrId) {
        // A deleted (delattr) declared slot holds no value, and a void slot
        // of a non-attribute symbol is an inherited nested-class placeholder:
        // both fall through to the name-based resolution below (not-found
        // diagnostics, base-class member reveal). void of a real attribute is
        // a value and returns from here.
        const Slot &flatSlot = obj->flatAttrs[flatIdx];
        if (flatSlot.Type() != SlotInvalid && (flatSlot.Type() != SlotVoid || VoidFlatSlotIsAttrValue(obj, flatIdx))) {
          Slot attrCopy = flatSlot;  // own before the stack assign frees the receiver
          if (isWeakAttr) {
            attrCopy = WeakAttrUnwrap(std::move(attrCopy));
          }
          CurrentStack().Back() = std::move(attrCopy);
          return;
        }
      }
    }
  }

  // Runtime inline cache: check if we've cached a flat index for this attr+class pair.
  // The cache is shared per-Code across parallel workers; copy the packed value
  // out under the guard because another worker may rehash the map on unlock.
  if (!obj->flatAttrs.empty()) {
    uint64_t packedIc = 0;
    bool icHit = false;
    {
      ContainerGuard containerGuard(*this);
      auto *cached = codes_[E().frame_->code].attrIcCache.Find(static_cast<uint32_t>(offset));
      if (cached != nullptr) {
        packedIc = *cached;
        icHit = true;
      }
    }
    if (icHit) {
      uint32_t classGuard = static_cast<uint32_t>(packedIc >> 32);
      size_t flatIdx = static_cast<size_t>(packedIc & 0xFFFFFFFF);
      // Same discipline as the compile-time fast path above: a deleted slot
      // holds no value, and a void slot of a non-attribute symbol is an
      // inherited nested-class placeholder - both fall through to the
      // name-based paths instead of handing the raw slot to the program.
      if (obj->classCodeIndex == classGuard && flatIdx < obj->flatAttrs.size()) {
        const Slot &flatSlot = obj->flatAttrs[flatIdx];
        if (flatSlot.Type() != SlotInvalid && (flatSlot.Type() != SlotVoid || VoidFlatSlotIsAttrValue(obj, flatIdx))) {
          Slot attrCopy = flatSlot;  // own before the stack assign frees the receiver
          if (isWeakAttr) {
            attrCopy = WeakAttrUnwrap(std::move(attrCopy));
          }
          CurrentStack().Back() = std::move(attrCopy);
          return;
        }
      }
    }
  }

  // attrId already computed at function entry
  // Search flatAttrs by scanning class symInternIds (always current, O(N) on IC miss).
  // This is faster than LazyPopulateAttrs (N hash inserts) and avoids stale attrs
  // when a prior StoreAttr IC wrote to flatAttrs without updating the attrs hash.
  if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() && !obj->flatAttrs.empty()) {
    auto &classCode = codes_[obj->classCodeIndex];
    for (size_t fi = 0; fi < classCode.symInternIds.size() && fi < obj->flatAttrs.size(); ++fi) {
      if (classCode.symInternIds[fi] == attrId) {
        Slot &flatVal = obj->flatAttrs[fi];
        // Declared attribute: the flat slot is the authoritative value and
        // void is a real value (an `attr = void` store must read back as
        // void). The attrs hash only mirrors declared names as of the last
        // populate, so falling through to it on void would surface a value
        // captured before the void store. Warm the inline cache so later
        // reads take the direct flat path instead of this scan. A void slot
        // whose symbol is not a class attribute is an inherited nested-class
        // placeholder - the hash/hierarchy machinery below reveals the base
        // nested class for it.
        if (flatVal.Type() == SlotVoid) {
          if (!VoidFlatSlotIsAttrValue(obj, fi)) {
            break;
          }
          uint64_t packed = (static_cast<uint64_t>(obj->classCodeIndex) << 32) | fi;
          {
            ContainerGuard containerGuard(*this);
            codes_[E().frame_->code].attrIcCache.Insert(static_cast<uint32_t>(offset), packed);
          }
          Slot attrCopy = flatVal;  // own before the stack assign frees the receiver
          if (isWeakAttr) {
            attrCopy = WeakAttrUnwrap(std::move(attrCopy));
          }
          CurrentStack().Back() = std::move(attrCopy);
          LOG_D << "Loaded void attr (flat): " << attrName;
          return;
        }
        if (flatVal.Type() != SlotInvalid) {
          uint64_t packed = (static_cast<uint64_t>(obj->classCodeIndex) << 32) | fi;
          {
            ContainerGuard containerGuard(*this);
            codes_[E().frame_->code].attrIcCache.Insert(static_cast<uint32_t>(offset), packed);
          }
          Slot attrCopy = flatVal;  // own before the stack assign frees the receiver
          if (isWeakAttr) {
            attrCopy = WeakAttrUnwrap(std::move(attrCopy));
          }
          CurrentStack().Back() = std::move(attrCopy);
          LOG_D << "Loaded attr (flat): " << attrName << " = " << ToString(flatVal);
          return;
        }
        break;
      }
    }
  }
  // Fall back to attrs hash map (for void attrs and dynamic attrs not in flatAttrs).
  // Guarded: another worker's Insert on the same shared object can Rehash and
  // deallocate the bucket buffer between our Find and the *attrSlot read (the
  // use-after-poison family). The recursive container mutex also covers
  // LazyPopulateAttrs' own Inserts (nested lock is fine).
  ContainerGuard attrsGuard(*this);
  auto *attrSlot = obj->attrs.Find(attrId);
  if (attrSlot == nullptr && !obj->flatAttrs.empty() && obj->classCodeIndex > 0 &&
      obj->classCodeIndex < codes_.size()) {
    LazyPopulateAttrs(obj, codes_[obj->classCodeIndex]);
    attrSlot = obj->attrs.Find(attrId);
  }
  if (attrSlot != nullptr && attrSlot->Type() != SlotInvalid) {
    if (attrSlot->Type() != SlotVoid) {
      Slot attrCopy = *attrSlot;  // own before the stack assign frees the receiver
      if (isWeakAttr) {
        attrCopy = WeakAttrUnwrap(std::move(attrCopy));
      }
      CurrentStack().Back() = std::move(attrCopy);
      LOG_D << "Loaded attr: " << attrName << " = " << ToString(attrCopy);
      return;
    }
  }

  // Attribute not found or void - search class hierarchy (inherited nested classes)
  std::set<size_t> visited;
  std::vector<size_t> toSearch;
  toSearch.push_back(obj->classCodeIndex);
  while (!toSearch.empty()) {
    size_t searchCodeIdx = toSearch.back();
    toSearch.pop_back();
    if (visited.count(searchCodeIdx) > 0) {
      continue;
    }
    visited.insert(searchCodeIdx);
    const Code &searchCode = codes_[searchCodeIdx];
    // Search this class's symbols for the attribute
    auto symIter = std::find(searchCode.symbols.cbegin(), searchCode.symbols.cend(), attrName);
    if (symIter != searchCode.symbols.cend()) {
      // Found in a base class's symbols - look for it as a class slot (nested class)
      // or as a constant default value
      auto symIndex = static_cast<ssize_t>(std::distance(searchCode.symbols.cbegin(), symIter));
      // Check the init instructions: if DefineClass + StoreLocal for this symbol, it's a nested class
      for (size_t i = 1; i < searchCode.insts.size(); ++i) {
        if (searchCode.insts[i].inst == Inst_StoreLocal && searchCode.insts[i].offset == symIndex) {
          if (searchCode.insts[i - 1].inst == Inst_DefineClass) {
            // Nested class - create a class slot from the DefineClass offset
            size_t nestedCodeIdx = static_cast<size_t>(searchCode.insts[i - 1].offset);
            Slot classSlot;
            classSlot = Slot::Class(new CallableExt());
            classSlot.GetCallable()->codeIndex = nestedCodeIdx;
            classSlot.GetCallable()->module = E().frame_->moduleObject;
            CurrentStack().Back() = classSlot;
            return;
          }
        }
      }
    }
    // Add base classes to search (using cached code indexes if available).
    // baseClassCodeIndexes is lazily populated per-Code and read here; workers
    // share the Code, so populate and read must not interleave with push_back.
    {
      ContainerGuard containerGuard(*this);
      if (searchCode.baseClassCodeIndexes.empty()) {
        // First access - lazily populate from baseClassNames
        for (const auto &baseName : searchCode.baseClassNames) {
          auto globalVarIter = GlobalVars().begin();
          for (size_t gi = 0; gi < GlobalSyms().size() && globalVarIter != GlobalVars().end(); ++gi, ++globalVarIter) {
            if (GlobalSyms()[gi] == baseName && globalVarIter->IsClass()) {
              const_cast<Code &>(searchCode).baseClassCodeIndexes.push_back(globalVarIter->GetCallable()->codeIndex);
              break;
            }
          }
        }
      }
      for (size_t baseIdx : searchCode.baseClassCodeIndexes) {
        toSearch.push_back(baseIdx);
      }
    }
  }

  // Inherited method accessed as a value (e.g. `m = c.F`): cross-module
  // inherited methods have no slot in the instance attrs (no clone), so
  // resolve through the (link-extended) method table and hand out a closure
  // bound to the method's defining class module - the same surface hasattr
  // and getattr answer from. Slow path only: the fast path returns earlier
  // whenever the attr slot holds a real value.
  {
    uint32_t methodId2 = InternName(attrName);
    Slot methodValue;
    bool isMethod = false;
    {
      ContainerGuard containerGuard(*this);
      isMethod = FindClassMethodValue(obj, methodId2, methodValue);
    }
    if (isMethod) {
      CurrentStack().Back() = std::move(methodValue);
      LOG_D << "Loaded inherited method as value: " << attrName;
      return;
    }
  }

  // If attr was explicitly stored as void (e.g. `cache = void` default), return void
  if (attrSlot != nullptr && attrSlot->Type() == SlotVoid) {
    Slot voidCopy = *attrSlot;  // own before the stack assign frees the receiver
    CurrentStack().Back() = std::move(voidCopy);
    LOG_D << "Loaded void attr: " << attrName;
    return;
  }

  // Dict convenience: d.key sugar for d["key"] (SPEC JSON examples such as
  // restored.name / data.a rely on attribute-style access on parsed dicts).
  if (obj->dictData != nullptr) {
    Slot keySlot = Slot::InternedString(stringPool_.Intern(attrName));
    Slot *found = obj->dictData->entries.Find(keySlot);
    if (found != nullptr) {
      // Root the receiver while the read event runs: the sugar read pops no
      // operand slot (Back() is replaced in place), but the callback must
      // not observe a container the caller may drop mid-callback.
      Slot foundCopy = *found;  // own before the stack assign frees the receiver
      Slot containerRef = Slot::MakeObject(obj);
      CurrentStack().Back() = std::move(foundCopy);
      NotifyContainerElementRead(containerRef.GetObject(), keySlot, CurrentStack().Back());
      return;
    }
  }

  throw AttributeError(
    al::AppendSuggestion("class '" + codes_[obj->classCodeIndex].name + "' has no attribute '" + attrName + "'",
                         SuggestAttrName(obj, attrName)),
    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
}

// Store attribute to object (obj.attr = val)
// Stack order: [value, object] with object on top
void VM::InstStoreAttr(ssize_t offset) {
  // Symbol pool bounds check removed - compiler guarantees valid offset
  const std::string &attrName = LocalSyms()[offset];
  LOG_D << "offset: " << offset << ", attrName: " << attrName;

  if (CurrentStack().Size() < 2) {
    throw RuntimeError("need value and object for StoreAttr. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Object is on top (loaded after value), value is below
  const auto &objSlot = CurrentStack().Back();
  const auto &valueSlot = *(CurrentStack().rbegin() + 1);

  if (!objSlot.IsObject()) {
    throw TypeError("expected object slot for StoreAttr, got: " + std::string(GetSlotTypeStr(objSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (objSlot.GetPtr() == nullptr) {
    throw RuntimeError("null object in StoreAttr", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }

  Object *obj = static_cast<Object *>(objSlot.GetPtr());
  uint32_t attrId = SymInternId(offset);

  // Inline private access check: skip function call for public members
  if (!attrName.empty() && attrName[0] == '_') {
    CheckPrivateAccess(obj, attrName);
  }

  // Property accessor dispatch (before every storage path, same reasoning
  // as the load side; the receiver slot keeps the object alive for the
  // nested execution and the value rides as args[1]).
  {
    uint32_t getSlotFlat = 0;
    uint32_t setSlotFlat = 0;
    const int accFlags = PropertyAccessorLookup(obj, attrId, getSlotFlat, setSlotFlat);
    if ((accFlags & 2) != 0) {
      std::vector<Slot> args;
      args.emplace_back(objSlot);
      args.emplace_back(valueSlot);
      CallPropertyAccessor(obj, setSlotFlat, std::move(args));
      // Setter result is discarded; the stack keeps [value, object] for the
      // caller's pop discipline.
      return;
    }
    if ((accFlags & 1) != 0) {
      throw AttributeError("property '" + attrName +
                             "' is read-only: it declares a getter but no setter (assignment rejected, no dynamic "
                             "attribute is created)",
                           GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }

  // If the attribute has a compile-time-known flat index, store to flatAttrs only.
  // flatAttrs is the canonical store for class attributes (verified in InstLoadAttr).
  // ins-check (AL_GC_STATS token, no-op unless set): one probe for every
  // store shape below (flatAttrs / IC / dict entries / attrs) - the host is
  // this object in all of them. A `weak` store forms no strong edge, so the
  // insertion probe does not apply to it.
  const bool isWeakAttr = WeakAttrOn(obj, attrId);
  Slot weakWrap;
  const Slot *storeVal = &valueSlot;
  if (isWeakAttr) {
    weakWrap = WeakAttrWrap(valueSlot);
    storeVal = &weakWrap;
  } else {
    CycleInsertionCheck(reinterpret_cast<GcHeader *>(obj), valueSlot);
  }
  bool stored = false;
  if (!obj->flatAttrs.empty()) {
    auto *flatVal = codes_[E().frame_->code].symIdxToFlatAttrIndex.Find(static_cast<uint32_t>(offset));
    if (flatVal != nullptr) {
      size_t flatIdx = *flatVal;
      // Same-name guard as the generic load's flat fast path: the recorded
      // index only applies when the receiver's layout still names this attr
      // at that slot (stale-cache layouts, divergent inheritance).
      if (flatIdx < obj->flatAttrs.size() && obj->classCodeIndex < codes_.size() &&
          flatIdx < codes_[obj->classCodeIndex].symInternIds.size() &&
          codes_[obj->classCodeIndex].symInternIds[flatIdx] == attrId) {
        obj->flatAttrs[flatIdx] = *storeVal;
        obj->NoteAttrValue(*storeVal);
        stored = true;
      }
    }
  }

  // Runtime inline cache: check if we've cached a flat index for this attr+class pair.
  // Shared per-Code across parallel workers; copy out under the guard.
  if (!stored && !obj->flatAttrs.empty()) {
    uint64_t packedIc = 0;
    bool icHit = false;
    {
      ContainerGuard containerGuard(*this);
      auto *cached = codes_[E().frame_->code].attrIcCache.Find(static_cast<uint32_t>(offset));
      if (cached != nullptr) {
        packedIc = *cached;
        icHit = true;
      }
    }
    if (icHit) {
      uint32_t classGuard = static_cast<uint32_t>(packedIc >> 32);
      size_t flatIdx = static_cast<size_t>(packedIc & 0xFFFFFFFF);
      if (obj->classCodeIndex == classGuard && flatIdx < obj->flatAttrs.size()) {
        obj->flatAttrs[flatIdx] = *storeVal;
        obj->NoteAttrValue(*storeVal);
        stored = true;
      }
    }
  }

  if (!stored) {
    // Dict instances: attribute reads go through the dict entries, so a
    // dotted store must write through as well (d.k = v is the sugar for
    // d["k"] = v) - storing into the object's attr bucket silently lost
    // the write (the read never saw it).
    if (obj->dictData != nullptr) {
      ContainerGuard containerGuard(*this);
      Slot keySlot = Slot::String(stringPool_.StoreUnique(GcStrData(attrName)));
      Slot *oldEntry =
        ContainerTracked(reinterpret_cast<GcHeader *>(obj)) ? obj->dictData->entries.Find(keySlot) : nullptr;
      Slot oldValue = oldEntry != nullptr ? *oldEntry : Slot::Void();
      obj->dictData->entries[keySlot] = *storeVal;
      NotifyContainerWrite(obj, oldEntry != nullptr ? "set" : "add", keySlot, *storeVal, oldValue);
      obj->NoteAttrValue(*storeVal);
      CurrentStack().PopBack();  // pop object
      CurrentStack().PopBack();  // pop value
      LOG_D << "Stored dict attr: " << attrName << " = " << ToString(*storeVal);
      return;
    }
    {
      ContainerGuard containerGuard(*this);
      obj->attrs.Insert(attrId, *storeVal);
    }
    obj->NoteAttrValue(*storeVal);
    // Try to populate runtime IC for future accesses.
    // When populating IC from a store, also update flatAttrs to stay in sync
    // (the IC redirects reads to flatAttrs, so they must be current).
    if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size()) {
      auto &classCode = codes_[obj->classCodeIndex];
      for (size_t fi = 0; fi < classCode.symInternIds.size(); ++fi) {
        if (classCode.symInternIds[fi] == attrId) {
          if (fi < obj->flatAttrs.size()) {
            obj->flatAttrs[fi] = *storeVal;
          }
          uint64_t packed = (static_cast<uint64_t>(obj->classCodeIndex) << 32) | fi;
          {
            ContainerGuard containerGuard(*this);
            codes_[E().frame_->code].attrIcCache.Insert(static_cast<uint32_t>(offset), packed);
          }
          break;
        }
      }
    }
  }

  // Pop both value and object
  CurrentStack().PopBack();  // pop object
  CurrentStack().PopBack();  // pop value
  LOG_D << "Stored attr: " << attrName << " = " << ToString(*storeVal);
}

// Load attribute from object using flat index directly (compile-time-known)
// Stack: [object] -> [value]
// Returns kInvalidAttrFlatIdx when the receiver's class layout has no slot
// for the attribute the site was compiled against (the name-based remap
// found nothing) - callers must fall back to the name-keyed generic
// handlers instead of writing a same-numbered slot of a different attr.
size_t VM::RemapAttrFlatIdx(size_t flatIdx, const Object *obj, size_t methodCodeIndex) {
  if (methodCodeIndex >= codes_.size()) {
    return flatIdx;
  }
  const size_t parentCCI = codes_[methodCodeIndex].parentClassCodeIndex;
  const size_t objCCI = obj->classCodeIndex;
  // Common cases: free function (no parent class) or method on its own class.
  if (parentCCI == 0 || parentCCI == objCCI) {
    return flatIdx;
  }
  if (parentCCI >= codes_.size() || objCCI >= codes_.size()) {
    return flatIdx;
  }
  const auto &parentCode = codes_[parentCCI];
  const auto &childCode = codes_[objCCI];
  // Fast path: the attribute name matches at the same flat index (single
  // inheritance appends attrs, so parent and child layouts agree here).
  if (flatIdx < parentCode.symInternIds.size() && flatIdx < childCode.symInternIds.size() &&
      parentCode.symInternIds[flatIdx] == childCode.symInternIds[flatIdx]) {
    return flatIdx;
  }
  // Layout differs (e.g. multiple inheritance): remap by name, cached per
  // (method, object class, flatIdx) so repeated accesses avoid the string hash.
  // The cache is shared per-Code across parallel workers; guard both accesses.
  const uint64_t key = (static_cast<uint64_t>(objCCI) << 32) | static_cast<uint64_t>(flatIdx);
  {
    ContainerGuard containerGuard(*this);
    size_t *cached = codes_[methodCodeIndex].attrRemapCache.Find(key);
    if (cached != nullptr) {
      return *cached;
    }
  }
  if (flatIdx < parentCode.symbols.size()) {
    const auto it = childCode.attrNameToFlatIndex.find(parentCode.symbols[flatIdx]);
    if (it != childCode.attrNameToFlatIndex.end()) {
      ContainerGuard containerGuard(*this);
      codes_[methodCodeIndex].attrRemapCache.Insert(key, it->second);
      return it->second;
    }
  }
  return kInvalidAttrFlatIdx;
}

// Load attribute from object using flat index directly (compile-time-known)
// Stack: [object] -> [value]
void VM::InstLoadAttrImm(ssize_t offset) {
  size_t siteFlatIdx = static_cast<size_t>(offset);
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for LoadAttrImm", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot &objSlot = CurrentStack().Back();
  if (!objSlot.IsObject() || objSlot.GetPtr() == nullptr) {
    // Duck-typed receivers (dict sugar, strings, classes, exceptions) reach
    // fused sites the same way the defining class's instances do; the
    // generic handler owns their access forms and diagnostics.
    LoadAttrThroughSymIdx(siteFlatIdx);
    return;
  }
  Object *obj = static_cast<Object *>(objSlot.GetPtr());
  // When method is inherited, flatIdx refers to parent's symbol pool;
  // remap to child's flat index if layouts differ (e.g. multiple inheritance).
  size_t flatIdx = RemapAttrFlatIdx(siteFlatIdx, obj, E().frame_->code);
  // A deleted (delattr) declared slot holds no value, and a void slot of a
  // non-attribute symbol is an inherited nested-class placeholder: fall back
  // to the generic handler, whose not-found diagnostics and base-class
  // member reveal own the read. void of a real attribute is a value and
  // returns from here.
  if (flatIdx < obj->flatAttrs.size()) {
    const Slot &flatSlot = obj->flatAttrs[flatIdx];
    if (flatSlot.Type() != SlotInvalid && (flatSlot.Type() != SlotVoid || VoidFlatSlotIsAttrValue(obj, flatIdx))) {
      Slot loaded = flatSlot;
      if (WeakAttrFlatOn(obj, flatIdx)) {
        loaded = WeakAttrUnwrap(std::move(loaded));
      }
      CurrentStack().PopBack();
      CurrentStack().EmplaceBack(std::move(loaded));
      return;
    }
  }
  // Out of the receiver's layout (receiver class missing the attr the site
  // was compiled for), or the declared slot was deleted or is a placeholder:
  // resolve through the generic handler, which scans the receiver's class by
  // attr name, falls back to the dynamic attrs bucket and raises
  // AttributeError with the class name when nothing matches.
  LoadAttrThroughSymIdx(siteFlatIdx);
}

bool VM::RecoverAttrSymIdx(size_t flatIdx, ssize_t &symIdxOut) {
  auto &methodCode = codes_[E().frame_->code];
  // The site's flat index names a slot in the method's parent-class layout:
  // AttrImmFusionPass recorded attrNameToFlatIndex[name] there, and that
  // layout is rebuilt for cache-loaded codes (unlike the compile-time site
  // map, which is memory-only). The attr name at that slot recovers the
  // symbol-pool index the generic handlers key on.
  const size_t parentCCI = methodCode.parentClassCodeIndex;
  if (parentCCI == 0 || parentCCI >= codes_.size() || flatIdx >= codes_[parentCCI].symbols.size()) {
    return false;
  }
  const std::string &attrName = codes_[parentCCI].symbols[flatIdx];
  if (attrName.empty()) {
    return false;
  }
  for (size_t si = 0; si < methodCode.symbols.size(); ++si) {
    if (methodCode.symbols[si] == attrName) {
      symIdxOut = static_cast<ssize_t>(si);
      return true;
    }
  }
  return false;
}

void VM::LoadAttrThroughSymIdx(size_t flatIdx) {
  ssize_t symIdx = -1;
  if (!RecoverAttrSymIdx(flatIdx, symIdx)) {
    throw RuntimeError("flat attribute index out of range", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  InstLoadAttr(symIdx);
}

// Store attribute to object using flat index directly (compile-time-known)
// Stack: [value, object] -> []
void VM::InstStoreAttrImm(ssize_t offset) {
  size_t siteFlatIdx = static_cast<size_t>(offset);
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("need value and object for StoreAttrImm. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &objSlot = CurrentStack().Back();
  const auto &valueSlot = *(CurrentStack().rbegin() + 1);
  if (!objSlot.IsObject() || objSlot.GetPtr() == nullptr) {
    // The generic handler owns non-object receivers (dict-sugar stores) and
    // its TypeError / null-object diagnostics.
    StoreAttrThroughSymIdx(siteFlatIdx);
    return;
  }
  Object *obj = static_cast<Object *>(objSlot.GetPtr());
  // Remap flat index for inherited methods (see RemapAttrFlatIdx)
  size_t flatIdx = RemapAttrFlatIdx(siteFlatIdx, obj, E().frame_->code);
  if (flatIdx < obj->flatAttrs.size()) {
    // Same GC discipline as the generic store: declared-weak attrs wrap the
    // value into a holder (no strong edge, no insertion probe); every other
    // store runs the cycle insertion probe before the slot takes the
    // reference, and every store notes GC-capable values so the cycle
    // collector keeps the instance a reclamation candidate.
    if (WeakAttrFlatOn(obj, flatIdx)) {
      Slot weakWrap = WeakAttrWrap(valueSlot);
      obj->flatAttrs[flatIdx] = weakWrap;
      obj->NoteAttrValue(weakWrap);
    } else {
      CycleInsertionCheck(reinterpret_cast<GcHeader *>(obj), valueSlot);
      obj->flatAttrs[flatIdx] = valueSlot;
      obj->NoteAttrValue(valueSlot);
    }
  } else {
    // Out of the receiver's layout: the generic store resolves the attr by
    // name (flat scan, inline cache, dynamic attrs bucket), so a receiver
    // class the site was not compiled for still receives the write instead
    // of losing it silently.
    StoreAttrThroughSymIdx(siteFlatIdx);
    return;
  }
  CurrentStack().PopBack();  // pop object
  CurrentStack().PopBack();  // pop value
}

void VM::StoreAttrThroughSymIdx(size_t flatIdx) {
  ssize_t symIdx = -1;
  if (!RecoverAttrSymIdx(flatIdx, symIdx)) {
    throw RuntimeError("flat attribute index out of range", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  InstStoreAttr(symIdx);
}

// Load element from list (arr[index])
// Stack order: [list, index] with index on top
void VM::InstLoadSubscript(ssize_t offset) {
  LOG_D << "offset: " << offset;

  if (CurrentStack().Size() < 2) {
    throw RuntimeError("need list and index for LoadSubscript. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Index is on top, entity is below
  const auto &indexSlot = CurrentStack().Back();
  const auto &entitySlot = *(CurrentStack().rbegin() + 1);

  if (entitySlot.IsString()) {
    // String character access: s[i] returns the COMPLETE
    // UTF-8 character at codepoint index i. For byte-level access use
    // s.byte(i).
    if (!indexSlot.IsInt()) {
      throw TypeError("expected integer index for string subscript, got: " + std::string(GetSlotTypeStr(indexSlot)),
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    GcString *gs = entitySlot.GetString();
    if (gs == nullptr || gs->data.empty()) {
      throw IndexError("string index out of bounds: " + std::to_string(indexSlot.GetInt()), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    // Operate on the GcStrData directly so substr returns GcStrData
    // (StoreUnique accepts GcStrData via its constructor overload).
    std::string_view strView(gs->data.data(), gs->data.size());
    ssize_t strLen = static_cast<ssize_t>(gs->CodepointCount());
    ssize_t index = indexSlot.GetInt();
    if (index < 0) {
      index += strLen;
    }
    if (index < 0 || index >= strLen) {
      throw IndexError("string index out of bounds: " + std::to_string(index), GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    size_t uindex = static_cast<size_t>(index);
    // Sequential-subscript anchor: resume the codepoint scan from the last
    // lookup position when the index moves forward. Character loops like
    // `while i < s.len { ... s[i] ... }` then cost O(n) in total instead of
    // O(n^2); random backward access still falls back to a full rescan.
    size_t bytePos;
    // The anchor pair moves as one atomic unit (see GcString::subAnchor): a
    // concurrent subscript on the same string can flip the cache between
    // this load and its use, but a single load cannot tear the pair. The
    // plausibility check still discards an anchor that no longer fits this
    // lookup (the winner's pair) and falls back to the full scan.
    const GcString::SubAnchor anchor = gs->subAnchor.load(std::memory_order_relaxed);
    if (anchor.idx > 0 && anchor.idx <= uindex && anchor.off <= strView.size()) {
      bytePos = CodepointToByteIndex(strView.substr(anchor.off), uindex - anchor.idx) + anchor.off;
    } else {
      bytePos = CodepointToByteIndex(strView, uindex);
    }
    gs->subAnchor.store(GcString::SubAnchor{uindex, bytePos}, std::memory_order_relaxed);
    size_t charByteLen = ValidSeqLenAt(strView, bytePos);
    if (charByteLen == 0) {
      charByteLen = 1;
    }
    if (bytePos + charByteLen > gs->data.size()) {
      charByteLen = gs->data.size() - bytePos;
    }
    Slot result = Slot::String(stringPool_.StoreUnique(gs->data.substr(bytePos, charByteLen)));
    CurrentStack().PopBack();  // pop index
    CurrentStack().PopBack();  // pop string
    LOG_D << "Loaded string subscript: str[" << index << "] = " << result.GetString()->c_str();
    CurrentStack().EmplaceBack(std::move(result));
    return;
  }

  if (entitySlot.IsBytes()) {
    // Bytes subscript access: b[i] returns the i-th byte as an int (0-255).
    if (!indexSlot.IsInt()) {
      throw TypeError("expected integer index for bytes subscript, got: " + std::string(GetSlotTypeStr(indexSlot)),
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    GcBytes *gb = entitySlot.GetBytes();
    if (gb == nullptr || gb->data.empty()) {
      throw IndexError("bytes index out of bounds: " + std::to_string(indexSlot.GetInt()), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    ssize_t byteLen = static_cast<ssize_t>(gb->ByteLen());
    ssize_t index = indexSlot.GetInt();
    if (index < 0) {
      index += byteLen;
    }
    if (index < 0 || index >= byteLen) {
      throw IndexError("bytes index out of bounds: " + std::to_string(index), GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    uint8_t byteVal = static_cast<uint8_t>(static_cast<unsigned char>(gb->data[static_cast<size_t>(index)]));
    Slot result = Slot::Int(static_cast<int64_t>(byteVal));
    CurrentStack().PopBack();  // pop index
    CurrentStack().PopBack();  // pop bytes
    CurrentStack().EmplaceBack(std::move(result));
    return;
  }

  // Dict subscript access: d[key] where key can be any hashable type
  if (entitySlot.IsObject() && entitySlot.GetPtr() != nullptr) {
    Object *obj = static_cast<Object *>(entitySlot.GetPtr());
    // Weak dict family subscript read (the weak dict surface
    // matches the plain dict). Route through the method bridge so the
    // wrapper/upgrade protocol stays in one place; a missing key raises
    // KeyError exactly like the plain dict form.
    if (obj->weakContainerData != nullptr && obj->weakContainerData->mode != WeakContainer_WeakSet) {
      ContainerGuard containerGuard(*this);
      Slot buf[1];
      buf[0] = indexSlot;
      VM::SlotArgsView view(buf, 1);
      Slot got = HandleWeakContainerMethod(obj, "get", view);
      CurrentStack().PopBack();  // pop index
      CurrentStack().PopBack();  // pop entity
      if (got.IsVoid()) {
        throw KeyError("dict key not found: " + ToString(indexSlot), GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
      }
      CurrentStack().EmplaceBack(std::move(got));
      LOG_D << "Loaded weak dict subscript";
      return;
    }
    if (obj->dictData != nullptr) {
      ContainerGuard containerGuard(*this);
      Dict *dict = obj->dictData;
      Slot *found = dict->entries.Find(indexSlot);
      if (found == nullptr) {
        throw KeyError("dict key not found: " + ToString(indexSlot), GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
      }
      // Copy the value and root the container BEFORE popping the operand
      // slots: for a temporary container the entity slot is the last
      // reference, and popping it first would free the storage this read
      // still copies from (and the observer callback would run against a
      // freed container).
      Slot valueCopy = *found;
      Slot keyCopy = indexSlot;
      Slot containerRef = Slot::MakeObject(obj);
      CurrentStack().PopBack();  // pop index
      CurrentStack().PopBack();  // pop entity
      CurrentStack().EmplaceBack(std::move(valueCopy));
      NotifyContainerElementRead(containerRef.GetObject(), keyCopy, CurrentStack().Back());
      LOG_D << "Loaded dict subscript: d[" << ToString(keyCopy) << "]";
      return;
    }
  }

  if (!entitySlot.IsObject()) {
    throw TypeError("expected object or string slot for subscript, got: " + std::string(GetSlotTypeStr(entitySlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (entitySlot.GetPtr() == nullptr) {
    throw RuntimeError("null object in list subscript", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }

  if (!indexSlot.IsInt()) {
    throw TypeError("expected integer index for subscript, got: " + std::string(GetSlotTypeStr(indexSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  Object *listObj = static_cast<Object *>(entitySlot.GetPtr());
  ssize_t index = indexSlot.GetInt();

  // Use optimized List storage if available
  if (listObj->listData != nullptr) {
    ContainerGuard containerGuard(*this);
    List *arr = listObj->listData;
    ssize_t listLen = static_cast<ssize_t>(arr->Len());
    if (index < 0) {
      index += listLen;
    }
    if (index < 0 || index >= listLen) {
      throw IndexError("list index out of bounds: " + std::to_string(index), GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    // Same copy-before-pop discipline as the dict arm above: a temporary
    // list's entity slot is its last reference.
    Slot valueCopy = arr->intMode ? Slot::Int(arr->intElements[static_cast<size_t>(index)])
                                  : arr->elements[static_cast<size_t>(index)];
    Slot containerRef = Slot::MakeObject(listObj);
    CurrentStack().PopBack();  // pop index
    CurrentStack().PopBack();  // pop entity
    CurrentStack().EmplaceBack(std::move(valueCopy));
    NotifyContainerElementRead(containerRef.GetObject(), Slot::Int(index), CurrentStack().Back());
    LOG_D << "Loaded subscript: arr[" << index << "]";
  } else {
    // Legacy: use attrs hash table for non-list objects
    std::string indexStr = std::to_string(index);
    uint32_t indexId = InternName(indexStr);
    auto *elemFound = listObj->attrs.Find(indexId);
    if (elemFound == nullptr) {
      throw IndexError("list index out of bounds: " + indexStr, GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    Slot valueCopy = *elemFound;
    Slot containerRef = Slot::MakeObject(listObj);
    CurrentStack().PopBack();
    CurrentStack().PopBack();
    CurrentStack().EmplaceBack(std::move(valueCopy));
    LOG_D << "Loaded subscript: arr[" << index << "]";
  }
}

// For-in loop head (SPEC iterator protocol + legacy container shapes).
// Stack order: [iter, idx] with idx on top. Produces [elem, newIdx] when a
// value is available, or jumps to offset (the loop exit) when exhausted.
// - SlotIterator: AdvanceIterator drives the iterator (native generators via
//   NewIterator, map/filter/enumerate/zip chains, range iterators);
//   the cursor lives inside the Iterator object, so idx is passed through.
// - List / String / Bytes: index-based element access identical to
//   LoadSubscript semantics, with the cursor read from idx.
// Dict gains direct support: the cursor indexes the dense
// insertion-ordered entry storage and yields keys - no iterator object is
// allocated and the live entry count is re-read every iteration, matching
// the list path. Set direct iteration stays rejected (closed
// form list - iterate .members() or iter(s) explicitly).
// for-in loop-entry bound: pop the loop source and push its live entry count
// as of this moment (the loop stores it once, before the first iteration).
// List / dict / weak containers report their live entry count, so loop-body
// mutations that GROW the source (append / put) cannot extend the walk; all
// self-terminating kinds (string, bytes, iterator protocol, generators)
// report INT64_MAX. Removals still end the loop early through the live
// length checks inside ForInAdvance.
void VM::InstForInBound(ssize_t offset) {
  (void)offset;
  if (CurrentStack().Size() < 1) {
    throw RuntimeError("stack underflow for ForInBound", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot srcSlot = CurrentStack().Back();
  CurrentStack().PopBack();
  int64_t bound = INT64_MAX;
  if (srcSlot.IsObject() && srcSlot.GetPtr() != nullptr) {
    Object *obj = static_cast<Object *>(srcSlot.GetPtr());
    if (obj->listData != nullptr) {
      bound = static_cast<int64_t>(obj->listData->Len());
    } else if (obj->dictData != nullptr) {
      bound = static_cast<int64_t>(obj->dictData->entries.Size());
    } else if (obj->weakContainerData != nullptr) {
      WeakContainerPrune(this, obj);
      Slot *innerSlot = obj->attrs.Find(obj->weakContainerData->innerAttrId);
      Object *inner = (innerSlot != nullptr && innerSlot->Type() == SlotObject) ? innerSlot->GetObject() : nullptr;
      if (inner != nullptr) {
        if (obj->weakContainerData->mode == WeakContainer_WeakSet && inner->setData != nullptr) {
          bound = static_cast<int64_t>(inner->setData->members.Size());
        } else if (inner->dictData != nullptr) {
          bound = static_cast<int64_t>(inner->dictData->entries.Size());
        }
      }
    }
  }
  CurrentStack().EmplaceBack(Slot::Int(bound));
}

void VM::InstForInAdvance(ssize_t jumpTarget) {
  LOG_D << "ForInAdvance jumpTarget=" << jumpTarget;
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack underflow for ForInAdvance", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  Slot idxSlot = CurrentStack().Back();
  CurrentStack().PopBack();
  Slot boundSlot = CurrentStack().Back();
  CurrentStack().PopBack();
  Slot iterSlot = CurrentStack().Back();
  CurrentStack().PopBack();
  const int64_t bound = boundSlot.IsInt() ? boundSlot.GetInt() : INT64_MAX;

  // --- List (hottest for-in target: check first) ---
  // The length is re-read every iteration: body removals shrink it and end
  // the loop early, while the entry-time bound freezes the visit count so
  // body-driven appends cannot extend the walk.
  if (iterSlot.IsObject() && iterSlot.GetPtr() != nullptr) {
    Object *obj = static_cast<Object *>(iterSlot.GetPtr());
    if (obj->listData != nullptr) {
      ContainerGuard containerGuard(*this);
      obj->listData->FlushIntElements();
      const ssize_t idx = idxSlot.IsInt() ? idxSlot.GetInt() : 0;
      const size_t len = obj->listData->Len();
      if (idx < 0 || idx >= bound || static_cast<size_t>(idx) >= len) {
        E().frame_->pc = jumpTarget;
        E().AnchorIP();
        return;
      }
      // The element is copied before the read event: the observer callback is
      // user code, and the value handed to the loop is the one that receives
      // the observers.
      Slot elem = obj->listData->elements[static_cast<size_t>(idx)];
      NotifyContainerElementRead(obj, Slot::Int(idx), elem);
      CurrentStack().EmplaceBack(std::move(elem));
      CurrentStack().EmplaceBack(Slot::Int(idx + 1));
      return;
    }
    // --- Dict (`for k : d` yields keys in first-insertion order) ---
    // The hidden idx local is the cursor: entry `cursor` of the dense
    // insertion-ordered storage (dead entries skipped, live length re-read
    // every iteration). The entry-time bound freezes the visit count: body
    // inserts append entries but cannot extend the walk.
    if (obj->dictData != nullptr) {
      ContainerGuard containerGuard(*this);
      Dict *dict = obj->dictData;
      const ssize_t cursor = idxSlot.IsInt() ? idxSlot.GetInt() : 0;
      if (cursor < 0 || cursor >= bound || static_cast<size_t>(cursor) >= dict->entries.Size()) {
        E().frame_->pc = jumpTarget;
        E().AnchorIP();
        return;
      }
      auto entry = dict->entries.OrdinalAt(static_cast<size_t>(cursor));
      NotifyContainerRead(obj, entry.Key());
      CurrentStack().EmplaceBack(entry.Key());
      CurrentStack().EmplaceBack(Slot::Int(cursor + 1));
      return;
    }
    // --- Weak containers (WeakKeyDict/WeakValueDict/WeakDict/WeakSet) ---
    // The cursor indexes the inner container's live entries: prune re-runs
    // every iteration (the same live-view semantics as the list/dict paths),
    // the cursor then walks the pruned insertion-ordered storage, and a
    // weak-side entry yields its upgraded referent instead of the wrapper.
    // A referent that died between the prune and the upgrade skips to the
    // next entry.
    if (obj->weakContainerData != nullptr) {
      WeakContainerData *wc = obj->weakContainerData;
      ContainerGuard containerGuard(*this);
      WeakContainerPrune(this, obj);
      Slot *innerSlot = obj->attrs.Find(wc->innerAttrId);
      Object *inner = (innerSlot != nullptr && innerSlot->Type() == SlotObject) ? innerSlot->GetObject() : nullptr;
      if (inner == nullptr) {
        E().frame_->pc = jumpTarget;
        E().AnchorIP();
        return;
      }
      if (wc->mode == WeakContainer_WeakSet) {
        // WeakSet direct for-in: walk the inner set's live
        // members, upgrading weak wrappers to their referents.
        if (inner->setData == nullptr) {
          E().frame_->pc = jumpTarget;
          E().AnchorIP();
          return;
        }
        Set *set = inner->setData;
        ssize_t cursor = idxSlot.IsInt() ? idxSlot.GetInt() : 0;
        if (cursor >= bound) {
          E().frame_->pc = jumpTarget;
          E().AnchorIP();
          return;
        }
        auto member = set->members.OrdinalAt(static_cast<size_t>(cursor));
        while (member != set->members.end()) {
          const Slot &m = *member;
          if (m.Type() == SlotObject && m.GetObject() != nullptr && m.GetObject()->weakData != nullptr) {
            GcHeader *t = WeakRegistry::Upgrade(m.GetObject()->weakData);
            if (t != nullptr) {
              CurrentStack().EmplaceBack(Slot::MakeObject(reinterpret_cast<Object *>(t)));
              GcUnref(t);  // the yielded slot owns the upgrade's unit
              CurrentStack().EmplaceBack(Slot::Int(cursor + 1));
              return;
            }
            // The referent died inside the step's window: skip the entry.
            ++member;
            ++cursor;
            continue;
          }
          CurrentStack().EmplaceBack(m);
          CurrentStack().EmplaceBack(Slot::Int(cursor + 1));
          return;
        }
        E().frame_->pc = jumpTarget;
        E().AnchorIP();
        return;
      }
      if (inner->dictData == nullptr) {
        E().frame_->pc = jumpTarget;
        E().AnchorIP();
        return;
      }
      Dict *dict = inner->dictData;
      ssize_t cursor = idxSlot.IsInt() ? idxSlot.GetInt() : 0;
      if (cursor >= bound) {
        E().frame_->pc = jumpTarget;
        E().AnchorIP();
        return;
      }
      while (cursor >= 0 && static_cast<size_t>(cursor) < dict->entries.Size()) {
        auto entry = dict->entries.OrdinalAt(static_cast<size_t>(cursor));
        const Slot &keySlot = entry.Key();
        if (wc->mode == WeakContainer_WeakValue) {
          CurrentStack().EmplaceBack(keySlot);
          CurrentStack().EmplaceBack(Slot::Int(cursor + 1));
          return;
        }
        GcHeader *t = WeakRegistry::Upgrade(keySlot.GetObject()->weakData);
        if (t != nullptr) {
          CurrentStack().EmplaceBack(Slot::MakeObject(reinterpret_cast<Object *>(t)));
          GcUnref(t);  // the yielded slot owns the upgrade's unit
          CurrentStack().EmplaceBack(Slot::Int(cursor + 1));
          return;
        }
        // The referent died inside the step's window: skip the entry.
        ++cursor;
      }
      E().frame_->pc = jumpTarget;
      E().AnchorIP();
      return;
    }
  }

  // --- Generator object protocol ---
  // for-in pushes the raw source expression, so a generator object arrives
  // here unwrapped. Step it; StopIteration exits the loop.
  if (IsGeneratorObject(iterSlot)) {
    Slot out;
    try {
      out = DriveGeneratorStep(static_cast<Object *>(iterSlot.GetPtr())->generatorHf);
    } catch (Exception &ex) {
      if (ex.className() == "StopIteration") {
        E().frame_->pc = jumpTarget;
        E().AnchorIP();
        return;
      }
      throw;
    }
    CurrentStack().EmplaceBack(std::move(out));
    CurrentStack().EmplaceBack(idxSlot);
    return;
  }

  // --- SlotIterator protocol ---
  if (iterSlot.Type() == SlotIterator) {
    Iterator *it = iterSlot.GetIterator();
    if (it == nullptr) {
      throw RuntimeError("invalid iterator in for-in loop", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    Slot out;
    LangSlot producedHandout;
    try {
      AdvanceIterator(it, out, &producedHandout);
    } catch (Exception &ex) {
      if (ex.className() == "StopIteration") {
        E().frame_->pc = jumpTarget;
        E().AnchorIP();
        return;
      }
      throw;
    }
    CurrentStack().EmplaceBack(std::move(out));
    CurrentStack().EmplaceBack(idxSlot);  // cursor lives inside the iterator
    // The value is on the operand stack (a GC root) now: the native handout
    // pin that carried it across the advance can drop.
    ConsumeIteratorProducedRef(producedHandout);
    return;
  }

  // --- String (codepoint-based, same as str[index]) ---
  if (iterSlot.IsString()) {
    GcString *gs = iterSlot.GetString();
    if (gs == nullptr) {
      E().frame_->pc = jumpTarget;
      E().AnchorIP();
      return;
    }
    std::string_view strView(gs->data.data(), gs->data.size());
    const ssize_t strLen = static_cast<ssize_t>(gs->CodepointCount());
    const ssize_t index = idxSlot.IsInt() ? idxSlot.GetInt() : 0;
    if (index < 0 || index >= strLen) {
      E().frame_->pc = jumpTarget;
      E().AnchorIP();
      return;
    }
    // Same sequential anchor the subscript path uses: for-in advances by
    // one codepoint per step, so resuming from the last lookup keeps the
    // whole walk linear instead of rescanning from byte 0 every step.
    const GcString::SubAnchor anchor = gs->subAnchor.load(std::memory_order_relaxed);
    size_t bytePos;
    if (anchor.idx > 0 && anchor.idx <= static_cast<size_t>(index) && anchor.off <= strView.size()) {
      bytePos = CodepointToByteIndex(strView.substr(anchor.off), static_cast<size_t>(index) - anchor.idx) + anchor.off;
    } else {
      bytePos = CodepointToByteIndex(strView, static_cast<size_t>(index));
    }
    gs->subAnchor.store(GcString::SubAnchor{static_cast<size_t>(index), bytePos}, std::memory_order_relaxed);
    size_t charByteLen = ValidSeqLenAt(strView, bytePos);
    if (charByteLen == 0) {
      charByteLen = 1;
    }
    if (bytePos + charByteLen > gs->data.size()) {
      charByteLen = gs->data.size() - bytePos;
    }
    Slot result = Slot::String(stringPool_.StoreUnique(gs->data.substr(bytePos, charByteLen)));
    CurrentStack().EmplaceBack(std::move(result));
    CurrentStack().EmplaceBack(Slot::Int(index + 1));
    return;
  }

  // --- Bytes (byte-based, same as bytes[index]) ---
  if (iterSlot.IsBytes()) {
    GcBytes *gb = iterSlot.GetBytes();
    if (gb == nullptr || gb->data.empty() || idxSlot.GetInt() >= static_cast<ssize_t>(gb->data.size())) {
      E().frame_->pc = jumpTarget;
      E().AnchorIP();
      return;
    }
    const ssize_t index = idxSlot.IsInt() ? idxSlot.GetInt() : 0;
    if (index < 0 || index >= static_cast<ssize_t>(gb->data.size())) {
      E().frame_->pc = jumpTarget;
      E().AnchorIP();
      return;
    }
    const uint8_t byteVal = static_cast<uint8_t>(static_cast<unsigned char>(gb->data[static_cast<size_t>(index)]));
    CurrentStack().EmplaceBack(Slot::Int(static_cast<int64_t>(byteVal)));
    CurrentStack().EmplaceBack(Slot::Int(index + 1));
    return;
  }

  std::string forInMsg =
    "for-in requires a list, string, bytes, dict, or iterator, got: " + std::string(GetSlotTypeStr(iterSlot));
  if (iterSlot.IsObject() && iterSlot.GetPtr() != nullptr) {
    auto *iterObj = static_cast<Object *>(iterSlot.GetPtr());
    if (iterObj->setData != nullptr) {
      forInMsg += " -- sets are not for-in iterable; call s.toList() first";
    }
  }
  throw TypeError(forInMsg, GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
}

// Store element to list: arr[index] = value
// Stack order: [value, list, index] with index on top
void VM::InstStoreSubscript(ssize_t offset) {
  LOG_D << "offset: " << offset;

  if (CurrentStack().Size() < 3) {
    throw RuntimeError(
      "need value, list and index for StoreSubscript. stack size: " + std::to_string(CurrentStack().Size()),
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Stack: [value, list, index] with index on top
  const auto &indexSlot = CurrentStack().Back();
  const auto &entitySlot = *(CurrentStack().rbegin() + 1);
  const auto &valueSlot = *(CurrentStack().rbegin() + 2);

  if (entitySlot.IsString()) {
    // String target: the store path cannot mutate a string (strings are
    // immutable); naming the string keeps the diagnostic from pointing users
    // at the list path.
    throw TypeError("string does not support subscript assignment (strings are immutable); build a new string instead",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (!entitySlot.IsObject()) {
    throw TypeError("expected object slot for list subscript, got: " + std::string(GetSlotTypeStr(entitySlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (entitySlot.GetPtr() == nullptr) {
    throw RuntimeError("null object in list subscript store", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }

  Object *obj = static_cast<Object *>(entitySlot.GetPtr());

  // ins-check (AL_GC_STATS token, no-op unless set): one probe covering both
  // subscript shapes below (d[key] = value and list[index] = value) - the
  // host is this entity object in both, and for the dict shape BOTH sides of
  // the entry are new references (a key back-referencing the dict is the
  // key-member cycle shape).
  CycleInsertionCheck(reinterpret_cast<GcHeader *>(obj), indexSlot);
  CycleInsertionCheck(reinterpret_cast<GcHeader *>(obj), valueSlot);

  // Weak dict family subscript store (the weak dict surface
  // matches the plain dict; its own example is d["cache"] = big). Route
  // through the method bridge so the weak-side wrapping protocol stays in
  // one place. WeakSet stays rejected like the plain set (no subscript
  // store on a set), falling through to the int-index error below.
  if (obj->weakContainerData != nullptr && obj->weakContainerData->mode != WeakContainer_WeakSet) {
    ContainerGuard containerGuard(*this);
    Slot buf[2];
    buf[0] = indexSlot;
    buf[1] = valueSlot;
    VM::SlotArgsView view(buf, 2);
    (void)HandleWeakContainerMethod(obj, "put", view);
    CurrentStack().PopBack();  // pop index/key
    CurrentStack().PopBack();  // pop dict entity
    CurrentStack().PopBack();  // pop value
    LOG_D << "Stored weak dict subscript";
    return;
  }

  // Dict subscript store: d[key] = value
  if (obj->dictData != nullptr) {
    ContainerGuard containerGuard(*this);
    Dict *dict = obj->dictData;
    if (!IsLegalContainerKey(indexSlot)) {
      throw TypeError(
        "dict key must be a hashable value type (int, float, bool, str, bytes) or a class instance, not a container, "
        "got: " +
          std::string(GetSlotTypeStr(indexSlot)),
        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    Slot *oldEntry = ContainerTracked(reinterpret_cast<GcHeader *>(obj)) ? dict->entries.Find(indexSlot) : nullptr;
    Slot oldValue = oldEntry != nullptr ? *oldEntry : Slot::Void();
    dict->entries[indexSlot] = valueSlot;
    NotifyContainerWrite(obj, oldEntry != nullptr ? "set" : "add", indexSlot, valueSlot, oldValue);
    CurrentStack().PopBack();  // pop index/key
    CurrentStack().PopBack();  // pop list/dict entity
    CurrentStack().PopBack();  // pop value
    LOG_D << "Stored dict subscript: d[" << ToString(indexSlot) << "] = " << ToString(valueSlot);
    return;
  }

  if (!indexSlot.IsInt()) {
    throw TypeError("expected integer index for subscript, got: " + std::string(GetSlotTypeStr(indexSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  Object *listObj = static_cast<Object *>(entitySlot.GetPtr());
  ssize_t index = indexSlot.GetInt();

  // Use optimized List storage if available
  if (listObj->listData != nullptr) {
    ContainerGuard containerGuard(*this);
    List *arr = listObj->listData;
    ssize_t listLen = static_cast<ssize_t>(arr->Len());
    if (index < 0) {
      index += listLen;
    }
    if (index < 0) {
      // Negative out-of-range store raises, matching the load path (spec
      // 8.2 negative indexing): clamping to slot 0 silently corrupted
      // element 0 while the same index on read threw IndexError.
      throw IndexError("list index out of bounds: " + std::to_string(index), GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    // The write event's oldValue is the element this store replaces; a gap
    // fill has no previous element (oldValue void). Copy before the resize
    // below, which can reallocate the element vector. index is non-negative
    // here, so the signed comparison is exact.
    Slot oldValue = Slot::Void();
    if (index < listLen) {
      oldValue = arr->intMode ? Slot::Int(arr->intElements[static_cast<size_t>(index)])
                              : arr->elements[static_cast<size_t>(index)];
    }
    if (static_cast<size_t>(index) >= arr->Len()) {
      // Gap-fill auto-extend: gaps become int 0 so no
      // <invalid>/void slot can leak into user data (int-mode resize
      // already fills 0), and a hard ceiling keeps a garbage index from
      // turning a single store into an unbounded allocation.
      if (index >= kListMaxElements) {
        throw IndexError("list index out of bounds: " + std::to_string(index), GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
      }
      if (arr->intMode) {
        arr->intElements.resize(static_cast<size_t>(index) + 1, 0);
      } else {
        arr->elements.resize(static_cast<size_t>(index) + 1, Slot::Int(0));
      }
    }
    if (arr->intMode && valueSlot.IsInt()) {
      arr->intElements[static_cast<size_t>(index)] = valueSlot.GetInt();
    } else {
      if (arr->intMode) {
        arr->FlushIntElements();
      }
      arr->elements[static_cast<size_t>(index)] = valueSlot;
    }
    NotifyContainerWrite(listObj, "set", Slot::Int(index), valueSlot, oldValue);
  } else {
    // Legacy: use attrs hash table for non-list objects
    std::string indexStr = std::to_string(index);
    uint32_t indexId = InternName(indexStr);
    listObj->attrs.Insert(indexId, valueSlot);
    listObj->NoteAttrValue(valueSlot);

    auto *lenFound = listObj->attrs.Find(LenNameId());
    if (lenFound != nullptr && lenFound->Type() == SlotInt) {
      ssize_t currentLen = lenFound->GetInt();
      if (index >= currentLen) {
        *lenFound = Slot::Int(index + 1);
      }
    }
  }

  // Pop index, list, and value from stack
  CurrentStack().PopBack();  // pop index
  CurrentStack().PopBack();  // pop list
  CurrentStack().PopBack();  // pop value

  LOG_D << "Stored subscript: arr[" << index << "] = " << ToString(valueSlot);
}

// Load slice from list/string (entity[start:end])
// Stack: [entity, start, end] with end on top
void VM::InstLoadSlice(ssize_t offset) {
  LOG_D << "offset: " << offset;

  if (CurrentStack().Size() < 4) {
    throw RuntimeError(
      "need entity, start, end and step for LoadSlice. stack size: " + std::to_string(CurrentStack().Size()),
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  const auto &stepSlot = CurrentStack().Back();
  const auto &endSlot = *(CurrentStack().rbegin() + 1);
  const auto &startSlot = *(CurrentStack().rbegin() + 2);
  const auto &entitySlot = *(CurrentStack().rbegin() + 3);

  // A bound is an int or the omitted placeholder; anything else is a type
  // error for every sliced type (string, list, bytes), the same rule the
  // slice methods follow.
  if (startSlot.Type() != SlotInt && startSlot.Type() != SlotVoid) {
    throw TypeError("slice start must be an int", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                    GetCurrentColLen());
  }
  if (endSlot.Type() != SlotInt && endSlot.Type() != SlotVoid) {
    throw TypeError("slice end must be an int", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                    GetCurrentColLen());
  }
  if (stepSlot.Type() != SlotInt && stepSlot.Type() != SlotVoid) {
    throw TypeError("slice step must be an int", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                    GetCurrentColLen());
  }

  // Determine step (default 1)
  ssize_t step = 1;
  if (stepSlot.Type() == SlotInt) {
    step = stepSlot.GetInt();
  }
  if (step == 0) {
    throw ValueError("slice step cannot be zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
  }

  if (entitySlot.Type() == SlotString) {
    // String slicing with step: start/end are CODEPOINT
    // indices. The result is built from
    // complete UTF-8 characters; no auto-adjustment of `end` is needed
    // because codepoint boundaries always align with character boundaries.
    GcString *gs = entitySlot.GetString();
    std::string_view strVal(gs ? gs->data.data() : "", gs ? gs->data.size() : 0);
    ssize_t strLen = gs ? static_cast<ssize_t>(gs->CodepointCount()) : 0;

    // Compute start with Python semantics (codepoint index)
    ssize_t start;
    if (startSlot.Type() == SlotInt) {
      start = startSlot.GetInt();
      if (start < 0) {
        start += strLen;
      }
    } else {
      start = step > 0 ? 0 : strLen - 1;
    }
    // Clamp start
    if (step > 0) {
      if (start < 0) {
        start = 0;
      }
      if (start > strLen) {
        start = strLen;
      }
    } else {
      if (start < -1) {
        start = -1;
      }
      if (start >= strLen) {
        start = strLen - 1;
      }
    }

    // Compute end with Python semantics (codepoint index)
    ssize_t end;
    if (endSlot.Type() == SlotInt) {
      end = endSlot.GetInt();
      if (end < 0) {
        end += strLen;
      }
    } else {
      end = step > 0 ? strLen : -1;
    }
    // Clamp end
    if (step > 0) {
      if (end < 0) {
        end = 0;
      }
      if (end > strLen) {
        end = strLen;
      }
    } else {
      if (end < -1) {
        end = -1;
      }
      if (end > strLen) {
        end = strLen;
      }
    }

    // Clamp |step| to the span width: an extreme step wraps i past the
    // range on the first increment (signed overflow) and then indexes far
    // outside the storage. Stepping by at most the span width yields the
    // same element sequence with no overflow.
    if (step > 0 && start < end && step > end - start) {
      step = end - start;
    } else if (step < 0 && start > end && step < end - start) {
      step = end - start;
    }

    // Build result string by stepping through CODEPOINTS (not bytes).
    GcStrData sliceStr;
    if (step > 0 && start < end) {
      // Forward iteration: walk codepoints [start, end).
      size_t bytePos = CodepointToByteIndex(strVal, static_cast<size_t>(start));
      size_t endByte = CodepointToByteIndex(strVal, static_cast<size_t>(end));
      sliceStr.reserve(endByte - bytePos);
      size_t cp = static_cast<size_t>(start);
      while (cp < static_cast<size_t>(end) && bytePos < strVal.size()) {
        size_t clen = ValidSeqLenAt(strVal, bytePos);
        if (clen == 0) {
          clen = 1;
        }
        if (bytePos + clen > strVal.size()) {
          clen = strVal.size() - bytePos;
        }
        sliceStr.append(strVal.data() + bytePos, clen);
        bytePos += clen;
        ++cp;
        // For step > 1, advance (step-1) more codepoints.
        for (ssize_t skip = step - 1; skip > 0 && cp < static_cast<size_t>(end) && bytePos < strVal.size(); --skip) {
          size_t skipLen = ValidSeqLenAt(strVal, bytePos);
          if (skipLen == 0) {
            skipLen = 1;
          }
          bytePos += skipLen;
          ++cp;
        }
      }
    } else if (step < 0 && start > end) {
      // Reverse iteration: walk codepoints from `start` down to `end+1`,
      // stepping by |step|. To avoid repeated O(n) CodepointToByteIndex
      // calls, we precompute byte positions for codepoints in [end+1, start]
      // by walking forward once, then iterate that list in reverse.
      size_t startCp = static_cast<size_t>(start);
      size_t endCp = static_cast<size_t>(end);
      // Collect (bytePos, charLen) for codepoints [endCp+1, startCp].
      // Walk forward from codepoint 0, but only record entries in range.
      struct CharSpan {
        size_t pos;
        size_t len;
      };
      // Lower bound of codepoints we care about (inclusive); the chars we
      // may include in the output are codepoint indices in (endCp, startCp].
      size_t lowerCp = endCp + 1;
      // Upper bound (inclusive).
      size_t upperCp = startCp;
      // Total chars to potentially include.
      size_t totalChars = (upperCp >= lowerCp && upperCp < static_cast<size_t>(strLen)) ? (upperCp - lowerCp + 1) : 0;
      if (totalChars > 0) {
        // Walk forward to find byte positions, collect CharSpan entries.
        CharSpan *spans = nullptr;
        try {
          spans = new CharSpan[totalChars];
        } catch (...) {
          spans = nullptr;
        }
        if (spans != nullptr) {
          size_t bytePos = 0;
          size_t cp = 0;
          size_t spanIdx = 0;
          while (cp <= upperCp && bytePos < strVal.size() && spanIdx < totalChars) {
            size_t clen = ValidSeqLenAt(strVal, bytePos);
            if (clen == 0) {
              clen = 1;
            }
            if (bytePos + clen > strVal.size()) {
              clen = strVal.size() - bytePos;
            }
            if (cp >= lowerCp) {
              spans[spanIdx].pos = bytePos;
              spans[spanIdx].len = clen;
              ++spanIdx;
            }
            bytePos += clen;
            ++cp;
          }
          // Iterate spans in reverse, stepping by |step|.
          // First index in spans: starts at (totalChars - 1) (which
          // corresponds to codepoint `upperCp` = `start`).
          // Each step decrements by |step|.
          ssize_t stepMag = -step;
          for (ssize_t i = static_cast<ssize_t>(totalChars) - 1; i >= 0; i -= stepMag) {
            const CharSpan &span = spans[static_cast<size_t>(i)];
            sliceStr.append(strVal.data() + span.pos, span.len);
          }
          delete[] spans;
        }
      }
    }

    Slot result;
    if (sliceStr.empty()) {
      result = Slot::InternedString(stringPool_.Intern(""));
    } else {
      result = Slot::String(stringPool_.StoreUnique(std::move(sliceStr)));
    }
    CurrentStack().PopBack();  // pop step
    CurrentStack().PopBack();  // pop end
    CurrentStack().PopBack();  // pop start
    CurrentStack().PopBack();  // pop entity
    CurrentStack().EmplaceBack(std::move(result));
    LOG_D << "String slice: [" << start << ":" << end << ":" << step << "]";
    return;
  }

  if (entitySlot.Type() == SlotBytes) {
    // Bytes slicing: indices are byte positions (same semantics as Python
    // bytes slicing). Result is a new bytes object.
    GcBytes *gb = entitySlot.GetBytes();
    ssize_t byteLen = gb ? static_cast<ssize_t>(gb->ByteLen()) : 0;

    ssize_t start;
    if (startSlot.Type() == SlotInt) {
      start = startSlot.GetInt();
      if (start < 0) {
        start += byteLen;
      }
    } else {
      start = step > 0 ? 0 : byteLen - 1;
    }
    if (step > 0) {
      if (start < 0) {
        start = 0;
      }
      if (start > byteLen) {
        start = byteLen;
      }
    } else {
      if (start < -1) {
        start = -1;
      }
      if (start >= byteLen) {
        start = byteLen - 1;
      }
    }

    ssize_t end;
    if (endSlot.Type() == SlotInt) {
      end = endSlot.GetInt();
      if (end < 0) {
        end += byteLen;
      }
    } else {
      end = step > 0 ? byteLen : -1;
    }
    if (step > 0) {
      if (end < 0) {
        end = 0;
      }
      if (end > byteLen) {
        end = byteLen;
      }
    } else {
      if (end < -1) {
        end = -1;
      }
      if (end > byteLen) {
        end = byteLen;
      }
    }

    GcStrData sliceData;
    if (step > 0 && start < end) {
      size_t bytePos = static_cast<size_t>(start);
      size_t endByte = static_cast<size_t>(end);
      sliceData.reserve(endByte - bytePos);
      while (bytePos < endByte && bytePos < static_cast<size_t>(byteLen)) {
        sliceData.append(gb->data.data() + bytePos, 1);
        bytePos += static_cast<size_t>(step);
      }
    } else if (step < 0 && start > end) {
      ssize_t pos = start;
      while (pos > end && pos >= 0) {
        sliceData.append(gb->data.data() + pos, 1);
        pos += step;
      }
    }

    // Clamp |step| to the span width: an extreme step wraps i past the
    // range on the first increment (signed overflow) and then indexes far
    // outside the storage. Stepping by at most the span width yields the
    // same element sequence with no overflow.
    if (step > 0 && start < end && step > end - start) {
      step = end - start;
    } else if (step < 0 && start > end && step < end - start) {
      step = end - start;
    }

    auto *sliceGb = GcNew<GcBytes>(std::move(sliceData));
    Slot result = Slot::Bytes(sliceGb);
    CurrentStack().PopBack();  // pop step
    CurrentStack().PopBack();  // pop end
    CurrentStack().PopBack();  // pop start
    CurrentStack().PopBack();  // pop entity
    CurrentStack().EmplaceBack(std::move(result));
    LOG_D << "Bytes slice: [" << start << ":" << end << ":" << step << "]";
    return;
  }

  if (entitySlot.Type() == SlotObject) {
    // List slicing with step. The guard covers the whole read: the length
    // probe and the src iteration must observe a stable vector, or a
    // concurrent append's realloc invalidates src mid-slice (use-after-poison).
    ContainerGuard containerGuard(*this);
    Object *listObj = static_cast<Object *>(entitySlot.GetPtr());
    ssize_t listLen = 0;

    if (listObj->listData != nullptr) {
      listLen = static_cast<ssize_t>(listObj->listData->Len());
    }

    // Compute start with Python semantics
    ssize_t start;
    if (startSlot.Type() == SlotInt) {
      start = startSlot.GetInt();
      if (start < 0) {
        start += listLen;
      }
    } else {
      start = step > 0 ? 0 : listLen - 1;
    }
    if (step > 0) {
      if (start < 0) {
        start = 0;
      }
      if (start > listLen) {
        start = listLen;
      }
    } else {
      if (start < -1) {
        start = -1;
      }
      if (start >= listLen) {
        start = listLen - 1;
      }
    }

    // Compute end with Python semantics
    ssize_t end;
    if (endSlot.Type() == SlotInt) {
      end = endSlot.GetInt();
      if (end < 0) {
        end += listLen;
      }
    } else {
      end = step > 0 ? listLen : -1;
    }
    if (step > 0) {
      if (end < 0) {
        end = 0;
      }
      if (end > listLen) {
        end = listLen;
      }
    } else {
      if (end < -1) {
        end = -1;
      }
      if (end > listLen) {
        end = listLen;
      }
    }

    // Clamp |step| to the span width: an extreme step wraps i past the
    // range on the first increment (signed overflow) and then indexes far
    // outside the storage. Stepping by at most the span width yields the
    // same element sequence with no overflow.
    if (step > 0 && start < end && step > end - start) {
      step = end - start;
    } else if (step < 0 && start > end && step < end - start) {
      step = end - start;
    }

    // The slice reads every element it copies: tracked containers fire one
    // read event per produced element, keyed by its source index (the
    // notify callbacks run before the copy, so a mutating observer cannot
    // reshape the storage under the copy loop).
    if (listObj->listData != nullptr) {
      if (listObj->listData->intMode) {
        listObj->listData->FlushIntElements();
      }
      if (step > 0 && start < end) {
        for (ssize_t i = start; i < end; i += step) {
          NotifyContainerRead(listObj, Slot::Int(i));
        }
      } else if (step < 0 && start > end) {
        for (ssize_t i = start; i > end; i += step) {
          NotifyContainerRead(listObj, Slot::Int(i));
        }
      }
    }

    // Create new list object for slice result
    Object *sliceObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(sliceObj));
    auto &gc = GcCollector::instance();
    gc.AddTempRoot(reinterpret_cast<GcHeader *>(sliceObj));
    sliceObj->className = "list";
    sliceObj->classCodeIndex = 0;
    List *sliceData = GcNew<List>();
    sliceObj->SetListData(sliceData);

    if (listObj->listData != nullptr) {
      if (listObj->listData->intMode) {
        auto &src = listObj->listData->intElements;
        if (step == 1 && start < end) {
          sliceData->intElements.assign(src.begin() + start, src.begin() + end);
        } else if (step > 0 && start < end) {
          sliceData->intElements.reserve(static_cast<size_t>((end - start + step - 1) / step));
          for (ssize_t i = start; i < end; i += step) {
            sliceData->intElements.push_back(src[static_cast<size_t>(i)]);
          }
        } else if (step < 0 && start > end) {
          sliceData->intElements.reserve(static_cast<size_t>((start - end + (-step) - 1) / (-step)));
          for (ssize_t i = start; i > end; i += step) {
            sliceData->intElements.push_back(src[static_cast<size_t>(i)]);
          }
        }
      } else {
        auto &src = listObj->listData->elements;
        sliceData->intMode = false;
        if (step == 1 && start < end) {
          sliceData->elements.assign(src.begin() + start, src.begin() + end);
        } else if (step > 0 && start < end) {
          sliceData->elements.reserve(static_cast<size_t>((end - start + step - 1) / step));
          for (ssize_t i = start; i < end; i += step) {
            sliceData->elements.emplace_back(src[static_cast<size_t>(i)]);
          }
        } else if (step < 0 && start > end) {
          sliceData->elements.reserve(static_cast<size_t>((start - end + (-step) - 1) / (-step)));
          for (ssize_t i = start; i > end; i += step) {
            sliceData->elements.emplace_back(src[static_cast<size_t>(i)]);
          }
        }
      }
    }

    Slot result = Slot::MakeObject(sliceObj);
    gc.RemoveTempRoot(reinterpret_cast<GcHeader *>(sliceObj));
    GcUnref(reinterpret_cast<GcHeader *>(sliceObj));

    CurrentStack().PopBack();  // pop step
    CurrentStack().PopBack();  // pop end
    CurrentStack().PopBack();  // pop start
    CurrentStack().PopBack();  // pop entity
    CurrentStack().EmplaceBack(std::move(result));
    LOG_D << "List slice: [" << start << ":" << end << ":" << step << "] = " << sliceData->Len() << " elements";
    return;
  }

  throw TypeError("expected string or list for LoadSlice, got: " + std::string(GetSlotTypeStr(entitySlot)),
                  GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
}

// Store slice to list (arr[start:end] = val)
void VM::InstStoreSlice(ssize_t offset) {
  LOG_D << "offset: " << offset;

  // Not yet implemented
  throw NotImplementedError("slice assignment not yet implemented", GetCurrentFileName(), GetCurrentLineno(),
                            GetCurrentColStart(), GetCurrentColLen());
}

// Resolve an attribute slot for method-style dispatch. Dynamic attributes
// (assigned at runtime to a name the class does not declare) live in
// obj->attrs; declared attributes live in obj->flatAttrs (InstStoreAttr
// writes declared names there without touching the attrs map, and InstNewObject
// seeds flatAttrs from the class initializer). Callers use this on the
// method-lookup-miss path, so the linear symbol scan only runs for names the
// class does not implement as methods.
const Slot *VM::FindAttrForCall(Object *obj, uint32_t attrId) {
  ContainerGuard attrsMethodGuard(*this);
  auto *foundAttr = obj->attrs.Find(attrId);
  if (foundAttr != nullptr) {
    return foundAttr;
  }
  if (obj->classCodeIndex != 0 && obj->classCodeIndex < codes_.size()) {
    const auto &classCode = codes_[obj->classCodeIndex];
    for (size_t fi = 0; fi < classCode.symInternIds.size(); ++fi) {
      if (classCode.symInternIds[fi] == attrId) {
        if (fi < obj->flatAttrs.size()) {
          return &obj->flatAttrs[fi];
        }
        break;
      }
    }
  }
  return nullptr;
}

int VM::ResolveFinalizer(Object *obj, uint32_t attrId, ssize_t &codeIndex, Object *&module, Upvalue **&upvalues,
                         PublishedIndex Code::*cacheSlot) {
  // Dynamic attribute override: a closure (or a native-handle registration)
  // assigned to the instance at runtime.
  auto *dynAttr = obj->attrs.Find(attrId);
  if (dynAttr != nullptr) {
    if (dynAttr->Type() == SlotNativeFunc) {
      return 1;
    }
    if (dynAttr->Type() == SlotFunction) {
      CallableExt *c = dynAttr->GetCallable();
      if (c != nullptr && c->codeIndex >= 0 && static_cast<size_t>(c->codeIndex) < codes_.size()) {
        codeIndex = c->codeIndex;
        module = static_cast<Object *>(c->module);
        upvalues = c->upvalues;
        return 2;
      }
    }
    return 0;
  }
  // Per-class faces, gated by the lazily resolved per-class cache: classes
  // that never declare a method-form __finalize pay one atomic load here,
  // so the per-death cost for the common (finalizer-free) shape stays at
  // one dynamic-attrs Find - exactly the pre-pipeline CallFinalizer cost.
  if (obj->classCodeIndex != 0 && obj->classCodeIndex < codes_.size()) {
    auto &classCode = codes_[obj->classCodeIndex];
    ssize_t cached = (classCode.*cacheSlot).Load();
    if (cached == -2) {
      return 0;
    }
    // Per-instance method closure first (auto-upvalue methods get a fresh
    // closure per instance, stored in flatAttrs under the method's symbol
    // slot; its upvalue array is what the callee frame needs).
    auto *symIdx = classCode.symbolIndexFlat.Find(attrId);
    if (symIdx != nullptr && static_cast<size_t>(*symIdx) < obj->flatAttrs.size()) {
      const Slot &flatSlot = obj->flatAttrs[static_cast<size_t>(*symIdx)];
      if (flatSlot.Type() == SlotFunction) {
        CallableExt *c = flatSlot.GetCallable();
        if (c != nullptr && c->codeIndex >= 0 && static_cast<size_t>(c->codeIndex) < codes_.size()) {
          if (cached == -1) {
            (classCode.*cacheSlot).Store(c->codeIndex);
          }
          codeIndex = c->codeIndex;
          module = static_cast<Object *>(c->module);
          upvalues = c->upvalues;
          return 2;
        }
      }
    }
    if (cached == -1) {
      // Resolve once from the class method table (own methods; inherited
      // methods are linked into the subclass table at link time) and cache
      // the verdict - both faces are immutable after the one-time link.
      auto *methodVal = classCode.methodTableFlat.Find(attrId);
      if (methodVal != nullptr && *methodVal < codes_.size() && codes_[*methodVal].type == CodeFunction) {
        cached = static_cast<ssize_t>(*methodVal);
        (classCode.*cacheSlot).Store(cached);
      } else {
        (classCode.*cacheSlot).Store(-2);
        return 0;
      }
    }
    // Table dispatch with the cached method index.
    const auto &methodCode = codes_[static_cast<size_t>(cached)];
    codeIndex = cached;
    upvalues = nullptr;
    // The defining module of the class that OWNS the method: module-
    // qualified references in the body resolve through that module's
    // imports (the same owner rule the inline method dispatch uses).
    size_t ownerIdx = obj->classCodeIndex;
    if (methodCode.parentClassCodeIndex != 0 && methodCode.parentClassCodeIndex < codes_.size() &&
        codes_[methodCode.parentClassCodeIndex].type == CodeClass) {
      ownerIdx = methodCode.parentClassCodeIndex;
    }
    module = nullptr;
    if (ownerIdx < codes_.size() && codes_[ownerIdx].definingModulePtr_ != 0) {
      module = reinterpret_cast<Object *>(codes_[ownerIdx].definingModulePtr_);
    }
    return 2;
  }
  return 0;
}

bool VM::ResolveEquals(Object *obj, ssize_t &codeIndex, Object *&module, Upvalue **&upvalues) {
  return ResolveFinalizer(obj, InternName("__equals"), codeIndex, module, upvalues, &Code::equalsMethodIndex_) == 2;
}

bool VM::ObjectHasEquals(Object *obj) {
  if (obj->classCodeIndex == 0 || obj->classCodeIndex >= codes_.size()) {
    return false;
  }
  if (codes_[obj->classCodeIndex].equalsMethodIndex_.Load() == -2) {
    return false;
  }
  ssize_t codeIndex = -1;
  Object *module = nullptr;
  Upvalue **upvalues = nullptr;
  return ResolveEquals(obj, codeIndex, module, upvalues);
}

bool VM::ObjectEquals(Object *lhs, Object *rhs) {
  if (lhs == rhs) {
    return true;
  }
  if (lhs->classCodeIndex == 0 || lhs->classCodeIndex >= codes_.size()) {
    return false;
  }
  // Classes without __equals answer by identity after one load of the cache.
  if (codes_[lhs->classCodeIndex].equalsMethodIndex_.Load() == -2) {
    return false;
  }
  ssize_t codeIndex = -1;
  Object *module = nullptr;
  Upvalue **upvalues = nullptr;
  if (!ResolveEquals(lhs, codeIndex, module, upvalues)) {
    return false;
  }
  // A class-declared method receives the left operand as self, exactly like
  // the inline method dispatch binds it; a closure stored on the instance
  // receives it only when its first parameter is named this.
  std::vector<Slot> callArgs;
  if (codeIndex >= 0 && static_cast<size_t>(codeIndex) < codes_.size()) {
    const auto &methodCode = codes_[static_cast<size_t>(codeIndex)];
    if (methodCode.parentClassCodeIndex != 0 || (!methodCode.argNames.empty() && methodCode.argNames[0] == "this")) {
      callArgs.push_back(Slot::MakeObject(lhs));
    }
  }
  callArgs.push_back(Slot::MakeObject(rhs));
  Slot result = CallFunctionAndReturn(static_cast<size_t>(codeIndex), module, upvalues, callArgs, Slot());
  // A non-bool result includes the void a yielded callee leaves behind: the
  // comparison cannot wait for it.
  if (result.Type() != SlotBool) {
    throw TypeError(std::string("__equals must return a bool, got ") + GetSlotTypeStr(result), GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  return result.GetBool();
}

bool VM::ValuesEqual(const Slot &lhs, const Slot &rhs) {
  if (lhs.Type() == SlotObject && rhs.Type() == SlotObject) {
    return ObjectEquals(static_cast<Object *>(lhs.GetPtr()), static_cast<Object *>(rhs.GetPtr()));
  }
  return lhs == rhs;
}

bool VM::CompareValues(const Slot &lhs, const Slot &rhs, ssize_t compareOp) {
  if ((compareOp == OpId_Equal || compareOp == OpId_NotEqual) && lhs.Type() == SlotObject && rhs.Type() == SlotObject) {
    const bool equal = ObjectEquals(static_cast<Object *>(lhs.GetPtr()), static_cast<Object *>(rhs.GetPtr()));
    return compareOp == OpId_Equal ? equal : !equal;
  }
  return CompareSlots(lhs, rhs, compareOp);
}

// Resolve the per-instance method closure that carries captured upvalues.
// A method whose body references enclosing function locals (auto-upvalue)
// is compiled with freeVarNames and gets a fresh closure per
// instance at class-init time (BuildClassInitVarsCache refuses to snapshot
// free-var methods); the closure is stored in the instance's flatAttrs under
// the method's symbol slot. The method-table dispatch paths only carry the
// code index, so without binding this closure's upvalue array the callee
// frame runs with a null upvalue array and SIGSEGVs on the first
// Load/StoreUpvalue. Checks the dynamic attrs map too, so closures re-held
// there (LazyPopulateAttrs / attr overrides) resolve identically. Returns
// nullptr when no closure with upvalues is reachable for this receiver.
CallableExt *VM::FindMethodClosureWithUpvalues(Object *obj, uint32_t methodId) {
  if (obj == nullptr || obj->classCodeIndex == 0 || obj->classCodeIndex >= codes_.size()) {
    return nullptr;
  }
  const auto &classCode = codes_[obj->classCodeIndex];
  const Slot *attrSlot = nullptr;
  Slot dynAttrCopy;
  auto *symIdx = classCode.symbolIndexFlat.Find(methodId);
  if (symIdx != nullptr && static_cast<size_t>(*symIdx) < obj->flatAttrs.size()) {
    attrSlot = &obj->flatAttrs[static_cast<size_t>(*symIdx)];
  }
  if (attrSlot == nullptr || (attrSlot->Type() != SlotFunction && attrSlot->Type() != SlotGraph)) {
    ContainerGuard dynAttrsGuard(*this);
    auto *dynAttr = obj->attrs.Find(methodId);
    if (dynAttr != nullptr && (dynAttr->Type() == SlotFunction || dynAttr->Type() == SlotGraph)) {
      dynAttrCopy = *dynAttr;  // copy out: the bucket dangles after a rehash
      attrSlot = &dynAttrCopy;
    } else {
      attrSlot = nullptr;
    }
  }
  if (attrSlot == nullptr) {
    return nullptr;
  }
  CallableExt *callable = attrSlot->GetCallable();
  if (callable == nullptr || callable->upvalues == nullptr) {
    return nullptr;
  }
  return callable;
}

// Call method on object
// Stack order: [object, methodName, args...] with args on top

}  // namespace vm
}  // namespace lang
