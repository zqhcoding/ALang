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

// Call instructions and the native-call bridge: DoCall/DoCallKw, the
// CallNative family, return/frame helpers and the whole method-call
// family, extracted verbatim from vm.cc.

#include "vm/vm.h"
#include "common/logger.h"
#include "common/spell.h"
#include "vm/core/coro/coro_internal.h"
#include "vm/core/builtin/builtin_internal.h"

#include <cmath>
#include <filesystem>
#include <vector>

namespace lang {
namespace vm {

void VM::InstDoCall(ssize_t offset) {
  auto &stack = CurrentStack();
  if (stack.Size() < 1) {
    throw RuntimeError("invalid function. stack size: " + std::to_string(stack.Size()), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto argsSize = static_cast<size_t>(offset);
  const auto &funcNameSlot = *(stack.crbegin() + argsSize);

  // Handle native C function call (SlotNativeFunc)
  if (funcNameSlot.Type() == SlotNativeFunc) {
    auto nativeFunc = reinterpret_cast<LangNativeFunc>(funcNameSlot.GetNativeFunc()->func);
    auto *apiStruct = static_cast<LangModuleApi *>(funcNameSlot.GetNativeFunc()->api);
    void *nativeData = funcNameSlot.GetNativeFunc()->data;

    // Convert stack Slots to LangSlot array
    LangSlotScopeGuard lsg;
    std::vector<LangSlot> langArgs(argsSize);
    auto argStartIndex = stack.Size() - argsSize;
    for (size_t i = 0; i < argsSize; ++i) {
      langArgs[i] = ConvertVmSlotToLangSlot(this, stack[argStartIndex + i]);
    }

    bool yielded = false;
    GateNativeCall(funcNameSlot.GetNativeFunc(), langArgs.data(), static_cast<int>(argsSize));
    Slot vmResult =
      CallNative(nativeFunc, apiStruct, nativeData, langArgs.data(), static_cast<int>(argsSize), &yielded);
    if (yielded) {
      // CallNative rewound PC; func + args stay on the stack for re-dispatch.
      return;
    }

    // Pop func + args from stack, push result
    for (size_t i = 0; i < argsSize + 1; ++i) {
      CurrentStack().PopBack();
    }
    CurrentStack().EmplaceBack(std::move(vmResult));
    return;
  }

  // Handle class instantiation via SlotClass (e.g., local = mod.ClassName; local())
  if (funcNameSlot.Type() == SlotClass || funcNameSlot.Type() == SlotNativeClass) {
    Slot classSlot = funcNameSlot;
    auto &s = CurrentStack();
    std::vector<Slot> args(argsSize);
    for (size_t i = 0; i < argsSize; ++i) {
      args[argsSize - 1 - i] = s.Back();
      s.PopBack();
    }
    s.PopBack();  // pop func slot (class)
    s.EmplaceBack(std::move(classSlot));
    for (auto &arg : args) {
      s.EmplaceBack(std::move(arg));
    }
    InstNewObject(static_cast<ssize_t>(argsSize));
    return;
  }

  if (funcNameSlot.Type() != SlotFunction && funcNameSlot.Type() != SlotGraph) {
    throw TypeError("expected callable slot, got: " + std::string(GetSlotTypeStr(funcNameSlot)), GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  const auto codeIndex = funcNameSlot.GetCallable()->codeIndex;
  CHECK_IF_FAIL(codeIndex >= 0 && static_cast<size_t>(codeIndex) < codes().size());
  const auto moduleObject = static_cast<Object *>(funcNameSlot.GetCallable()->module);
  const auto upvalues = funcNameSlot.GetCallable()->upvalues;
  const auto &callCode = codes()[codeIndex];
  LOG_D << "offset: " << offset << ", type: " << callCode.type << ", name: " << callCode.name
        << ", id: " << E().frameStack_.size() << ", arg size: " << argsSize;

  // NOTE: deliberately no moduleObject check here. The 5-instruction shape
  // accepted by TryRunRecursiveAddSub touches only local[0] and int constants
  // (symbols.size()==1, no LoadGlobal/LoadName/attr reads), so the callee's
  // defining module is unobservable and the fast path is semantics-preserving
  // whether module is null or the entry/imported module namespace. Gating on
  // moduleObject==nullptr here silently killed this path for ALL entry-module
  // functions once the entry module got a namespace object --
  // recursion/fibonacci regressed 6-7ms -> 220ms.
  if (argsSize == 1 && upvalues == nullptr) {
    Slot result;
    if (TryRunRecursiveAddSub(codeIndex, stack.Back(), result)) {
      stack.PopBack();
      stack.PopBack();
      stack.EmplaceBack(std::move(result));
      return;
    }
  }

  if (CallCode(codeIndex, argsSize, moduleObject, upvalues, nullptr)) {
    // Re-bind the caller's stack before touching it: CallCode pushed the
    // callee frame, which may have reallocated the executor's frame array -
    // a reference captured before the call would point into the freed array.
    // The callee frame is still current here, so the caller sits one below.
    auto &callerStack = E().frameStack_[E().frameDepth_ - 2].slots;
    // Move the function slot into the callee's frame to keep the closure (and
    // its upvalues array) alive for the duration of the call. Without this,
    // popping the function slot here could free a temporary closure (e.g.
    // step1(5)(10)) before the callee runs, leaving E().frame_->upvalues dangling.
    E().frame_->retainedCallable = std::move(callerStack.Back());
    callerStack.PopBack();
  }
}

Slot VM::CallNative(LangNativeFunc nativeFunc, LangModuleApi *apiStruct, void *data, LangSlot *langArgs, int argc,
                    bool *yielded) {
  *yielded = false;
  // Receiver discipline: the caller's api struct carries the per-invocation
  // receiver (kw method calls) or the module namespace (namespace-level
  // calls). Propagate that value into this thread's clone for the call and
  // restore the clone's stable value on every exit - the clone is cached for
  // the thread's lifetime, so a temporary receiver left behind would make
  // the next namespace-level call on this thread read a freed receiver or
  // hang registry state on the wrong object (the same save/restore contract
  // RunNativeFinalizer applies to this field).
  void *incomingNamespaceObj = apiStruct != nullptr ? ModuleApiState::From(apiStruct)->receiver : nullptr;
  // Parallel runtime: the shared api struct's per-call fields would race
  // across workers - use this thread's shallow clone instead (function
  // pointers and stable context pointers are shared with the original).
  apiStruct = CloneApiForThread(apiStruct);
  auto *apiState = ModuleApiState::From(apiStruct);
  void *stableNamespaceObj = apiState->receiver;
  struct NamespaceObjRestoreNative {
    ModuleApiState *state;
    void *stable;
    ~NamespaceObjRestoreNative() { state->receiver = stable; }
  } namespaceObjRestoreNative{apiState, stableNamespaceObj};
  apiState->receiver = incomingNamespaceObj;

  // Set heap_frame to current coroutine (nullptr if not in coroutine context)
  apiState->heapFrame = E().currentCoro_;
  // Set resume_context only when re-dispatching a yielded native instruction
  // coroResumingNative is set by RunCoroSlice when resuming from CORO_WAITING
  if (E().currentCoro_ != nullptr && E().currentCoro_->coroResumingNative) {
    apiState->resumeContext = E().currentCoro_->coroNativeContext.load(std::memory_order_relaxed);
    E().currentCoro_->coroResumingNative = false;
    E().currentCoro_->coroNativeContext.store(nullptr, std::memory_order_relaxed);
  } else {
    apiState->resumeContext = nullptr;
  }
  // Status-form error slot: per invocation (the thread's api clone is reused
  // across calls, so a stale pending error must never leak into this one).
  apiState->ClearPendingError();

  // Call native function. GcGuard protects GC objects referenced only by C++
  // locals inside the native function (and the returned resultSlot while it is
  // still in a local) from being swept by SweepPhase, which only sees VM roots.
  // Without it, a sweep triggered by an allocation inside the native call frees
  // such objects, then the native code writes into freed slab slots and
  // corrupts the freelist.
  GcGuard _g;
  LangSlot resultSlot;
  LOG_D << "NATIVE-CALL> CallNative native=" << (void *)nativeFunc << " argc=" << argc << CoroTag();
  try {
    resultSlot = nativeFunc(apiStruct, data, langArgs, argc);
  } catch (const Exception &) {
    LOG_D << "NATIVE-CALL< CallNative THREW native=" << (void *)nativeFunc << CoroTag();
    // Designed ALang error flow (the VM's own raises): rethrow as-is; drop a
    // mixed-mode RaiseError report raised before the throw so the boundary
    // conversion never fires twice.
    apiState->ClearPendingError();
    CleanupUnconsumedArgs(langArgs, static_cast<size_t>(argc));
    throw;
  } catch (const std::exception &e) {
    LOG_D << "NATIVE-CALL< CallNative THREW native=" << (void *)nativeFunc << CoroTag();
    // A non-ALang std exception escaping a native module must never cross
    // into the dispatch loop uncaught (it would reach std::terminate).
    // Convert it to a catchable RuntimeError at the call site's position.
    CleanupUnconsumedArgs(langArgs, static_cast<size_t>(argc));
    throw RuntimeError(std::string("native call failed: ") + e.what(), GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  } catch (...) {
    LOG_D << "NATIVE-CALL< CallNative THREW native=" << (void *)nativeFunc << CoroTag();
    // nativeFunc threw: langArgs' LangFuncRef / strdup'd strings and leftover
    // s_langSlotOwnedStrings were never consumed (cleanup below is bypassed).
    // Free them now, before ~LangSlotScopeGuard (in the caller) discards the
    // tracking sets via PopLangSlotScope - otherwise they leak.
    CleanupUnconsumedArgs(langArgs, static_cast<size_t>(argc));
    throw RuntimeError("native call failed: unknown error", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }

  LOG_D << "NATIVE-CALL< CallNative returned native=" << (void *)nativeFunc << CoroTag();

  // If CoroBlock was called (yield), rewind PC so instruction is re-dispatched
  // on resume. The caller must leave the operand stack intact (func + args).
  // parkTeardown is the authoritative yielded marker: a completion thread's
  // CoroUnblock can CAS WAITING->READY between the parking thread's WAITING
  // publication and this check, so state alone can read READY even though the
  // native call yielded. parkTeardown is armed before that publication and
  // only cleared by this thread's slice-end teardown, which runs after this
  // check.
  if (E().currentCoro_ != nullptr &&
      (E().currentCoro_->state == CORO_WAITING || E().currentCoro_->parkTeardown.load(std::memory_order_seq_cst))) {
    // String staging is ephemeral (freed at conversion) and no conversion
    // runs on the yield path: free the returned slot's staging explicitly.
    // Bytes buffers and function refs are scope registrations - the sweep
    // below releases them.
    if (resultSlot.type == LANG_SLOT_STRING) {
      FreeLangSlotString(resultSlot.value.strVal);
    }
    CleanupUnconsumedArgs(langArgs, static_cast<size_t>(argc));
    // ~LangSlotScopeGuard (in the caller) calls PopLangSlotScope()
    E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
    E().frame_->pc = E().ip_ - E().frame_->instsBase;  // Must update pc too - E().AnchorIP() uses it on resume
    E().coroYieldRequested_ = true;                    // Exit dispatch loop so pump can be called
    *yielded = true;
    return Slot::Void();
  }

  // Status-form error (RaiseError): the native function reported a
  // failure without throwing. Raise the equivalent typed exception HERE -
  // inside the VM's own frames, so no C++ exception crossed the module
  // boundary (the whole point of the status form; pure-C or
  // foreign-toolchain modules can report errors this way). Discard the
  // returned value and clean up the call scope exactly like the throw path.
  if (apiState->pendingErrorMsg != nullptr || apiState->pendingErrorTypeName != nullptr) {
    // The result is discarded without conversion: free its ephemeral string
    // staging explicitly; bytes buffers and function refs release with the
    // sweep.
    if (resultSlot.type == LANG_SLOT_STRING) {
      FreeLangSlotString(resultSlot.value.strVal);
    }
    CleanupUnconsumedArgs(langArgs, static_cast<size_t>(argc));
    RaisePendingNativeError(apiStruct);
  }

  // Convert result back to VM Slot (the conversion takes its own reference;
  // the module's object/function handout pins release with the scope sweep
  // below; string/bytes staging frees inside the conversion)
  Slot vmResult = ConvertLangSlotToVmSlot(this, resultSlot);

  CleanupUnconsumedArgs(langArgs, static_cast<size_t>(argc));
  return vmResult;
}

// Raise the api state's pending error report as a typed exception (see
// vm.h RaisePendingNativeError). Consumes the report; called only after
// the boundary has cleaned up the call scope, so throwing here leaks
// nothing.
void VM::RaisePendingNativeError(LangModuleApi *apiStruct) {
  auto *apiState = ModuleApiState::From(apiStruct);
  // Move the owned strings out before ClearPendingError empties them: the
  // borrowed pointers alias those buffers, and every report (module-raised
  // or converted from a caught ALang exception) lives in the owned storage.
  // A raw thrown value rides the payload slot; the local copy holds its
  // reference across the clear.
  Slot payload = apiState->pendingErrorPayload;
  std::string typeNameStr = std::move(apiState->pendingErrorTypeNameOwned);
  std::string msgStr = std::move(apiState->pendingErrorMsgOwned);
  auto pendingAttrs = std::move(apiState->pendingErrorAttrs);
  apiState->ClearPendingError();
  std::string filename = GetCurrentFileName();
  int lineno = GetCurrentLineno();
  int colStart = GetCurrentColStart();
  int colLen = GetCurrentColLen();
  RuntimeError err(msgStr.empty() ? "native function failed" : msgStr.c_str(), filename, lineno, colStart, colLen);
  if (!typeNameStr.empty()) {
    err.setClassName(typeNameStr);
    // Gated mode: SystemExit reported by native modules (sys.exit) is the
    // host's termination handle, exactly like the exit() intrinsic - script
    // catch blocks cannot intercept it (only finally blocks run), while the
    // uncaught path keeps the .code exit-code contract.
    if (typeNameStr == "SystemExit" && CapabilityGateEnabled()) {
      err.setUncatchable(true);
    }
  }
  if (payload.Type() != SlotInvalid) {
    // A raw thrown value rides the payload slot: the handler search keeps a
    // real value as the catchable value, exactly like the original ALang
    // throw. Absent payload = the default-constructed invalid slot, which
    // must leave the exception's void value intact (the search rebuilds the
    // typed exception info from it).
    err.setPayload(payload);
  }
  for (const auto &attr : pendingAttrs) {
    err.setExtAttr(attr.first, attr.second);
  }
  throw err;
}

Slot VM::CallNativeKw(NativeFuncExt *nativeFuncExt, const std::vector<Slot> &posArgs,
                      const std::vector<std::pair<std::string, Slot>> &kwPairs, size_t posCount, bool *yielded) {
  *yielded = false;
  const std::vector<std::string> &argNames = nativeFuncExt->argNames;
  if (argNames.empty()) {
    throw TypeError("native functions do not support keyword arguments", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  auto paramsSize = argNames.size();
  if (posCount > paramsSize) {
    throw TypeError("too many positional arguments (" + std::to_string(posCount) +
                      ") for native function (max: " + std::to_string(paramsSize) + ")",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Build reordered args in parameter order (copies - posArgs/kwPairs stay
  // intact so the caller can restore the operand stack if the native yields).
  std::vector<Slot> initArgs(paramsSize);
  for (auto &s : initArgs) {
    s = Slot::Void();
  }
  std::unordered_map<std::string, std::string> filledNames;
  for (size_t i = 0; i < posCount; ++i) {
    initArgs[i] = posArgs[i];
    filledNames[argNames[i]] = "positional";
  }
  for (auto &kw : kwPairs) {
    if (kw.first.empty()) {
      throw TypeError("invalid keyword argument name (empty string)", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    ssize_t paramIdx = -1;
    for (size_t pi = 0; pi < paramsSize; ++pi) {
      if (argNames[pi] == kw.first) {
        paramIdx = static_cast<ssize_t>(pi);
        break;
      }
    }
    if (paramIdx == -1) {
      throw TypeError("native function has no parameter named '" + kw.first + "'", GetCurrentFileName(),
                      GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    if (filledNames.count(kw.first)) {
      throw TypeError("parameter '" + kw.first + "' already provided as " + filledNames[kw.first] + " argument",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    initArgs[paramIdx] = kw.second;
    filledNames[kw.first] = "keyword";
  }

  auto nativeFunc = reinterpret_cast<LangNativeFunc>(nativeFuncExt->func);
  auto *apiStruct = static_cast<LangModuleApi *>(nativeFuncExt->api);

  // GcGuard protects initArgs (GC-referenced C++ locals, not VM roots) during
  // conversion and the native call.
  GcGuard _g;
  LangSlotScopeGuard lsg;
  GateNativeCall(nativeFuncExt, initArgs.data(), initArgs.size());
  std::vector<LangSlot> langArgs(paramsSize);
  for (size_t i = 0; i < paramsSize; ++i) {
    langArgs[i] = ConvertVmSlotToLangSlot(this, initArgs[i]);
  }

  return CallNative(nativeFunc, apiStruct, nativeFuncExt->data, langArgs.data(), static_cast<int>(paramsSize), yielded);
}

// Call function with keyword args. offset = (posCount << 20) | kwPairCount
// Stack layout: [func_slot, posArg0..posArgN-1, kwNameStr0, kwVal0, kwNameStr1, kwVal1, ...]
void VM::InstDoCallKw(ssize_t offset) {
  auto posCount = static_cast<size_t>(offset >> 20);
  auto kwPairCount = static_cast<size_t>(offset & 0xFFFFF);
  auto &stack = CurrentStack();
  auto totalSlotsOnStack = posCount + kwPairCount * 2 + 1;  // func + pos args + kw pairs
  if (stack.Size() < totalSlotsOnStack) {
    throw RuntimeError("invalid keyword call. stack size: " + std::to_string(stack.Size()), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Pop keyword pairs from stack (kwNameStr, kwValue)
  std::vector<std::pair<std::string, Slot>> kwPairs(kwPairCount);
  for (size_t i = kwPairCount; i > 0; --i) {
    kwPairs[i - 1].second = stack.Back();
    stack.PopBack();  // kwValue
    const Slot &kwNameSlot = stack.Back();
    kwPairs[i - 1].first = kwNameSlot.GetString()->c_str();
    stack.PopBack();  // kwNameStr
  }

  // Pop positional args from stack
  std::vector<Slot> posArgs(posCount);
  for (size_t i = posCount; i > 0; --i) {
    posArgs[i - 1] = stack.Back();
    stack.PopBack();
  }

  // Pop function slot
  const Slot funcSlot = stack.Back();
  stack.PopBack();

  // Handle class instantiation via SlotClass
  if (funcSlot.Type() == SlotClass) {
    const auto &classCode = codes_[funcSlot.GetCallable()->codeIndex];
    auto paramsSize = classCode.argNames.size();
    std::vector<Slot> initArgs(paramsSize);
    for (auto &s : initArgs) {
      s = Slot::Void();
    }
    // Fill positional args
    std::vector<char> filled(paramsSize, 0);
    for (size_t i = 0; i < posCount && i < paramsSize; ++i) {
      initArgs[i] = std::move(posArgs[i]);
      filled[i] = 1;
    }
    // Fill keyword args by name
    std::unordered_map<std::string, std::string> filledNames;
    for (size_t i = 0; i < posCount && i < paramsSize; ++i) {
      filledNames[classCode.argNames[i]] = "positional";
    }
    for (auto &kw : kwPairs) {
      if (kw.first.empty()) {
        throw TypeError("invalid keyword argument name (empty string)", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      ssize_t paramIdx = -1;
      for (size_t pi = 0; pi < classCode.argNames.size(); ++pi) {
        if (classCode.argNames[pi] == kw.first) {
          paramIdx = static_cast<ssize_t>(pi);
          break;
        }
      }
      if (paramIdx == -1) {
        throw AttributeError("class '" + classCode.name + "' has no attribute named '" + kw.first + "'",
                             GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      if (filledNames.count(kw.first)) {
        throw TypeError("attribute '" + kw.first + "' already provided as " + filledNames[kw.first] + " argument",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      initArgs[paramIdx] = std::move(kw.second);
      filled[paramIdx] = 1;
      filledNames[kw.first] = "keyword";
    }
    // Unspecified attributes stay VOID here: InstNewObject's constants
    // fallback fills their declared defaults, and the void slots tell its
    // accessor-setter pass which values are user-provided (constructor
    // arguments go through the setter; declared defaults write the backing
    // slot directly).
    // Push class slot + reordered args, delegate to InstNewObject
    stack.EmplaceBack(funcSlot);
    for (auto &arg : initArgs) {
      stack.EmplaceBack(std::move(arg));
    }
    InstNewObject(static_cast<ssize_t>(paramsSize));
    return;
  }

  // Handle native function call with keyword args (parameter names must have
  // been registered with parameter names). Absent optional params are filled
  // with Void slots so the native can detect them by type/argc.
  if (funcSlot.Type() == SlotNativeFunc) {
    auto *nativeFuncExt = funcSlot.GetNativeFunc();
    bool yielded = false;
    GateNativeCall(nativeFuncExt, posArgs.data(), posArgs.size());
    Slot vmResult = CallNativeKw(nativeFuncExt, posArgs, kwPairs, posCount, &yielded);
    if (yielded) {
      // CallNative rewound PC; restore the original stack layout so the
      // instruction re-dispatches identically on resume. Name slots were
      // popped already - recreate them from the copied strings.
      stack.EmplaceBack(funcSlot);
      for (auto &arg : posArgs) {
        stack.EmplaceBack(std::move(arg));
      }
      for (auto &kw : kwPairs) {
        stack.EmplaceBack(Slot::InternedString(InternString(kw.first.c_str())));
        stack.EmplaceBack(std::move(kw.second));
      }
      return;
    }

    // Push result (func + args were already popped above).
    CurrentStack().EmplaceBack(std::move(vmResult));
    return;
  }

  if (funcSlot.Type() != SlotFunction && funcSlot.Type() != SlotGraph) {
    throw TypeError("expected callable slot, got: " + std::string(GetSlotTypeStr(funcSlot)), GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  const auto codeIndex = funcSlot.GetCallable()->codeIndex;
  CHECK_IF_FAIL(codeIndex >= 0 && static_cast<size_t>(codeIndex) < codes_.size());
  const auto moduleObject = static_cast<Object *>(funcSlot.GetCallable()->module);
  const auto upvalues = funcSlot.GetCallable()->upvalues;
  const auto &callCode = codes_[codeIndex];
  auto paramsSize = callCode.argNames.size();

  if (posCount > paramsSize) {
    throw TypeError("too many positional arguments (" + std::to_string(posCount) + ") for function '" + callCode.name +
                      "' (max: " + std::to_string(paramsSize) + ")",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Build reordered args by parameter order
  std::vector<Slot> reorderedArgs(paramsSize);
  std::unordered_map<std::string, std::string> filledNames;
  // Fill positional args
  for (size_t i = 0; i < posCount; ++i) {
    reorderedArgs[i] = std::move(posArgs[i]);
    filledNames[callCode.argNames[i]] = "positional";
  }
  // Fill keyword args by name
  for (auto &kw : kwPairs) {
    if (kw.first.empty()) {
      throw TypeError("invalid keyword argument name (empty string)", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    ssize_t paramIdx = -1;
    for (size_t pi = 0; pi < callCode.argNames.size(); ++pi) {
      if (callCode.argNames[pi] == kw.first) {
        paramIdx = static_cast<ssize_t>(pi);
        break;
      }
    }
    if (paramIdx == -1) {
      throw TypeError("function '" + callCode.name + "' has no parameter named '" + kw.first + "'",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    if (filledNames.count(kw.first)) {
      throw TypeError("parameter '" + kw.first + "' already provided as " + filledNames[kw.first] + " argument",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    reorderedArgs[paramIdx] = std::move(kw.second);
    filledNames[kw.first] = "keyword";
  }
  // Fill defaults for unfilled slots
  for (size_t i = 0; i < paramsSize; ++i) {
    if (!filledNames.count(callCode.argNames[i])) {
      const auto &def = callCode.argDefaults[i];
      if (HasArgDefault(def)) {
        reorderedArgs[i] = ConvertConstType(def);
      } else {
        throw TypeError("missing required argument '" + callCode.argNames[i] + "' for function '" + callCode.name + "'",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
    }
  }

  // Push reordered args onto stack and call
  for (auto &arg : reorderedArgs) {
    stack.EmplaceBack(std::move(arg));
  }
  // The func slot was popped above; pass it as the anchor so a generator
  // target pops only the args and keeps the closure alive.
  Slot closureAnchor = funcSlot;
  if (CallCode(codeIndex, paramsSize, moduleObject, upvalues, &closureAnchor)) {
    // CallCode consumed the args; no func slot to pop (we already popped it)
  }
}

// Forward declaration for LazyPopulateAttrs (defined later in the file but used by len() path).
void LazyPopulateAttrs(struct Object *obj, const struct Code &classCode);

// === Builtin helper functions (shared by intrinsics) ===

std::string VM::ReprValue(const Slot &val, int depth) {
  // Self-referencing containers recurse forever without a cap; the rendering
  // truncates at the same depth bound the print path uses.
  if (depth >= 10) {
    return "<...>";
  }
  switch (val.Type()) {
    case SlotVoid:
      return "void";
    case SlotBool:
      return val.GetBool() ? "true" : "false";
    case SlotInt:
      return std::to_string(val.GetInt());
    case SlotFloat: {
      double d = val.GetFloat();
      if (std::isnan(d)) {
        return "nan";
      }
      if (std::isinf(d)) {
        return std::signbit(d) ? "-inf" : "inf";
      }
      // Shortest round-trip (shared with str/fstr): the old fixed-6-decimals
      // trim collapsed repr(1.0000001) to "1" and disagreed with str().
      return FloatToShortest(d);
    }
    case SlotString: {
      // repr: strings are shown in double quotes, with embedded quotes and
      // backslashes escaped so the output is a valid re-parseable literal
      // (repr('a"b') -> "\"a\\\"b\"" which round-trips to 'a"b'). Every
      // non-printable codepoint escapes too - C0/DEL as \xNN, C1 controls as
      // \uXXXX - and raw invalid UTF-8 bytes escape byte-wise as \xNN, so
      // repr output always round-trips through the literal parser. The walk
      // is length-aware: embedded NULs must not truncate the repr.
      std::string s = "\"";
      const GcString *gs = val.GetString();
      const std::string_view sv(gs->data.data(), gs->data.size());
      size_t i = 0;
      while (i < sv.size()) {
        const unsigned char ch = static_cast<unsigned char>(sv[i]);
        switch (ch) {
          case '"':
            s += "\\\"";
            ++i;
            continue;
          case '\\':
            s += "\\\\";
            ++i;
            continue;
          case '\n':
            s += "\\n";
            ++i;
            continue;
          case '\t':
            s += "\\t";
            ++i;
            continue;
          case '\r':
            s += "\\r";
            ++i;
            continue;
          default:
            break;
        }
        // Decode one codepoint (maximal valid UTF-8 sequence at i); bytes
        // that do not begin a valid sequence escape as single \xNN units.
        uint32_t cp = 0;
        int seqLen = 1;
        if (!DecodeUtf8Sequence(sv.data() + i, sv.size() - i, &cp, &seqLen)) {
          char buf[8];
          snprintf(buf, sizeof(buf), "\\x%02x", ch);
          s += buf;
          ++i;
          continue;
        }
        const bool printable = (cp >= 0x20 && cp <= 0x7E) || cp >= 0xA0;
        if (printable) {
          s.append(sv.substr(i, static_cast<size_t>(seqLen)));
        } else if (cp < 0x20 || cp == 0x7F) {
          char buf[8];
          snprintf(buf, sizeof(buf), "\\x%02x", cp);
          s += buf;
        } else {
          // C1 controls (U+0080-U+009F): the only decoded non-printables
          // left below 0xA0.
          char buf[8];
          snprintf(buf, sizeof(buf), "\\u%04x", cp);
          s += buf;
        }
        i += static_cast<size_t>(seqLen);
      }
      s += "\"";
      return s;
    }
    case SlotBytes: {
      return "<bytes>";
    }
    case SlotObject: {
      Object *o = val.GetObject();
      if (o->listData != nullptr) {
        std::string s = "[";
        List *arr = o->listData;
        arr->FlushIntElements();
        // repr renders every element: tracked containers fire per-element
        // read events (the string result depends on the whole content).
        NotifyContainerContentRead(o);
        for (size_t i = 0; i < arr->elements.size(); ++i) {
          if (i > 0) s += ", ";
          s += ReprValue(arr->elements[i], depth + 1);
        }
        s += "]";
        return s;
      }
      if (o->dictData != nullptr) {
        std::string s = "{";
        Dict *d = o->dictData;
        NotifyContainerContentRead(o);
        size_t i = 0;
        d->entries.ForEach([&](const Slot &key, Slot &val) {
          if (i > 0) s += ", ";
          s += ReprValue(key, depth + 1) + ": " + ReprValue(val, depth + 1);
          ++i;
        });
        s += "}";
        return s;
      }
      if (o->setData != nullptr) {
        std::string s = "{";
        Set *set = o->setData;
        NotifyContainerContentRead(o);
        size_t i = 0;
        set->members.ForEach([&](const Slot &elem) {
          if (i > 0) s += ", ";
          s += ReprValue(elem, depth + 1);
          ++i;
        });
        s += "}";
        return s;
      }
      if (o->weakData != nullptr) {
        // No liveness query here: repr stays off the registry's shard locks.
        return "<weakref>";
      }
      if (o->weakContainerData != nullptr) {
        return "<" + o->className + ">";
      }
      return "<" + o->className + " object>";
    }
    case SlotException: {
      ExceptionInfo *info = val.GetException();
      return "<" + info->className + ">";
    }
    default:
      return "<" + std::string(GetSlotTypeStr(val)) + ">";
  }
}

bool VM::IsTruthy(const Slot &val) {
  switch (val.Type()) {
    case SlotVoid:
      return false;
    case SlotBool:
      return val.GetBool();
    case SlotInt:
      return val.GetInt() != 0;
    case SlotFloat:
      return val.GetFloat() != 0.0;
    case SlotString: {
      GcString *gs = val.GetString();
      return gs != nullptr && gs->ByteLen() > 0;
    }
    case SlotBytes: {
      GcBytes *bb = val.GetBytes();
      return bb != nullptr && bb->ByteLen() > 0;
    }
    case SlotPtr:
      return val.GetPtr() != nullptr;
    default:
      return true;
  }
}

bool VM::HasObjectAttr(Object *obj, const char *attrName) {
  if (obj == nullptr) return false;
  uint32_t attrId = nameIntern_.Intern(std::string(attrName));
  // Intern completed above, so the container lock is never nested inside the
  // intern lock here (the reverse order exists on guarded ToString paths).
  ContainerGuard containerGuard(*this);
  // Declared attributes resolve from flatAttrs: the flat slot is the
  // authoritative value, void included (a declared attribute exists until
  // delattr), and a delattr'd slot holds no value. The attrs hash only
  // mirrors declared names as of the last populate, so it never decides
  // existence for a declared name.
  if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() && !obj->flatAttrs.empty()) {
    auto &classCode = codes_[obj->classCodeIndex];
    for (size_t fi = 0; fi < classCode.symInternIds.size() && fi < obj->flatAttrs.size(); ++fi) {
      if (classCode.symInternIds[fi] == attrId) {
        return obj->flatAttrs[fi].Type() != SlotInvalid;
      }
    }
  }
  auto *slot = obj->attrs.Find(attrId);
  if (slot != nullptr && slot->Type() != SlotInvalid) {
    return true;
  }
  // Method surface: an attribute read falls back to the class method table
  // (own plus runtime-linked inherited entries), so the existence probe must
  // answer from the same storage or reflection disagrees with access --
  // cross-module inherited methods are runtime-linked and never become
  // instance attribute slots.
  if (IsClassMethod(obj, attrId)) {
    return true;
  }
  return false;
}

bool VM::IsClassMethod(Object *obj, uint32_t methodId) {
  if (obj == nullptr || obj->classCodeIndex == 0 || obj->classCodeIndex >= codes_.size()) {
    return false;
  }
  auto *mv = codes_[obj->classCodeIndex].methodTableFlat.Find(methodId);
  return mv != nullptr && *mv < codes_.size() && (codes_[*mv].type == CodeFunction || codes_[*mv].type == CodeGraph);
}

bool VM::FindClassMethodValue(Object *obj, uint32_t methodId, Slot &out) {
  if (!IsClassMethod(obj, methodId)) {
    return false;
  }
  size_t methodCodeIndex = *codes_[obj->classCodeIndex].methodTableFlat.Find(methodId);
  size_t methodOwner = codes_[methodCodeIndex].parentClassCodeIndex;
  Object *mModule = nullptr;
  if (methodOwner != 0 && methodOwner < codes_.size() && codes_[methodOwner].type == CodeClass &&
      codes_[methodOwner].definingModulePtr_ != 0) {
    mModule = reinterpret_cast<Object *>(codes_[methodOwner].definingModulePtr_);
  } else {
    mModule = E().frame_->moduleObject;
  }
  auto *callable = new CallableExt();
  callable->codeIndex = methodCodeIndex;
  callable->module = mModule;
  callable->upvalues = nullptr;
  out = Slot::Function(callable);
  return true;
}

bool VM::FindObjectAttr(Object *obj, const char *attrName, Slot &out) {
  if (obj == nullptr) return false;
  std::string name(attrName);
  uint32_t attrId = nameIntern_.Intern(name);
  // Guard the whole lookup: a concurrent dynamic-attr Insert on the same
  // shared object can Rehash between the flatAttrs scan and the Find.
  ContainerGuard containerGuard(*this);
  // Declared attributes resolve from flatAttrs first: the flat slot is the
  // authoritative value, void included (an `attr = void` store reads back as
  // void here too). A delattr'd declared slot holds no value and returns
  // absent; the attrs hash never backs a declared name (its declared-name
  // entries are a populate-time mirror and may predate the latest store).
  if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() && !obj->flatAttrs.empty()) {
    auto &classCode = codes_[obj->classCodeIndex];
    for (size_t fi = 0; fi < classCode.symInternIds.size() && fi < obj->flatAttrs.size(); ++fi) {
      if (classCode.symInternIds[fi] == attrId) {
        const Slot &flatVal = obj->flatAttrs[fi];
        if (flatVal.Type() == SlotInvalid) {
          return false;
        }
        out = flatVal;
        return true;
      }
    }
  }
  auto *slot = obj->attrs.Find(attrId);
  if (slot != nullptr && slot->Type() != SlotInvalid) {
    out = *slot;
    return true;
  }
  // Method surface: own, compile-merged same-module inherited and
  // runtime-linked cross-module inherited methods all resolve through the
  // flat method table (cross-module methods never become instance attribute
  // slots - no clone at construction). getattr must answer from the same
  // surface the dot read and hasattr use, or reflection disagrees with
  // access for an inherited method.
  return FindClassMethodValue(obj, attrId, out);
}

void VM::SetObjectAttr(Object *obj, const char *attrName, const Slot &val) {
  if (obj == nullptr) return;
  std::string name(attrName);
  uint32_t attrId = nameIntern_.Intern(name);
  // Property accessor dispatch (setattr builtin + the native Set route):
  // the setter intercepts before any storage path; a getter-only property
  // rejects the write instead of silently creating a dynamic attribute.
  {
    uint32_t getSlotFlat = 0;
    uint32_t setSlotFlat = 0;
    const int accFlags = PropertyAccessorLookup(obj, attrId, getSlotFlat, setSlotFlat);
    if ((accFlags & 2) != 0) {
      std::vector<Slot> args;
      args.emplace_back(Slot::MakeObject(obj));
      args.emplace_back(val);
      CallPropertyAccessor(obj, setSlotFlat, std::move(args));
      return;
    }
    if ((accFlags & 1) != 0) {
      throw AttributeError("property '" + name +
                             "' is read-only: it declares a getter but no setter (assignment rejected, no dynamic "
                             "attribute is created)",
                           GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }
  // Same wrap/probe discipline as the attribute store instruction: a
  // declared-weak attr wraps the value into a holder (no strong edge, no
  // insertion probe); every other store runs the cycle insertion probe
  // (ins-check AL_GC_STATS token, no-op unless set).
  const bool isWeakAttr = WeakAttrOn(obj, attrId);
  Slot weakWrap;
  const Slot *storeVal = &val;
  if (isWeakAttr) {
    weakWrap = WeakAttrWrap(val);
    storeVal = &weakWrap;
  } else {
    CycleInsertionCheck(reinterpret_cast<GcHeader *>(obj), val);
  }
  // Guard the mutation: two workers inserting dynamic attrs on the same
  // shared object race MaybeGrow/Rehash - without the lock one insert can
  // land in the old bucket array or drop a concurrent entry (the
  // unsynchronized-map contract puts exclusion at this access layer).
  ContainerGuard containerGuard(*this);
  // Try flatAttrs first: declared names are authoritative in flatAttrs, so
  // both store shapes must keep the slot current (the note matters on the
  // flat path too - the cycle collector reads it to mark the instance a
  // reclamation candidate).
  if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() && !obj->flatAttrs.empty()) {
    auto &classCode = codes_[obj->classCodeIndex];
    for (size_t fi = 0; fi < classCode.symInternIds.size() && fi < obj->flatAttrs.size(); ++fi) {
      if (classCode.symInternIds[fi] == attrId) {
        obj->flatAttrs[fi] = *storeVal;
        obj->NoteAttrValue(*storeVal);
        return;
      }
    }
  }
  obj->attrs.Insert(attrId, *storeVal);
  obj->NoteAttrValue(*storeVal);
}

bool VM::DelObjectAttr(Object *obj, const char *attrName) {
  if (obj == nullptr) return false;
  std::string name(attrName);
  uint32_t attrId = nameIntern_.Intern(name);
  // Accessor names cannot be deleted: the hidden method closures on the
  // instance and the getter/setter contract stay intact.
  {
    uint32_t getSlotFlat = 0;
    uint32_t setSlotFlat = 0;
    if (PropertyAccessorLookup(obj, attrId, getSlotFlat, setSlotFlat) != 0) {
      throw TypeError("cannot delete property accessor '" + name + "'", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
  }
  // Same exclusion as SetObjectAttr: the Find-then-write below must not
  // interleave with a concurrent Insert's Rehash on the shared object.
  ContainerGuard containerGuard(*this);
  // flatAttrs is the primary storage for class instances; remove there first.
  if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() && !obj->flatAttrs.empty()) {
    auto &classCode = codes_[obj->classCodeIndex];
    for (size_t fi = 0; fi < classCode.symInternIds.size() && fi < obj->flatAttrs.size(); ++fi) {
      if (classCode.symInternIds[fi] == attrId) {
        obj->flatAttrs[fi] = Slot();  // Default-constructed slot is SlotInvalid
        auto *slot = obj->attrs.Find(attrId);
        if (slot != nullptr) {
          *slot = Slot();
        }
        return true;
      }
    }
  }
  auto *slot = obj->attrs.Find(attrId);
  if (slot != nullptr) {
    *slot = Slot();  // Default-constructed slot is SlotInvalid
    return true;
  }
  return false;
}

Slot VM::CallSlotFunction(const Slot &funcSlot, const std::vector<Slot> &args) {
  if (funcSlot.Type() == SlotIntrinsic) {
    // InstCallIntrin expects the intrinsic slot pushed first, then the args
    // on top (matching the compiler's LoadIntrin + arg pushes layout).
    CurrentStack().EmplaceBack(funcSlot);
    for (const auto &arg : args) {
      CurrentStack().EmplaceBack(arg);
    }
    InstCallIntrin(static_cast<ssize_t>(args.size()));
    Slot result = CurrentStack().Back();
    CurrentStack().PopBack();
    return result;
  } else if (funcSlot.Type() == SlotNativeFunc) {
    std::vector<LangSlot> langArgs(args.size());
    for (size_t i = 0; i < args.size(); ++i) {
      langArgs[i] = ConvertVmSlotToLangSlot(this, args[i]);
    }
    bool yielded = false;
    NativeFuncExt *nf = funcSlot.GetNativeFunc();
    GateNativeCall(nf, args.data(), args.size());
    LangModuleApi *api = reinterpret_cast<LangModuleApi *>(nf->api);
    LangNativeFunc nativeFunc = reinterpret_cast<LangNativeFunc>(nf->func);
    Slot result = CallNative(nativeFunc, api, nf->data, langArgs.data(), static_cast<int>(langArgs.size()), &yielded);
    return result;
  } else if (funcSlot.Type() == SlotFunction) {
    CallableExt *callable = funcSlot.GetCallable();
    if (callable == nullptr || callable->codeIndex < 0 || static_cast<size_t>(callable->codeIndex) >= codes_.size()) {
      throw RuntimeError("invalid function callback", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    return CallFunctionAndReturn(static_cast<size_t>(callable->codeIndex), static_cast<Object *>(callable->module),
                                 callable->upvalues, args, funcSlot);
  }
  throw TypeError("map/filter callback must be a function", GetCurrentFileName(), GetCurrentLineno(),
                  GetCurrentColStart(), GetCurrentColLen());
}

void VM::InstReturnVal(ssize_t offset) {
  if (E().frameStack_.size() < 1) {
    throw RuntimeError("no frame left, can not return anymore.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }

  // Trace hook: "return" event - fires at every return point
  if (traceActive_) {
    Slot retVal;
    if (offset == 0 && !CurrentStack().Empty()) {
      retVal = CurrentStack().Back();
    } else {
      retVal = Slot::Void();
    }
    CallTraceHook("return", retVal);
  }

  // Module-level return (E().frameDepth_ == 1): no parent frame to pass value to.
  // The dispatch loop's module_check handler will break out of the inner loop
  // when pc >= instsCount. Set pc to instsCount so that a return in the middle
  // of the bytecode (e.g. inside a try/catch body) correctly stops execution.
  if (E().frameDepth_ == 1) {
    E().frame_->pc = E().frame_->instsCount;
    E().moduleReturnedFlag_ = true;
    return;
  }

  // Self-recursive return: unwind return stack instead of frame teardown
  if (E().frame_->returnStack && !E().frame_->returnStack->empty()) {
    if (offset != 0) {
      // Implicit void return - push void slot for InstPopTop
      Slot voidSlot;
      voidSlot = Slot::Void();
      CurrentStack().EmplaceBack(std::move(voidSlot));
    }
    // Decode returnStack entry: bit 63 = saved flag, lower bits = PC
    size_t retEntry = E().frame_->returnStack->back();
    E().frame_->returnStack->pop_back();
    // The finishing recursive invocation reused this frame's vars storage;
    // its open upvalues alias those slots. Close them BEFORE the saved vars
    // are restored (and before the caller level keeps executing over the
    // same storage): the finishing level's closures keep that level's
    // values, and the restored level binds fresh open upvalues when it
    // creates closures later.
    if (E().openUpvalues_ != nullptr) {
      CloseUpvaluesForFrame(E().frame_);
    }
    if (retEntry >> 63) {
      for (size_t i = 0; i < E().frame_->numVars; ++i) {
        E().frame_->vars[E().frame_->numVars - 1 - i] = std::move(E().frame_->savedVars->back());
        E().frame_->savedVars->pop_back();
      }
    }
    E().frame_->pc = retEntry & ((1ULL << 63) - 1);
    E().AnchorIP();
    return;
  }

  const auto &returnCode = codes_[E().frame_->code];
  if (offset == 0 && returnCode.type == CodeFunction && returnCode.returnType.empty() && !CurrentStack().Empty()) {
    Slot slot = std::move(CurrentStack().Back());
    // All function returns can take the fast path - no reference conversion needed with upvalues
    auto &prevFrame = E().frameStack_[E().frameDepth_ - 2];
    prevFrame.slots.EmplaceBack(std::move(slot));
    if (E().openUpvalues_ != nullptr) {
      CloseUpvaluesForFrame(E().frame_);
    }
    PopFrame();
    E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
    E().AnchorIP();
    return;
  }
  LOG_D << "offset: " << offset << ", return from function, name: " << code().name << ", id: " << (E().frameDepth_ - 1)
        << ", value: " << (CurrentStack().Empty() ? "<null>" : ToString(CurrentStack().Back()))
        << ", stack size: " << CurrentStack().Size();

  if (offset == 0) {
    // If explicit return value, move the value into previous frame stack.
    // Guard against an empty operand stack: Back() would read one Slot below
    // the buffer (heap corruption - release builds crash later with "double
    // free or corruption", ASAN flags a heap-buffer-overflow).
    if (CurrentStack().Empty()) {
      throw RuntimeError("return with no value on stack", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    Slot slot = std::move(CurrentStack().Back());

    // Check return type if function has type annotation. Same strictness as
    // the parameter path (ValidateElementValue): containers are matched by
    // their data pointer, user classes by the class chain - the bare slot-tag
    // compare let a class instance pass a `list`/`set`/`dict` annotation
    // (both map to SlotObject) and skipped unknown base names entirely.
    // Class names are not legal in return annotations today, so the class
    // branch is unreachable, but sharing the validator keeps the two paths
    // from drifting again. Return annotations carry no element parameters,
    // so only the base kind is checked.
    if (!code().returnType.empty()) {
      TypeAnnotation returnAnn;
      returnAnn.baseType = code().returnType;
      std::string got;
      if (!ValidateElementValue(slot, returnAnn, &got)) {
        throw TypeError("return type mismatch, function '" + code().name + "' expects '" + code().returnType +
                          "' but got '" + got + "'.",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
    }
    auto &prevFrame = E().frameStack_[E().frameDepth_ - 2];
    prevFrame.slots.EmplaceBack(std::move(slot));
  } else {
    // Implicit return (compiler appended).
    // Check that void return is allowed if function has type annotation
    if (!code().returnType.empty()) {
      SlotType expectedType = GetSlotTypeFromName(code().returnType);
      if (expectedType != SlotVoid && expectedType != SlotInvalid) {
        throw TypeError(
          "function '" + code().name + "' with return type '" + code().returnType + "' must return a value.",
          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
    }
    // Set a void slot for later pop top instruction.
    Slot voidSlot;
    voidSlot = Slot::Void();
    auto &prevFrame = E().frameStack_[E().frameDepth_ - 2];
    prevFrame.slots.EmplaceBack(std::move(voidSlot));
  }

  // If call a graph.
  FinishGraph(E().frameStack_[E().frameDepth_ - 1]);

  const bool returningFromModule = E().frame_->type == CodeModule;

  // Pop the current frame.
  if (E().openUpvalues_ != nullptr) {
    CloseUpvaluesForFrame(E().frame_);
  }
  PopFrame();

  // Only module returns need the dispatch loop's module-exit path.
  // Regular function returns already re-anchor E().ip_ to the caller.
  E().moduleReturnedFlag_ = returningFromModule;

  E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
  E().AnchorIP();
}

// Grow the current frame's vars array to cover slotIdx. Growing reallocates
// the storage, which would leave open upvalues pointing at the old slots:
// close them first (they freeze their values; closures created afterwards
// bind fresh open upvalues). Compiled frames are pre-sized to their symbol
// pool, so only eval/exec paths hit the growth branch.
void VM::GrowFrameVars(size_t slotIdx) {
  auto &vars = LocalVars();
  if (slotIdx < vars.size()) {
    return;
  }
  if (E().openUpvalues_ != nullptr) {
    CloseUpvaluesForFrame(E().frame_);
  }
  vars.resize(slotIdx + 1);
}

// Binds one closure upvalue from its compile-time record. Returns the
// retained Upvalue, or nullptr when the record cannot be honored and the
// caller falls back to a name search (records are absent for eval/exec
// code; an EnclosingUpvalue record needs the executing frame's own upvalue
// array, which class-init frames without bound class upvalues lack).
Upvalue *VM::BindUpvalueFromSource(const compiler::CaptureSource &src) {
  if (src.kind == compiler::CaptureSourceKind::EnclosingLocal) {
    const size_t slotIdx = static_cast<size_t>(src.index);
    GrowFrameVars(slotIdx);
    Upvalue *uv = FindOrCreateOpenUpvalue(&LocalVars()[slotIdx]);
    uv->retain();
    return uv;
  }
  if (src.kind == compiler::CaptureSourceKind::EnclosingUpvalue) {
    Frame *frame = E().frame_;
    if (frame->upvalues == nullptr) {
      return nullptr;
    }
    const auto &frameFreeVars = codes_[frame->code].freeVarNames;
    if (static_cast<size_t>(src.index) >= frameFreeVars.size()) {
      return nullptr;
    }
    Upvalue *uv = frame->upvalues[src.index];
    uv->retain();
    return uv;
  }
  if (src.kind == compiler::CaptureSourceKind::EnclosingSelf) {
    // A closure defined directly inside a nested function reads that
    // function's own name. The value is the closure running in the executing
    // frame, so the binding is a fresh closed cell and the enclosing closure
    // never carries its own binding for it.
    const Slot &running = E().frame_->retainedCallable;
    if (running.Type() != SlotFunction || running.GetCallable() == nullptr) {
      return nullptr;
    }
    Upvalue *uv = upvaluePool_.NewUpvalue();
    uv->stackPtr = nullptr;
    uv->heapValue = running;
    uv->closeState.store(kUvClosed, std::memory_order_release);
    uv->next = nullptr;
    uv->retain();
    return uv;
  }
  return nullptr;
}

// Name-based binding (the fallback for records that cannot be honored):
// the current frame's slot by name, then the frame's own upvalues, then a
// parent-frame search. Returns the retained Upvalue or nullptr.
Upvalue *VM::BindUpvalueByName(const std::string &freeVarName) {
  // 1. Try current frame's vars (allow SlotInvalid for forward-referenced sibling symbols)
  ssize_t localSlotIdx = -1;
  auto symIdxIter = codes_[E().frame_->code].symbolIndex.find(freeVarName);
  if (symIdxIter != codes_[E().frame_->code].symbolIndex.end()) {
    localSlotIdx = symIdxIter->second;
  } else {
    // A block-scoped binding whose block ended is erased from symbolIndex
    // after the block, but its slot stays alive in `symbols`. A closure
    // created while the block was open must still capture that slot, so
    // scan the pool for names missing from the map.
    const auto &poolSymbols = codes_[E().frame_->code].symbols;
    for (size_t si = 0; si < poolSymbols.size(); ++si) {
      if (poolSymbols[si] == freeVarName) {
        localSlotIdx = static_cast<ssize_t>(si);
        break;
      }
    }
  }
  if (localSlotIdx >= 0 && static_cast<size_t>(localSlotIdx) < LocalVars().size()) {
    Upvalue *uv = FindOrCreateOpenUpvalue(&LocalVars()[static_cast<size_t>(localSlotIdx)]);
    uv->retain();
    return uv;
  }

  // 2. Check current frame's own upvalues (transitive free var - share parent's Upvalue)
  if (E().frame_->upvalues != nullptr) {
    const auto &frameFreeVars = codes_[E().frame_->code].freeVarNames;
    for (size_t j = 0; j < frameFreeVars.size(); ++j) {
      if (frameFreeVars[j] == freeVarName) {
        E().frame_->upvalues[j]->retain();
        return E().frame_->upvalues[j];
      }
    }
  }

  // 3. Search parent frames via FindLoadedName
  bool foundInFrameVars = false;
  Slot *foundSlot = FindLoadedName(freeVarName, &foundInFrameVars);
  if (foundSlot != nullptr) {
    if (foundInFrameVars) {
      // Frame var slot: stable while the frame is alive, closed on pop
      // by CloseUpvaluesForFrame - the live-alias open upvalue path.
      Upvalue *uv = FindOrCreateOpenUpvalue(foundSlot);
      uv->retain();
      return uv;
    }
    // Non-frame storage (module/object attrs bucket slot, names-map
    // entry): Rehash/Erase/frame-pop invalidates the pointer, so the
    // capture snapshots into a shared cell upvalue instead of holding
    // a bucket-internal pointer (use-after-free on later access).
    Upvalue *uv = FindOrCreateCellUpvalue(FindNameId(freeVarName), *foundSlot);
    uv->retain();
    return uv;
  }
  return nullptr;
}

// Binds the full upvalue array for a closure over `func` from its
// compile-time records. See vm.h for the contract.
Upvalue **VM::BindClosureUpvalues(const compiler::Code &func) {
  if (func.freeVarNames.empty()) {
    return nullptr;
  }
  bool hasStaticSource = false;
  for (const auto &src : func.freeVarSources) {
    if (src.kind != compiler::CaptureSourceKind::RuntimeLookup) {
      hasStaticSource = true;
      break;
    }
  }
  if (!hasStaticSource && E().frame_->type == CodeModule) {
    return nullptr;
  }
  size_t numUpvalues = func.freeVarNames.size();
  Upvalue **upvaluePtrs = upvaluePool_.NewUpvaluePtrArray(numUpvalues);
  for (size_t i = 0; i < numUpvalues; ++i) {
    Upvalue *bound = nullptr;
    if (i < func.freeVarSources.size()) {
      bound = BindUpvalueFromSource(func.freeVarSources[i]);
    }
    if (bound == nullptr) {
      bound = BindUpvalueByName(func.freeVarNames[i]);
    }
    if (bound == nullptr) {
      // Free the partially-filled array and release upvalues already
      // retained to avoid a leak on the error path.
      for (size_t k = 0; k < i; ++k) {
        if (upvaluePtrs[k] != nullptr) {
          upvaluePtrs[k]->release();
        }
      }
      delete[] upvaluePtrs;
      throw NameError("free variable '" + func.freeVarNames[i] + "' not found", GetCurrentFileName(),
                      GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    upvaluePtrs[i] = bound;
  }
  return upvaluePtrs;
}

// Make a function object slot and push into the stack.
// Usually, a StoreName instruction is followed, to bind a function name.
void VM::InstDefineFunc(ssize_t offset) {
  const auto &func = codes()[offset];
  LOG_D << "offset: " << offset << ", function: " << func.name;
  Slot funcSlot;

  // Fast path: methods/functions with no free variables and no upvalues can be
  // shared across all calls. Cache the CallableExt on the method Code so class
  // instantiation does not re-allocate one per instance (hot path: class_instantiate
  // creates Init/GetX/GetY closures for every object otherwise). The first
  // worker to get there publishes the entry; it stays published until the VM
  // is destroyed, so a worker that loads it can retain it without racing a
  // release. A later closure built for another module (the module body ran
  // again under a new namespace) serves only the slot its builder pushes.
  const bool cacheable = func.freeVarNames.empty();
  if (cacheable) {
    Code &funcCodeMut = const_cast<Code &>(func);
    Object *frameModule = E().frame_->moduleObject;
    auto *cached = static_cast<CallableExt *>(funcCodeMut.cachedPlainMethodClosure.Load());
    if (cached == nullptr) {
      auto *built = new CallableExt();  // the initial refcount is the pushed slot's
      built->codeIndex = offset;
      built->module = frameModule;
      built->upvalues = nullptr;
      if (funcCodeMut.cachedPlainMethodClosure.Publish(built)) {
        built->retain();  // the cache's own ref
      }
      cached = built;
    } else if (cached->module != frameModule) {
      auto *built = new CallableExt();
      built->codeIndex = offset;
      built->module = frameModule;
      built->upvalues = nullptr;
      cached = built;
    } else {
      cached->retain();
    }
    funcSlot = Slot::Function(cached);
    CurrentStack().EmplaceBack(std::move(funcSlot));
    return;
  }

  funcSlot = Slot::Function(new CallableExt());
  funcSlot.GetCallable()->codeIndex = offset;
  funcSlot.GetCallable()->module = E().frame_->moduleObject;
  funcSlot.GetCallable()->upvalues = nullptr;

  if (!func.freeVarNames.empty()) {
    // A module frame binds no upvalues for runtime-lookup names: module
    // globals resolve through the namespace at runtime. Block-scoped module
    // bindings (per-iteration loop elements, block-owned names) carry
    // EnclosingLocal records and DO bind: the closure aliases the module
    // frame slot, which the loop's back-edge closes per iteration.
    Upvalue **upvaluePtrs = BindClosureUpvalues(func);
    if (upvaluePtrs != nullptr) {
      funcSlot.GetCallable()->upvalues = upvaluePtrs;
      funcSlot.GetCallable()->upvalueCount = static_cast<int>(func.freeVarNames.size());
    }
  }
  CurrentStack().EmplaceBack(std::move(funcSlot));
}

// Make a graph object slot and push into the stack.
// Usually, a StoreName instruction is followed, to bind a graph name.
void VM::InstDefineGraph(ssize_t offset) {
  const auto &graph = codes()[offset];
  LOG_D << "offset: " << offset << ", graph: " << graph.name;
  Slot graphSlot;
  graphSlot = Slot::Graph(new CallableExt());
  graphSlot.GetCallable()->codeIndex = offset;
  graphSlot.GetCallable()->module = E().frame_->moduleObject;
  CurrentStack().EmplaceBack(std::move(graphSlot));
}

// Import and initialize module: offset packs (constIdx << 20) | pairCount
// Fused LoadModule + ImportModule into one instruction.
// 1. Load module by name from constant pool (dynamic load or registry lookup)
// 2. Pop initializer pairs from stack (pairCount * 2 slots)
// 3. Initialize module, push namespace object result onto stack
void VM::InstCallDirect(ssize_t offset) {
  const auto codeIndex = static_cast<size_t>(static_cast<uint64_t>(offset) >> 32);
  const auto argsSize = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFFFFFULL);
  const auto &callCode = codes_[codeIndex];
  if (callCode.type == CodeFunction && argsSize == callCode.argNames.size() && callCode.returnType.empty() &&
      !callCode.isGenerator) {
    auto &callerStack = CurrentStack();
    // Capture the caller's stack size as a VALUE: the reference below goes
    // stale once PushFrame reallocates the executor's frame array.
    const size_t callerStackSize = callerStack.Size();
    const auto argStartIndex = callerStackSize - argsSize;

    // Self-recursive fast path: reuse current frame, save/restore vars
    if (codeIndex == E().frame_->code) {
      // AL_RECURSION_LIMIT guard: E().frameDepth_ counts outer frames,
      // ReturnStack() counts levels of self-recursion reusing this frame.
      // Checked before the push so a caught RuntimeError unwinds intact.
      if (E().frameDepth_ + E().frame_->ReturnStack().size() >= maxFrameDepth_) {
        throw RuntimeError("maximum recursion depth exceeded (limit " + std::to_string(maxFrameDepth_) + ")",
                           GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      // Self-recursive call - fire "call" trace event before resetting frame
      if (traceActive_) {
        E().lastTraceLineno_ = 0;
        CallTraceHook("call", Slot::String(InternString(callCode.name.c_str())));
      }
      // Bit 63: 1 = vars saved, 0 = tail call (no save needed)
      bool isTailCall =
        (E().ip_ < E().ipEnd_ && (E().ip_->inst == Inst_ReturnVal || E().ip_->inst == Inst_LoadLocalReturn ||
                                  E().ip_->inst == Inst_BinaryAddReturn));
      // The recursive invocation reuses this frame's vars storage. Open
      // upvalues alias those slots (closures created at this level bound
      // them), so the reset below - and the deeper frame's writes to the
      // same slots - would surface through those closures: every closure
      // would read the LAST frame's local, and a level that never assigns
      // the name would surface the reset's uninitialized slot as a
      // NameError. Close them first: each closure keeps the value its
      // creating level wrote, and bindings created inside the recursive
      // invocation bind fresh open upvalues over the same storage, closed
      // by the reuse-frame return path below. Closing is a no-op for the
      // common shape (no closures created before the recursive call).
      if (E().openUpvalues_ != nullptr) {
        CloseUpvaluesForFrame(E().frame_);
      }
      if (isTailCall) {
        E().frame_->ReturnStack().push_back(E().frame_->pc);
      } else {
        E().frame_->ReturnStack().push_back(E().frame_->pc | (1ULL << 63));
        for (size_t i = 0; i < E().frame_->numVars; ++i) {
          E().frame_->SavedVars().emplace_back(std::move(E().frame_->vars[i]));
        }
        for (size_t i = E().frame_->numArgs; i < E().frame_->numVars; ++i) {
          E().frame_->vars[i] = Slot();
        }
      }
      if (argsSize > callerStackSize) {
        // Same underflow contract as the pushed-frame path below: the
        // arg-pop index must never wrap below the caller's buffer.
        const char *callerNm = CodeNameForDump(E().frame_->code);
        std::fprintf(stderr,
                     "[CALL-UNDERFLOW] callee=%s code=%zu argsSize=%zu callerStackSize=%zu callerPc=%zu caller=%s "
                     "depth=%zu (self-recursive)\n",
                     callCode.name.c_str(), codeIndex, argsSize, callerStackSize, static_cast<size_t>(E().frame_->pc),
                     callerNm != nullptr ? callerNm : "?", E().frameDepth_);
        std::fflush(stderr);
        abort();
      }
      for (size_t i = 0; i < argsSize; ++i) {
        E().frame_->vars[i] = std::move(callerStack[argStartIndex + i]);
      }
      callerStack.Resize(argStartIndex);
      E().frame_->pc = 0;
      E().AnchorIP();
      return;
    }

    Object *callerModuleObject = E().frame_->moduleObject;
    // PushFrame may reallocate the executor's frame array: re-derive the
    // caller's stack afterwards (the caller frame sits one below the callee).
    E().frame_ = PushFrame(codeIndex);
    auto &callerStackAfterPush = E().frameStack_[E().frameDepth_ - 2].slots;
    E().frame_->moduleObject = callerModuleObject;
    // Trace hook: "call" event for direct function call
    if (traceActive_) {
      E().lastTraceLineno_ = 0;  // Reset so first line in callee triggers "line" event
      CallTraceHook("call", Slot::String(InternString(callCode.name.c_str())));
    }
    if (argsSize > callerStackSize) {
      // The caller's operand stack holds fewer slots than this call pops:
      // argStartIndex underflowed (it wrapped below the buffer). This is
      // always a VM bug - a stack-depth contract violation upstream of the
      // call - and the silent underflow both corrupts memory before the
      // buffer and makes the trailing Resize allocate from a garbage size.
      // Bust here with the call site's identity instead.
      const char *callerNm = CodeNameForDump(E().frameStack_[E().frameDepth_ - 2].code);
      std::fprintf(stderr,
                   "[CALL-UNDERFLOW] callee=%s code=%zu argsSize=%zu callerStackSize=%zu callerPc=%zu caller=%s "
                   "depth=%zu\n",
                   callCode.name.c_str(), codeIndex, argsSize, callerStackSize,
                   static_cast<size_t>(E().frameStack_[E().frameDepth_ - 2].pc), callerNm != nullptr ? callerNm : "?",
                   E().frameDepth_);
      std::fflush(stderr);
      abort();
    }
    for (size_t i = 0; i < argsSize; ++i) {
      E().frame_->vars[i] = std::move(callerStackAfterPush[argStartIndex + i]);
    }
    callerStackAfterPush.Resize(argStartIndex);
    E().AnchorIP();
    return;
  }
  // Direct self-call: the callee code is the caller's own code, so the
  // running frame carries the callee's closure identity. Hand both the
  // upvalue array and a retained copy of the callable to CallCode - a frame
  // pushed without them cannot read captured variables (LoadUpvalue busts)
  // and a generator target would lose its closure anchor. CallCode anchors
  // whatever identity it is handed onto the callee frame, so any other
  // callee reaching this fallback (defaults, a return-type annotation) takes
  // none: the caller's closure belongs to the caller's code. A generator
  // target still receives the anchor below - the generator branch consumes
  // it as the suspended frame's closure, and a null anchor there would pop a
  // phantom func slot from below the args, which the direct-call stack
  // layout never carries.
  const bool isSelfCall = codeIndex == E().frame_->code;
  Upvalue **callerUpvalues = E().frame_->upvalues;
  Slot callerCallable;
  if (isSelfCall || callCode.isGenerator) {
    callerCallable = E().frame_->retainedCallable;
  }
  CallCode(codeIndex, argsSize, E().frame_->moduleObject, callerUpvalues,
           callerCallable.Type() != SlotInvalid ? &callerCallable : nullptr);
}

void VM::InstCallDirectLocalConstSub(ssize_t offset) {
  const auto packed = static_cast<uint64_t>(offset);
  const auto codeIndex = static_cast<size_t>(packed >> 32);
  const auto localIndex = static_cast<size_t>((packed >> 16) & 0xFFFFULL);
  const auto constIndex = static_cast<size_t>(packed & 0xFFFFULL);
  const auto &local = LocalVars()[localIndex];
  if (local.Type() == SlotInvalid) {
    const auto &name = LocalSyms()[localIndex];
    throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[constIndex];
  Slot arg;
  if (local.Type() == SlotInt && cons.type == ConstType_int) {
    arg = Slot::Int(SubWrap64(local.GetInt(), cons.value.int_));
  } else if (local.Type() == SlotFloat && cons.type == ConstType_float) {
    arg = Slot::Float(local.GetFloat() - cons.value.float_);
  } else if (local.Type() == SlotInt && cons.type == ConstType_float) {
    arg = Slot::Float(static_cast<double>(local.GetInt()) - cons.value.float_);
  } else if (local.Type() == SlotFloat && cons.type == ConstType_int) {
    arg = Slot::Float(local.GetFloat() - static_cast<double>(cons.value.int_));
  } else {
    throw TypeError("only support int or float direct call subtraction argument, but got {" +
                      std::string(GetSlotTypeStr(local)) + ", " + lexer::ToStr(static_cast<LtId>(cons.type)) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Generator self-call: a generator call must build a fresh generator
  // object, never run the body inline on the reused frame. Route through
  // CallCode's generator branch with the caller's closure identity.
  if (codes_[codeIndex].isGenerator) {
    Upvalue **callerUpvalues = E().frame_->upvalues;
    Slot callerCallable = E().frame_->retainedCallable;
    Object *callerModuleObject = E().frame_->moduleObject;
    CurrentStack().EmplaceBack(std::move(arg));
    CallCode(codeIndex, 1, callerModuleObject, callerUpvalues, &callerCallable);
    return;
  }

  // Self-recursive fast path: reuse frame, save/restore vars
  if (codeIndex == E().frame_->code) {
    // AL_RECURSION_LIMIT guard: E().frameDepth_ counts outer frames,
    // ReturnStack() counts levels of self-recursion reusing this frame.
    // Checked before the push so a caught RuntimeError unwinds intact.
    if (E().frameDepth_ + E().frame_->ReturnStack().size() >= maxFrameDepth_) {
      throw RuntimeError("maximum recursion depth exceeded (limit " + std::to_string(maxFrameDepth_) + ")",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    if (traceActive_) {
      E().lastTraceLineno_ = 0;
      CallTraceHook("call", Slot::String(InternString(codes_[codeIndex].name.c_str())));
    }
    // Bit 63: 1 = vars saved, 0 = tail call (no save needed)
    bool isTailCall =
      (E().ip_ < E().ipEnd_ && (E().ip_->inst == Inst_ReturnVal || E().ip_->inst == Inst_LoadLocalReturn ||
                                E().ip_->inst == Inst_BinaryAddReturn));
    // The recursive invocation reuses this frame's vars storage, and the
    // open upvalues bound by closures created at this level alias those
    // slots. Close them before the deeper invocation writes the storage:
    // each closure keeps the value its creating level wrote, and the
    // reuse-frame return path closes the upvalues of the inner level.
    if (E().openUpvalues_ != nullptr) {
      CloseUpvaluesForFrame(E().frame_);
    }
    if (isTailCall) {
      E().frame_->ReturnStack().push_back(E().frame_->pc);
    } else {
      E().frame_->ReturnStack().push_back(E().frame_->pc | (1ULL << 63));
      for (size_t i = 0; i < E().frame_->numVars; ++i) {
        E().frame_->SavedVars().emplace_back(std::move(E().frame_->vars[i]));
      }
      for (size_t i = 1; i < E().frame_->numVars; ++i) {
        E().frame_->vars[i] = Slot();
      }
    }
    E().frame_->vars[0] = std::move(arg);
    E().frame_->pc = 0;
    E().AnchorIP();
    return;
  }

  Object *callerModuleObject = E().frame_->moduleObject;
  Upvalue **callerUpvalues = E().frame_->upvalues;
  Slot callerCallable = E().frame_->retainedCallable;
  E().frame_ = PushFrame(codeIndex);
  E().frame_->moduleObject = callerModuleObject;
  E().frame_->upvalues = callerUpvalues;
  E().frame_->retainedCallable = std::move(callerCallable);
  E().frame_->vars[0] = arg;
  E().AnchorIP();
}

// Define a class - similar to DefineFunc but for class definitions
void VM::InstCallMethod(ssize_t offset) {
  LOG_D << "offset: " << offset;
  // Arg counts arrive from bytecode operands (directly or via the Imm/Kw
  // fallbacks). Cap at the 24-bit arg-count width used across the VM's call
  // instructions: larger values can never sit on a real operand stack, and an
  // unbounded range makes new[] overflow when multiplied by sizeof(Slot)
  // (-Walloc-size-larger-than under LTO).
  if (offset < 0 || offset > 0xFFFFFF) {
    throw RuntimeError("invalid argument count for CallMethod", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  size_t argsSize = static_cast<size_t>(offset);

  if (CurrentStack().Size() < argsSize + 2) {
    throw RuntimeError("not enough slots for CallMethod. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Stack: [object, methodName, arg1, arg2, ...] with last arg on top
  // Find object and method name slots (below arguments)
  const auto &objSlot = *(CurrentStack().rbegin() + argsSize + 1);
  const auto &methodNameSlot = *(CurrentStack().rbegin() + argsSize);

  if (objSlot.Type() != SlotObject && objSlot.Type() != SlotClass && objSlot.Type() != SlotString &&
      objSlot.Type() != SlotBytes) {
    // Coroutine handle method dispatch (c.wait([timeoutMs])).
    if (objSlot.Tag() == Slot::kTagCoro) {
      HeapFrame *coroHf = static_cast<HeapFrame *>(objSlot.GetPtr());
      if (coroHf == nullptr) {
        throw RuntimeError("invalid coroutine handle", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                           GetCurrentColLen());
      }
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleCoroMethod(coroHf, methodName, argsView);
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    if (objSlot.Type() == SlotException) {
      // Internal VM errors reach .al catch handlers as a raw SlotException
      // (the landing pad binds E().thrownValue_ unchanged). Attribute reads
      // (.message/.lineno/...) already handle this shape; method dispatch
      // must too, or the mandatory `e.toString()` inside a catch handler
      // throws a TypeError that REPLACES the original error - observed as
      // workers dying before their waitGroup.done() and a silent join hang.
      auto *ex = objSlot.GetException();
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      if (methodName != "toString" && methodName != "traceback") {
        throw TypeError("exception has no method '" + methodName + "' (use .message/.toString())", GetCurrentFileName(),
                        GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      std::string s;
      if (ex != nullptr) {
        if (methodName == "traceback") {
          // e.traceback(): the captured ALang call chain in the uncaught-
          // report format; empty when no chain was recorded.
          s = RenderAlangStackFrames(ex->stack);
        } else {
          s += ex->filename;
          s += ':';
          s += std::to_string(ex->lineno);
          s += ':';
          s += std::to_string(ex->colStart);
          s += ": ";
          if (ExceptionStrIncludesClassName(ex)) {
            s += ex->className;
            s += ": ";
          }
          s += ex->message;
        }
      } else {
        s = "<null exception>";
      }
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(Slot::InternedString(stringPool_.Intern(s)));
      return;
    }
    if (CoroTraceEnabled()) {
      std::fprintf(
        stderr, "[COROTRACE] callmethod-typeerr coro=%p id=%llu type=%s method=%.40s\n", (void *)E().currentCoro_,
        (unsigned long long)(E().currentCoro_ != nullptr ? E().currentCoro_->logCoroId : 0), GetSlotTypeStr(objSlot),
        methodNameSlot.Type() == SlotString && methodNameSlot.GetString() != nullptr
          ? methodNameSlot.GetString()->c_str()
          : "?");
    }
    throw TypeError("expected object or string slot for CallMethod, got: " + std::string(GetSlotTypeStr(objSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // String method dispatch
  if (objSlot.Type() == SlotString) {
    const std::string &methodName = methodNameSlot.GetString()->c_str() ? methodNameSlot.GetString()->c_str() : "";
    const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
    SlotArgsView argsView(argsBase, argsSize);
    Slot result = HandleStringMethod(objSlot.GetString(), methodName, argsView);
    for (size_t i = 0; i < argsSize + 2; ++i) {
      CurrentStack().PopBack();
    }
    CurrentStack().EmplaceBack(std::move(result));
    return;
  }

  // Bytes method dispatch
  if (objSlot.Type() == SlotBytes) {
    const std::string &methodName = methodNameSlot.GetString()->c_str() ? methodNameSlot.GetString()->c_str() : "";
    const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
    SlotArgsView argsView(argsBase, argsSize);
    Slot result = HandleBytesMethod(objSlot.GetBytes(), methodName, argsView);
    for (size_t i = 0; i < argsSize + 2; ++i) {
      CurrentStack().PopBack();
    }
    CurrentStack().EmplaceBack(std::move(result));
    return;
  }

  // List method dispatch
  if (objSlot.Type() == SlotObject) {
    Object *obj = static_cast<Object *>(objSlot.GetPtr());
    if (obj->generatorHf != nullptr) {
      // Generator object: next()/iter() dispatch (before class method lookup,
      // generator objects carry no class).
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleGeneratorMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    if (obj->mutexData != nullptr) {
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      bool parked = false;
      Slot result = HandleMutexMethod(obj, methodName, argsView, &parked);
      if (parked) {
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        return;
      }
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    if (obj->atomicData != nullptr) {
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleAtomicMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    if (obj->scopeData != nullptr) {
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      bool parked = false;
      Slot result = HandleScopeMethod(obj, methodName, argsView, &parked);
      if (parked) {
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        return;
      }
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    if (obj->chanData != nullptr) {
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      bool parked = false;
      Slot result = HandleChannelMethod(obj, methodName, argsView, &parked);
      if (parked) {
        // CoroBlock parked the coroutine: rewind so the instruction
        // re-dispatches on resume (same pattern as the waitGroup wait).
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        return;
      }
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    if (obj->listData != nullptr) {
      ContainerGuard containerGuard(*this);
      const char *methodStr = methodNameSlot.GetString()->c_str();
      if (methodStr) {
        if (argsSize >= 1 && methodStr == CachedMethodName(0)) {
          Slot &arg = CurrentStack()[CurrentStack().Size() - argsSize];
          // ins-check (AL_GC_STATS token, no-op unless set): same contract as
          // HandleListMethod's append.
          CycleInsertionCheck(reinterpret_cast<GcHeader *>(obj), arg);
          if (obj->listData->intMode) {
            if (arg.IsInt()) {
              obj->listData->intElements.push_back(arg.GetInt());
            } else {
              obj->listData->FlushIntElements();
              obj->listData->elements.push_back(arg);
            }
          } else {
            obj->listData->elements.push_back(arg);
          }
          NotifyContainerWrite(obj, "append", Slot::Int(obj->listData->Len() - 1), arg, Slot::Void());
          for (size_t i = 0; i < argsSize + 2; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(Slot::MakeObject(obj));
          return;
        }
        if (argsSize == 0 && methodStr == CachedMethodName(1)) {
          List *arr = obj->listData;
          if (arr->intMode) {
            if (arr->intElements.empty()) {
              throw IndexError("list.pop() on empty list", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
            }
            Slot result = Slot::Int(arr->intElements.back());
            arr->intElements.pop_back();
            // A removal write carries the removed element as its value.
            NotifyContainerWrite(obj, "pop", Slot::Int(arr->Len()), result, Slot::Void(), true);
            for (size_t i = 0; i < argsSize + 2; ++i) {
              CurrentStack().PopBack();
            }
            CurrentStack().EmplaceBack(std::move(result));
            return;
          }
          auto &elements = obj->listData->elements;
          if (elements.empty()) {
            throw IndexError("list.pop() on empty list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                             GetCurrentColLen());
          }
          Slot result = std::move(elements.back());
          elements.pop_back();
          // A removal write carries the removed element as its value.
          NotifyContainerWrite(obj, "pop", Slot::Int(arr->Len()), result, Slot::Void(), true);
          for (size_t i = 0; i < argsSize + 2; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(std::move(result));
          return;
        }
      }
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleListMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // Dict method dispatch
    if (obj->dictData != nullptr) {
      ContainerGuard containerGuard(*this);
      const char *methodStr = methodNameSlot.GetString()->c_str();
      if (methodStr) {
        if (argsSize >= 1 && methodStr == CachedMethodName(3)) {
          bool found = obj->dictData->entries.Contains(CurrentStack()[CurrentStack().Size() - argsSize]);
          NotifyContainerRead(obj, CurrentStack()[CurrentStack().Size() - argsSize]);
          for (size_t i = 0; i < argsSize + 2; ++i) {
            CurrentStack().PopBack();
          }
          Slot result;
          result = Slot::Bool(found);
          CurrentStack().EmplaceBack(std::move(result));
          return;
        }
        if (argsSize >= 1 && methodStr == CachedMethodName(4)) {
          Slot *found = obj->dictData->entries.Find(CurrentStack()[CurrentStack().Size() - argsSize]);
          if (found == nullptr) {
            Slot result;
            if (argsSize >= 2) {
              result = CurrentStack().Back();
            } else {
              result = Slot::Void();
            }
            NotifyContainerRead(obj, CurrentStack()[CurrentStack().Size() - argsSize]);
            for (size_t i = 0; i < argsSize + 2; ++i) {
              CurrentStack().PopBack();
            }
            CurrentStack().EmplaceBack(std::move(result));
            return;
          }
          Slot valueCopy = *found;  // copy before the pops (temp-container refs)
          NotifyContainerElementRead(obj, CurrentStack()[CurrentStack().Size() - argsSize], valueCopy);
          for (size_t i = 0; i < argsSize + 2; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(std::move(valueCopy));
          return;
        }
      }
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleDictMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // Set method dispatch (pointer-comparison fast paths)
    if (obj->setData != nullptr) {
      ContainerGuard containerGuard(*this);
      const char *methodStr = methodNameSlot.GetString()->c_str();
      if (methodStr) {
        if (argsSize >= 1 && methodStr == CachedMethodName(2)) {
          if (!IsLegalContainerKey(CurrentStack()[CurrentStack().Size() - argsSize])) {
            throw TypeError(
              "set element must be a hashable value type (int, float, bool, str, bytes) or a class instance, not a "
              "container, got: " +
                std::string(GetSlotTypeStr(CurrentStack()[CurrentStack().Size() - argsSize])),
              GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
          // A set holds each element once: an add of an element that is
          // already a member changes nothing and raises no event.
          bool inserted = obj->setData->members.Insert(CurrentStack()[CurrentStack().Size() - argsSize]);
          if (inserted) {
            NotifyContainerWrite(obj, "add", CurrentStack()[CurrentStack().Size() - argsSize],
                                 CurrentStack()[CurrentStack().Size() - argsSize], Slot::Void());
          }
          for (size_t i = 0; i < argsSize + 2; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(Slot::MakeObject(obj));
          return;
        }
        if (argsSize >= 1 && methodStr == CachedMethodName(3)) {
          bool found = obj->setData->members.Contains(CurrentStack()[CurrentStack().Size() - argsSize]);
          NotifyContainerRead(obj, CurrentStack()[CurrentStack().Size() - argsSize]);
          for (size_t i = 0; i < argsSize + 2; ++i) {
            CurrentStack().PopBack();
          }
          Slot result;
          result = Slot::Bool(found);
          result = Slot::Bool(found);
          CurrentStack().EmplaceBack(std::move(result));
          return;
        }
      }
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleSetMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // WeakRef method dispatch (get()).
    if (obj->weakData != nullptr) {
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleWeakRefMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // Weak-container method dispatch (put/get/has/remove/...).
    if (obj->weakContainerData != nullptr) {
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleWeakContainerMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // WaitGroup method dispatch
    if (obj->waitData != nullptr) {
      const std::string &methodName = methodNameSlot.GetString()->c_str() ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleWaitGroupMethod(obj, methodName, argsView);
      // CoroBlock was called (wg.wait() with a pending counter): rewind PC so
      // the instruction re-dispatches on resume, and leave [obj, methodName,
      // args...] untouched so the resume sees the correct layout. Mirrors the
      // InstCallIntrin CoroBlock pattern.
      // parkTeardown keeps this true if a concurrent CoroUnblock already
      // flipped the state to READY (see the CallNative yield check).
      if (E().currentCoro_ != nullptr &&
          (E().currentCoro_->state == CORO_WAITING || E().currentCoro_->parkTeardown.load(std::memory_order_seq_cst))) {
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        E().coroYieldRequested_ = true;
        return;
      }
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
  }

  Object *obj = objSlot.Type() == SlotObject ? static_cast<Object *>(objSlot.GetPtr()) : nullptr;
  const std::string &methodName = methodNameSlot.GetString()->c_str() ? methodNameSlot.GetString()->c_str() : "";

  // Inline private access check: skip function call for public methods
  if (obj != nullptr && !methodName.empty() && methodName[0] == '_') {
    CheckPrivateAccess(obj, methodName);
  }

  // Capture caller stack before PushFrame changes CurrentStack()
  auto &callerStack = CurrentStack();

  if (obj != nullptr) {
    GcString *methodGs = methodNameSlot.GetString();
    uint32_t methodId = 0;
    auto &gsCache = E().methodNameGsCache_;
    auto *cachedId = gsCache.Find(reinterpret_cast<uint64_t>(methodGs));
    if (cachedId != nullptr) {
      methodId = *cachedId;
    } else {
      methodId = InternName(methodName);
      gsCache.Insert(reinterpret_cast<uint64_t>(methodGs), methodId);
    }
    // Guard the dispatch lookup and copy the entry out: the receiver can be
    // an instance (dynamic attrs live under the container lock) or a module
    // namespace (its attrs map is owned by the global-vars lock), so hold
    // both, in the fixed container-then-globals order every site uses.
    Slot foundAttr;
    {
      ContainerGuard containerGuard(*this);
      auto globalLock = LockGlobalVars();
      auto *found = obj->attrs.Find(methodId);
      if (found != nullptr) {
        foundAttr = *found;
      }
    }
    // A native method bound to the class of the instance dispatches like a
    // native function stored on the instance. The lookup yields nothing
    // while an ALang method of the class chain carries the name.
    if (foundAttr.Type() == SlotInvalid) {
      foundAttr = FindBoundNativeMethod(obj, methodId);
    }
    if (foundAttr.Type() != SlotInvalid && (foundAttr.Type() == SlotClass || foundAttr.Type() == SlotNativeClass)) {
      Slot classSlot = foundAttr;
      // Read args via rbegin (same pattern as other InstCallMethod paths),
      // then truncate + rebuild for InstNewObject.
      // argsSize is typically 0-3, so the vector allocation is negligible.
      std::vector<Slot> savedArgs(argsSize);
      for (size_t i = 0; i < argsSize; ++i) {
        savedArgs[i] = *(callerStack.rbegin() + argsSize - 1 - i);
      }
      callerStack.Resize(callerStack.Size() - argsSize - 2);
      callerStack.EmplaceBack(std::move(classSlot));
      for (auto &arg : savedArgs) {
        callerStack.EmplaceBack(std::move(arg));
      }
      InstNewObject(static_cast<ssize_t>(argsSize));
      return;
    }
    // Native function in module namespace
    if (foundAttr.Type() == SlotNativeFunc) {
      auto nativeFunc = reinterpret_cast<LangNativeFunc>(foundAttr.GetNativeFunc()->func);
      auto *apiStruct = static_cast<LangModuleApi *>(foundAttr.GetNativeFunc()->api);
      void *nativeData = foundAttr.GetNativeFunc()->data;
      // Capability gate + quotas before arg conversion (module-method native
      // path). The gate runs when the policy is on; the fs write-size quota
      // also applies to ungated runs, so the args render whenever either is
      // active. fs.watch expands a list argument so every root authorizes.
      if (CapabilityGateActive() || FaultActive()) {
        std::vector<std::string> gateArgs;
        gateArgs.reserve(argsSize);
        for (size_t i = 0; i < argsSize; ++i) {
          AppendGateArg(foundAttr.GetNativeFunc(), *(callerStack.rbegin() + argsSize - 1 - i), i, gateArgs);
        }
        GateNativeCallStr(foundAttr.GetNativeFunc(), gateArgs);
      }
      // Parallel runtime: per-thread clone of the shared api struct (same
      // rationale as CallNative).
      apiStruct = CloneApiForThread(apiStruct);
      auto *apiState = ModuleApiState::From(apiStruct);

      // Receiver restore scope: the receiver is a per-invocation borrow (the
      // temporary receiver of a chained call can die right after), so leaving
      // it in the thread's api clone would make the NEXT namespace-level call
      // read a freed receiver or hang its registry state on the wrong object.
      // Restore the previous value on every exit path - the same
      // save/restore discipline RunNativeFinalizer applies to this field.
      void *savedNamespaceObj = apiState->receiver;
      struct NamespaceObjRestore {
        ModuleApiState *state;
        void *saved;
        ~NamespaceObjRestore() { state->receiver = saved; }
      } namespaceObjRestore{apiState, savedNamespaceObj};

      // Set the receiver so native methods reach it through api->Receiver
      apiState->receiver = obj;
      // Set heap_frame to current coroutine (nullptr if not in coroutine context)
      apiState->heapFrame = E().currentCoro_;
      // Set resume_context only when re-dispatching a yielded native instruction
      if (E().currentCoro_ != nullptr && E().currentCoro_->coroResumingNative) {
        apiState->resumeContext = E().currentCoro_->coroNativeContext.load(std::memory_order_relaxed);
        E().currentCoro_->coroResumingNative = false;
        E().currentCoro_->coroNativeContext.store(nullptr, std::memory_order_relaxed);
      } else {
        apiState->resumeContext = nullptr;
      }
      // Status-form error slot: per invocation (the thread's api clone is
      // reused across calls, so a stale pending error must never leak).
      apiState->ClearPendingError();

      // Convert args to LangSlot array
      LangSlotScopeGuard lsg;
      std::vector<LangSlot> langArgs(argsSize);
      for (size_t i = 0; i < argsSize; ++i) {
        langArgs[i] = ConvertVmSlotToLangSlot(this, *(callerStack.rbegin() + argsSize - 1 - i));
      }

      // Call native method. GcGuard protects GC objects referenced only by
      // C++ locals inside the native function (and resultSlot while it is
      // still in a local) from being swept - SweepPhase only sees VM roots.
      GcGuard _g;
      LangSlot resultSlot;
      LOG_D << "NATIVE-CALL> CallMethod name=" << methodName << " native=" << (void *)nativeFunc << " argc=" << argsSize
            << CoroTag();
      try {
        resultSlot = nativeFunc(apiStruct, nativeData, langArgs.data(), static_cast<int>(argsSize));
      } catch (const Exception &) {
        LOG_D << "NATIVE-CALL< CallMethod THREW name=" << methodName << CoroTag();
        // Designed ALang error flow: rethrow as-is.
        CleanupUnconsumedArgs(langArgs.data(), argsSize);
        throw;
      } catch (const std::exception &e) {
        LOG_D << "NATIVE-CALL< CallMethod THREW name=" << methodName << CoroTag();
        // Convert non-ALang std exceptions to a catchable RuntimeError at
        // the call site's position - never let them reach std::terminate.
        CleanupUnconsumedArgs(langArgs.data(), argsSize);
        throw RuntimeError(std::string("native method '") + methodName + "' failed: " + e.what(), GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      } catch (...) {
        LOG_D << "NATIVE-CALL< CallMethod THREW name=" << methodName << CoroTag();
        // nativeFunc threw: langArgs' LangFuncRef / strdup'd strings and the
        // leftover s_langSlotOwnedStrings were never consumed (the cleanup
        // below is bypassed by unwinding). Free them now, while the tracking
        // sets are still intact and before ~LangSlotScopeGuard discards them -
        // otherwise they leak (e.g. streaming http.post whose chunkCb throws).
        CleanupUnconsumedArgs(langArgs.data(), argsSize);
        throw RuntimeError(std::string("native method '") + methodName + "' failed: unknown error",
                           GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      LOG_D << "NATIVE-CALL< CallMethod returned name=" << methodName << CoroTag();

      // If CoroBlock was called (yield), rewind PC so instruction is re-dispatched on resume
      // A concurrent off-thread CoroUnblock can win the WAITING->READY CAS between the
      // CoroBlockWithAbandon publication and this check, so state alone can read READY even though
      // the native call yielded. parkTeardown is armed before that publication and cleared
      // only at the slice-end teardown - it keeps this check true in that window.
      if (E().currentCoro_ != nullptr &&
          (E().currentCoro_->state == CORO_WAITING || E().currentCoro_->parkTeardown.load(std::memory_order_seq_cst))) {
        CleanupUnconsumedArgs(langArgs.data(), argsSize);
        // ~LangSlotScopeGuard calls PopLangSlotScope()
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;  // Must update pc too - E().AnchorIP() uses it on resume
        E().coroYieldRequested_ = true;                    // Exit dispatch loop so pump can be called
        return;
      }

      // Status-form error (RaiseError): raise the equivalent typed
      // exception here, inside the VM's own frames (no C++ exception
      // crossed the module boundary). Same cleanup as the throw path, and
      // the returned value is discarded.
      if (apiState->pendingErrorMsg != nullptr || apiState->pendingErrorTypeName != nullptr) {
        CleanupUnconsumedArgs(langArgs.data(), argsSize);
        RaisePendingNativeError(apiStruct);
      }

      Slot vmResult = ConvertLangSlotToVmSlot(this, resultSlot);

      CleanupUnconsumedArgs(langArgs.data(), argsSize);
      // ~LangSlotScopeGuard calls PopLangSlotScope()

      // Pop obj + methodName + args from stack, push result
      for (size_t i = 0; i < argsSize + 2; ++i) {
        callerStack.PopBack();
      }
      callerStack.EmplaceBack(std::move(vmResult));
      LOG_D << "Call native method: " << obj->className << "." << methodName;
      return;
    }
  }

  // Look up method in class definition (with inheritance chain support)
  size_t classCodeIndex = objSlot.Type() == SlotObject ? obj->classCodeIndex : objSlot.GetCallable()->codeIndex;
  const std::string &className = objSlot.Type() == SlotObject ? obj->className : codes_[classCodeIndex].name;

  // Use pre-computed method table (O(1) lookup)
  size_t methodCodeIndex = 0;
  bool foundMethod = false;

  const auto &methodTableFlat = codes_[classCodeIndex].methodTableFlat;
  uint32_t methodId = InternName(methodName);
  auto *methodVal = methodTableFlat.Find(methodId);
  if (methodVal != nullptr) {
    methodCodeIndex = *methodVal;
    foundMethod = true;
  }

  if (!foundMethod) {
    // Method-not-found fallback: an attribute holding a callable
    // value is invoked directly. User arguments map to vars[0..] - the
    // receiver is NOT injected for plain function values. Only callables
    // whose first parameter is named 'this' (bound method references on
    // class-like receivers) receive the object as vars[0].
    if (obj != nullptr) {
      // Copy the entry out under the container lock: the bucket pointer
      // FindAttrForCall returns dangles once a concurrent dynamic-attr
      // Insert on the shared receiver rehashes the map. A weak-declared
      // attr unwraps to its target like the value-read paths do; a dead
      // target leaves void, which the callable check below rejects. The
      // unwrap gate is the class's weak declaration: a user-built weakref
      // callable in an ordinary attribute is invoked as the holder (the
      // not-callable error), not silently upgraded to its target.
      Slot callableSlot;
      {
        ContainerGuard containerGuard(*this);
        auto *foundAttr = FindAttrForCall(obj, methodId);
        if (foundAttr != nullptr) {
          callableSlot = WeakAttrOn(obj, methodId) ? WeakAttrUnwrap(*foundAttr) : *foundAttr;
        }
      }
      if (callableSlot.Type() == SlotFunction || callableSlot.Type() == SlotGraph) {
        const auto callableCodeIdx = callableSlot.GetCallable()->codeIndex;
        bool injectThis = false;
        bool isGenerator = false;
        if (callableCodeIdx >= 0 && static_cast<size_t>(callableCodeIdx) < codes_.size() &&
            obj->classCodeIndex < codes_.size() && codes_[obj->classCodeIndex].type == CodeClass) {
          const auto &attrCode = codes_[static_cast<size_t>(callableCodeIdx)];
          injectThis = !attrCode.argNames.empty() && attrCode.argNames[0] == "this";
          isGenerator = callableSlot.Type() == SlotFunction && attrCode.isGenerator;
        }
        // Generator call: build the suspended generator frame instead of
        // running the body inline.
        if (isGenerator) {
          std::vector<Slot> callArgs(argsSize);
          for (size_t i = 0; i < argsSize; ++i) {
            callArgs[i] = *(callerStack.rbegin() + static_cast<ptrdiff_t>(argsSize - 1 - i));
          }
          callerStack.Resize(callerStack.Size() - argsSize - 2);  // pop args + name + obj
          auto *genCallable = callableSlot.GetCallable();
          Upvalue **genUpvalues = genCallable->upvalues;
          Object *genModule = static_cast<Object *>(genCallable->module);
          Slot genSlot = MakeGeneratorFromCall(callableCodeIdx, genModule, genUpvalues, injectThis ? obj : nullptr,
                                               std::move(callArgs), std::move(callableSlot));
          callerStack.EmplaceBack(std::move(genSlot));
          return;
        }
        const Slot callable = callableSlot;
        // PushFrame may reallocate the executor's frame array, so the
        // callerStack reference captured at function entry would dangle:
        // re-derive the caller's stack after the push (the caller frame
        // sits one below the callee that was just pushed).
        // Capture the caller's call-site position before the frame switch:
        // after PushFrame the position helpers read the callee frame.
        const int callerLineno = GetCurrentLineno();
        const int callerColStart = GetCurrentColStart();
        const int callerColLen = GetCurrentColLen();
        E().frame_ = PushFrame(callable.GetCallable()->codeIndex);
        auto &callerStackAfterPush = E().frameStack_[E().frameDepth_ - 2].slots;
        E().frame_->moduleObject = static_cast<Object *>(callable.GetCallable()->module);
        E().frame_->upvalues = callable.GetCallable()->upvalues;
        // The frame carries the called closure's identity: an own-name read
        // inside the body compiles to LoadSelf, which reads it off this
        // field. `callable` is an owning copy, so the frame takes over the
        // reference (the weak-attr unwrap above may have produced the only
        // strong copy here).
        E().frame_->retainedCallable = callable;

        if (traceActive_) {
          E().lastTraceLineno_ = 0;
          CallTraceHook("call", Slot::String(InternString(methodName.c_str())));
        }

        const size_t argBase = injectThis ? 1u : 0u;
        if (callableCodeIdx >= 0 && argsSize + argBase > codes_[static_cast<size_t>(callableCodeIdx)].argNames.size()) {
          const auto &attrCallableCode = codes_[static_cast<size_t>(callableCodeIdx)];
          throw TypeError("method '" + methodName + "' arguments size(" + std::to_string(argsSize) +
                            ") should not exceed parameters size(" +
                            std::to_string(attrCallableCode.argNames.size() - argBase) + ").",
                          GetCurrentFileName(), callerLineno, callerColStart, callerColLen);
        }
        if (injectThis) {
          E().frame_->vars[0] = objSlot;
        }
        for (size_t i = 0; i < argsSize; ++i) {
          E().frame_->vars[i + argBase] = *(callerStackAfterPush.rbegin() + argsSize - 1 - i);
        }
        // Fill default values for omitted arguments
        if (callableCodeIdx >= 0 && static_cast<size_t>(callableCodeIdx) < codes_.size()) {
          const auto &callableCode = codes_[static_cast<size_t>(callableCodeIdx)];
          size_t callableParamsSize = callableCode.argNames.size();
          for (size_t i = argsSize + argBase; i < callableParamsSize; ++i) {
            const auto &defaultVal = callableCode.argDefaults[i];
            if (!HasArgDefault(defaultVal)) {
              throw TypeError(
                "missing required argument '" + callableCode.argNames[i] + "' for " + callableCode.name + "'.",
                GetCurrentFileName(), callerLineno, callerColStart, callerColLen);
            }
            E().frame_->vars[i] = ConvertConstType(defaultVal);
          }
          ValidateParamTypes(callableCode, *E().frame_, argsSize + argBase, callerLineno, callerColStart, callerColLen);
        }

        for (size_t i = 0; i < argsSize + 2; ++i) {
          callerStackAfterPush.PopBack();
        }

        E().AnchorIP();
        LOG_D << "Call object attr callable: " << obj->className << "." << methodName;
        return;
      }
    }
    throw AttributeError(al::AppendSuggestion("class '" + className + "' has no method '" + methodName + "'",
                                              SuggestAttrName(obj, methodName)),
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Generator method call: build the suspended generator frame (vars[0] =
  // this) instead of running the body inline.
  if (codes_[methodCodeIndex].isGenerator) {
    std::vector<Slot> callArgs(argsSize);
    for (size_t i = 0; i < argsSize; ++i) {
      callArgs[i] = *(callerStack.rbegin() + static_cast<ptrdiff_t>(argsSize - 1 - i));
    }
    // Same module resolution as the inline method path below (defining
    // module, then the classDefiningModule_ map, then enclosing frames).
    Object *defModule = nullptr;
    size_t ccIdx = obj->classCodeIndex;
    if (ccIdx < codes_.size() && codes_[ccIdx].definingModulePtr_ != 0) {
      defModule = reinterpret_cast<Object *>(codes_[ccIdx].definingModulePtr_);
    } else {
      Object *foundModule = nullptr;
      {
        ContainerGuard containerGuard(*this);
        auto *modPtr = classDefiningModule_.Find(ccIdx);
        if (modPtr != nullptr) {
          foundModule = *modPtr;
        }
      }
      if (foundModule != nullptr) {
        defModule = foundModule;
      } else {
        for (int fi = static_cast<int>(E().frameDepth_) - 2; fi >= 0; --fi) {
          if (E().frameStack_[fi].moduleObject != nullptr) {
            defModule = E().frameStack_[fi].moduleObject;
            break;
          }
        }
      }
    }
    // Bind the generator method's captured upvalues from the per-instance
    // closure (same contract as the inline method path below); the generator
    // frame pins the receiver via vars[0] = this, which keeps the closure (and
    // its upvalue array) alive across suspensions.
    Upvalue **genMethodUpvalues = nullptr;
    if (!codes_[methodCodeIndex].freeVarNames.empty()) {
      CallableExt *methodClosure = FindMethodClosureWithUpvalues(obj, methodId);
      if (methodClosure == nullptr) {
        throw RuntimeError(
          "generator method '" + methodName + "' of '" + className +
            "' captures free variables but no instance "
            "closure is available (the instance must be created while the captured variable is still in scope)",
          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      genMethodUpvalues = methodClosure->upvalues;
    }
    // Anchor the method closure for the generator frame's lifetime: the frame
    // borrows the closure's upvalue array and the dispatch pops the operand
    // stack right after, so a temporary generator method would lose the
    // closure. Generators without free variables have no closure to anchor.
    Slot genMethodAnchor;
    if (genMethodUpvalues != nullptr) {
      CallableExt *anchorClosure = FindMethodClosureWithUpvalues(obj, methodId);
      if (anchorClosure != nullptr) {
        anchorClosure->retain();
        genMethodAnchor = Slot::Function(anchorClosure);
      }
    }
    Slot genSlot = MakeGeneratorFromCall(methodCodeIndex, defModule, genMethodUpvalues, obj, std::move(callArgs),
                                         std::move(genMethodAnchor));
    for (size_t i = 0; i < argsSize + 2; ++i) {
      callerStack.PopBack();
    }
    callerStack.EmplaceBack(std::move(genSlot));
    return;
  }

  // Create new frame for method call
  const auto &methodCode = codes_[methodCodeIndex];
  // Capture the caller's call-site position before the frame switch:
  // after PushFrame the position helpers read the callee frame.
  const int callerLineno = GetCurrentLineno();
  const int callerColStart = GetCurrentColStart();
  const int callerColLen = GetCurrentColLen();
  E().frame_ = PushFrame(methodCodeIndex);
  E().frame_->type = CodeFunction;
  // Bind the method's captured upvalues (auto-upvalue): methods
  // referencing enclosing function locals get a fresh per-instance closure in
  // flatAttrs; the method-table fast path only carries the code index, so the
  // array must be resolved from the receiver here (the attr-callable fallback
  // below does the same for attribute-held callables). Without the binding the
  // first Load/StoreUpvalue in the body faults on a null array.
  if (!methodCode.freeVarNames.empty()) {
    CallableExt *methodClosure = FindMethodClosureWithUpvalues(obj, methodId);
    if (methodClosure == nullptr) {
      throw RuntimeError("method '" + methodName + "' of '" + className +
                           "' captures free variables but no instance closure is "
                           "available (the instance must be created while the captured variable is still in scope)",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    methodClosure->retain();
    E().frame_->upvalues = methodClosure->upvalues;
    // Anchor the closure for the call duration (same contract as InstDoCall's
    // retainedCallable): the frame borrows the array, the retained slot keeps
    // ~CallableExt away until the frame is reused.
    E().frame_->retainedCallable = Slot::Function(methodClosure);
  }

  // Set moduleObject - prefer the class's defining module (set at definition time)
  if (objSlot.Type() == SlotClass && objSlot.GetCallable()->module != nullptr) {
    E().frame_->moduleObject = static_cast<Object *>(objSlot.GetCallable()->module);
  } else if (objSlot.Type() == SlotObject) {
    // For instance method calls, use the defining module of the class that
    // OWNS the method (the class whose symbol pool the body was compiled
    // against). For own and same-module-inherited methods that is the
    // receiver's class; for cross-module inherited methods (resolved through
    // LinkClassMethods) it is the parent's class, so module-qualified
    // references in the body resolve through the defining module's imports.
    // InstLoadGlobal offsets are compiled relative to the defining module's
    // symbol pool, so using the caller's moduleObject would resolve to wrong
    // names (the bug).
    size_t ownerIdx = obj->classCodeIndex;
    size_t methodOwner = methodCode.parentClassCodeIndex;
    if (methodOwner != 0 && methodOwner < codes_.size() && codes_[methodOwner].type == CodeClass) {
      ownerIdx = methodOwner;
    }
    if (ownerIdx < codes_.size() && codes_[ownerIdx].definingModulePtr_ != 0) {
      E().frame_->moduleObject = reinterpret_cast<Object *>(codes_[ownerIdx].definingModulePtr_);
    } else {
      Object *foundModule = nullptr;
      {
        ContainerGuard containerGuard(*this);
        auto *modPtr = classDefiningModule_.Find(ownerIdx);
        if (modPtr != nullptr) {
          foundModule = *modPtr;
        }
      }
      if (foundModule != nullptr) {
        E().frame_->moduleObject = foundModule;
      } else {
        for (int fi = static_cast<int>(E().frameDepth_) - 2; fi >= 0; --fi) {
          if (E().frameStack_[fi].moduleObject != nullptr) {
            E().frame_->moduleObject = E().frameStack_[fi].moduleObject;
            break;
          }
        }
      }
    }
  }

  // Push 'this' (the object) as first argument
  if (argsSize + 1 > methodCode.argNames.size()) {
    throw TypeError("method '" + methodName + "' arguments size(" + std::to_string(argsSize) +
                      ") should not exceed parameters size(" + std::to_string(methodCode.argNames.size() - 1) + ").",
                    GetCurrentFileName(), callerLineno, callerColStart, callerColLen);
  }
  E().frame_->vars[0] = objSlot;

  // Copy other arguments (in order from bottom)
  for (size_t i = 0; i < argsSize; ++i) {
    E().frame_->vars[i + 1] = *(callerStack.rbegin() + argsSize - 1 - i);
  }
  // Fill default values for omitted arguments
  size_t paramsSize = methodCode.argNames.size();
  for (size_t i = argsSize + 1; i < paramsSize; ++i) {
    const auto &defaultVal = methodCode.argDefaults[i];
    if (!HasArgDefault(defaultVal)) {
      throw TypeError("missing required argument '" + methodCode.argNames[i] + "' for method '" + methodName + "'",
                      GetCurrentFileName(), callerLineno, callerColStart, callerColLen);
    }
    E().frame_->vars[i] = ConvertConstType(defaultVal);
  }
  ValidateParamTypes(methodCode, *E().frame_, argsSize + 1, callerLineno, callerColStart, callerColLen);

  if (traceActive_) {
    E().lastTraceLineno_ = 0;
    CallTraceHook("call", Slot::String(InternString(methodName.c_str())));
  }

  // Restore closure for inherited methods
  // methodCode.parentClassCodeIndex tells which class this method belongs to
  size_t parentClassCodeIndex = methodCode.parentClassCodeIndex;
  if (parentClassCodeIndex != 0 && parentClassCodeIndex != classCodeIndex) {
    // Inherited method - populate frame.names from parent class symbols/constants
    // Use cached closure if available (built on first call, shared across calls)
    Code &methodCodeMut = const_cast<Code &>(methodCode);
    const Code &parentClassCode = codes_[parentClassCodeIndex];
    using ClosureMap = std::unordered_map<std::string, Slot>;
    auto *closureMap = static_cast<ClosureMap *>(methodCodeMut.cachedClosure.Load());
    if (closureMap != nullptr) {
      // Fast path: copy cached closure directly to frame names
      for (const auto &[symName, cachedSlot] : *closureMap) {
        E().frame_->Names()[symName] = cachedSlot;
      }
      LOG_D << "Restored closure from cache for " << parentClassCode.name << " with " << closureMap->size()
            << " symbols";
    } else {
      // Slow path: build closure from parent class symbols/constants, then
      // publish it. Two workers can call the same inherited method for the
      // first time at once: the first complete map is published, the other
      // build filled this frame's names and is destroyed here.
      auto *built = new ClosureMap();
      for (size_t i = 0; i < parentClassCode.symbols.size(); ++i) {
        const std::string &symName = parentClassCode.symbols[i];
        Slot slot;
        bool hasValidSlot = false;

        if (i < parentClassCode.constants.size() && parentClassCode.constants[i].type != End) {
          // Normal constant - convert to Slot (pre-converted)
          slot = ConvertConstType(parentClassCode.constants[i]);
          hasValidSlot = true;
        } else {
          // Invalid placeholder - check if it's a nested class
          // Nested classes have their own Code entry, find by name
          for (size_t c = parentClassCodeIndex + 1; c < codes_.size(); ++c) {
            if (codes_[c].type == CodeClass && codes_[c].name == symName) {
              // Found nested class - create SlotClass
              auto *callable = new CallableExt();
              callable->codeIndex = c;
              callable->module = nullptr;
              slot = Slot::Class(callable);
              hasValidSlot = true;
              LOG_D << "Found nested class " << symName << " at code index " << c;
              break;
            }
          }
        }

        if (hasValidSlot) {
          (*built)[symName] = slot;
          E().frame_->Names()[symName] = slot;
          LOG_D << "Restored closure symbol: " << symName;
        }
      }
      if (methodCodeMut.cachedClosure.Publish(built)) {
        closureMap = built;
      } else {
        delete built;
        closureMap = static_cast<ClosureMap *>(methodCodeMut.cachedClosure.Load());
      }
      LOG_D << "Built and cached closure from parent class " << parentClassCode.name << " with " << closureMap->size()
            << " symbols";
    }
  }

  // Pop object, method name, and arguments
  for (size_t i = 0; i < argsSize + 2; ++i) {
    callerStack.PopBack();
  }

  E().AnchorIP();

  LOG_D << "Call method: " << className << "." << methodName;
}

// Call method with method name from constant pool (fused: removes LoadConst dispatch + stack slot).
// Stack: [object, arg1, ..., argN] - no method name on stack. offset = (argCount << 24) | constIdx.
// Handles pointer-comparison fast paths inline to avoid vector insert overhead for hot methods.
// Falls through to InstCallMethod (with insert) for dynamic dispatch (class methods, native calls).
void VM::InstCallMethodImm(ssize_t offset) {
  LOG_D << "offset: " << offset;
  size_t argsSize = static_cast<size_t>(static_cast<uint64_t>(offset) >> 24);
  size_t methodNameIdx = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFFF);

  if (CurrentStack().Size() < argsSize + 1) {
    throw RuntimeError("not enough slots for CallMethodImm. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  auto &objSlot = *(CurrentStack().rbegin() + argsSize);
  const char *methodStr = codes_[E().frame_->code].constants[methodNameIdx].value.str;

  // Receiver sanity gate: a GC object receiver is always slab-resident, so a
  // pointer outside every carved page span is a stale or corrupted slot
  // value. Controlled abort here captures the wild value, the method name,
  // and the frame (the SIGABRT forensics chain adds the slab ops ring and
  // the VM frame) instead of faulting blind on unmapped memory somewhere
  // inside the dispatch - the captured value is the writer's fingerprint.
  if (objSlot.Type() == SlotObject) {
    void *probe = objSlot.GetPtr();
    if (probe != nullptr && !GcCollector::instance().ObjectAddrPlausible(probe)) {
      HeapFrame *hf = E().currentCoro_;
      std::fprintf(stderr, "[CALLWILD] wild receiver: obj=%p method=%s hf=%p coro=%llu\n", probe,
                   methodStr != nullptr ? methodStr : "(null)", static_cast<void *>(hf),
                   hf != nullptr ? static_cast<unsigned long long>(hf->logCoroId) : 0ULL);
      std::fflush(stderr);
      // Catchable: a wild receiver is a corrupted or racy slot value - an
      // application-level fault must surface as a language-level exception,
      // not a process kill.
      throw RuntimeError(std::string("wild receiver: object pointer is not a GC object (method '") +
                           (methodStr != nullptr ? methodStr : "?") + "') - concurrent access without synchronization",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    // Liveness probe: the plausibility gate only checks that the receiver
    // lies inside a carved slab span - a FREED object does too. On forensic
    // builds a dead receiver used to abort inside ASan at the first payload
    // read below (mutexData/atomicData/scopeData), before the VM dump could
    // name the freeing frame. Probe slab liveness here and route dead
    // receivers into the full dead-object forensics chain (victim dump, free
    // history with the destroying-frame stamps, REFREC replay, FRAMEREC).
    if (probe != nullptr && memdbg::MemDebugOn() &&
        GcCollector::instance().slab().AsanProbeRangePublic(reinterpret_cast<char *>(probe) + 8, sizeof(uint64_t))) {
      HeapFrame *hf = E().currentCoro_;
      std::fprintf(stderr, "[CALLDEAD] dead receiver: obj=%p method=%s hf=%p coro=%llu\n", probe,
                   methodStr != nullptr ? methodStr : "(null)", static_cast<void *>(hf),
                   hf != nullptr ? static_cast<unsigned long long>(hf->logCoroId) : 0ULL);
      std::fflush(stderr);
      GcCollector::instance().slab().BustDeadUnrefPublic(probe, 0);
      // Skip mode returns here: the receiver is dead - surface a catchable
      // method-call error instead of dispatching into freed memory.
      throw RuntimeError(std::string("method call on a freed object (method '") +
                           (methodStr != nullptr ? methodStr : "?") + "') - concurrent access without synchronization",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }

  // mutex/atomic/coScope method dispatch.
  if (objSlot.Type() == SlotObject) {
    Object *wObj = static_cast<Object *>(objSlot.GetPtr());
    if (wObj != nullptr && (wObj->mutexData != nullptr || wObj->atomicData != nullptr || wObj->scopeData != nullptr)) {
      const std::string &methodName = methodStr != nullptr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      bool parked = false;
      Slot result;
      if (wObj->mutexData != nullptr) {
        result = HandleMutexMethod(wObj, methodName, argsView, &parked);
      } else if (wObj->atomicData != nullptr) {
        result = HandleAtomicMethod(wObj, methodName, argsView);
      } else {
        result = HandleScopeMethod(wObj, methodName, argsView, &parked);
      }
      if (parked) {
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        return;
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
  }

  // WeakRef method dispatch (get()).
  if (objSlot.Type() == SlotObject) {
    Object *wrObj = static_cast<Object *>(objSlot.GetPtr());
    if (wrObj != nullptr && wrObj->weakData != nullptr) {
      const std::string &methodName = methodStr != nullptr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleWeakRefMethod(wrObj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
  }

  // Weak-container method dispatch.
  if (objSlot.Type() == SlotObject) {
    Object *wcObj = static_cast<Object *>(objSlot.GetPtr());
    if (wcObj != nullptr && wcObj->weakContainerData != nullptr) {
      const std::string &methodName = methodStr != nullptr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleWeakContainerMethod(wcObj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
  }

  // Channel method dispatch (chan.send/recv/...).
  if (objSlot.Type() == SlotObject) {
    Object *chanObj = static_cast<Object *>(objSlot.GetPtr());
    if (chanObj != nullptr && chanObj->chanData != nullptr) {
      const std::string &methodName = methodStr != nullptr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      bool parked = false;
      Slot result = HandleChannelMethod(chanObj, methodName, argsView, &parked);
      if (parked) {
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        return;
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
  }

  // Coroutine handle method dispatch (c.wait([timeoutMs])).
  if (objSlot.Tag() == Slot::kTagCoro) {
    HeapFrame *coroHf = static_cast<HeapFrame *>(objSlot.GetPtr());
    if (coroHf == nullptr) {
      throw RuntimeError("invalid coroutine handle", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    const std::string &methodName = methodStr != nullptr ? methodStr : "";
    const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
    SlotArgsView argsView(argsBase, argsSize);
    Slot result = HandleCoroMethod(coroHf, methodName, argsView);
    for (size_t i = 0; i < argsSize + 1; ++i) {
      CurrentStack().PopBack();
    }
    CurrentStack().EmplaceBack(std::move(result));
    return;
  }

  // String method dispatch
  if (objSlot.Type() == SlotString) {
    goto callmethodimm_fallback;
  }

  // List method dispatch (pointer-comparison fast paths)
  if (objSlot.Type() == SlotObject) {
    Object *obj = static_cast<Object *>(objSlot.GetPtr());
    if (obj->listData != nullptr) {
      ContainerGuard containerGuard(*this);
      if (methodStr) {
        if (argsSize >= 1 && methodStr == CachedMethodName(0)) {
          Slot &arg = CurrentStack().Back();
          if (obj->listData->intMode) {
            if (arg.IsInt()) {
              obj->listData->intElements.push_back(arg.GetInt());
            } else {
              obj->listData->FlushIntElements();
              obj->listData->elements.push_back(arg);
            }
          } else {
            obj->listData->elements.push_back(arg);
          }
          NotifyContainerWrite(obj, "append", Slot::Int(obj->listData->Len() - 1), arg, Slot::Void());
          for (size_t i = 0; i < argsSize + 1; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(Slot::MakeObject(obj));
          return;
        }
        if (argsSize == 0 && methodStr == CachedMethodName(1)) {
          auto *arr = obj->listData;
          if (arr->intMode) {
            if (arr->intElements.empty()) {
              throw IndexError("list.pop() on empty list", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
            }
            int64_t val = arr->intElements.back();
            arr->intElements.pop_back();
            // A removal write carries the removed element as its value.
            NotifyContainerWrite(obj, "pop", Slot::Int(arr->Len()), Slot::Int(val), Slot::Void(), true);
            for (size_t i = 0; i < argsSize + 1; ++i) {
              CurrentStack().PopBack();
            }
            CurrentStack().EmplaceBack(Slot::Int(val));
            return;
          }
          if (arr->elements.empty()) {
            throw IndexError("list.pop() on empty list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                             GetCurrentColLen());
          }
          Slot result = std::move(arr->elements.back());
          arr->elements.pop_back();
          // A removal write carries the removed element as its value.
          NotifyContainerWrite(obj, "pop", Slot::Int(arr->Len()), result, Slot::Void(), true);
          for (size_t i = 0; i < argsSize + 1; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(std::move(result));
          return;
        }
      }
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleListMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // Dict method dispatch (pointer-comparison fast paths)
    if (obj->dictData != nullptr) {
      ContainerGuard containerGuard(*this);
      if (methodStr) {
        if (argsSize >= 1 && methodStr == CachedMethodName(3)) {
          bool found = obj->dictData->entries.Contains(CurrentStack()[CurrentStack().Size() - argsSize]);
          NotifyContainerRead(obj, CurrentStack()[CurrentStack().Size() - argsSize]);
          for (size_t i = 0; i < argsSize + 1; ++i) {
            CurrentStack().PopBack();
          }
          Slot result;
          result = Slot::Bool(found);
          CurrentStack().EmplaceBack(std::move(result));
          return;
        }
        if (argsSize >= 1 && methodStr == CachedMethodName(4)) {
          Slot *found = obj->dictData->entries.Find(CurrentStack()[CurrentStack().Size() - argsSize]);
          if (found == nullptr) {
            Slot result;
            if (argsSize >= 2) {
              result = CurrentStack().Back();
            } else {
              result = Slot::Void();
            }
            NotifyContainerRead(obj, CurrentStack()[CurrentStack().Size() - argsSize]);
            for (size_t i = 0; i < argsSize + 1; ++i) {
              CurrentStack().PopBack();
            }
            CurrentStack().EmplaceBack(std::move(result));
            return;
          }
          Slot valueCopy2 = *found;  // copy before the pops (temp-container refs)
          NotifyContainerElementRead(obj, CurrentStack()[CurrentStack().Size() - argsSize], valueCopy2);
          for (size_t i = 0; i < argsSize + 1; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(std::move(valueCopy2));
          return;
        }
      }
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleDictMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // Generator method dispatch (fused-name path: stack is [obj, args...]).
    if (obj->generatorHf != nullptr) {
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleGeneratorMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // Set method dispatch (pointer-comparison fast paths)
    if (obj->setData != nullptr) {
      ContainerGuard containerGuard(*this);
      if (methodStr) {
        if (argsSize >= 1 && methodStr == CachedMethodName(2)) {
          if (!IsLegalContainerKey(CurrentStack().Back())) {
            throw TypeError(
              "set element must be a hashable value type (int, float, bool, str, bytes) or a class instance, not a "
              "container, got: " +
                std::string(GetSlotTypeStr(CurrentStack().Back())),
              GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
          // A set holds each element once: an add of an element that is
          // already a member changes nothing and raises no event.
          bool inserted = obj->setData->members.Insert(CurrentStack().Back());
          if (inserted) {
            NotifyContainerWrite(obj, "add", CurrentStack().Back(), CurrentStack().Back(), Slot::Void());
          }
          for (size_t i = 0; i < argsSize + 1; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(Slot::MakeObject(obj));
          return;
        }
        if (argsSize >= 1 && methodStr == CachedMethodName(3)) {
          bool found = obj->setData->members.Contains(CurrentStack()[CurrentStack().Size() - argsSize]);
          NotifyContainerRead(obj, CurrentStack()[CurrentStack().Size() - argsSize]);
          for (size_t i = 0; i < argsSize + 1; ++i) {
            CurrentStack().PopBack();
          }
          Slot result;
          result = Slot::Bool(found);
          result = Slot::Bool(found);
          CurrentStack().EmplaceBack(std::move(result));
          return;
        }
      }
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleSetMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // WeakRef method dispatch (get()).
    if (obj->weakData != nullptr) {
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleWeakRefMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // Weak-container method dispatch (put/get/has/remove/...).
    if (obj->weakContainerData != nullptr) {
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleWeakContainerMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // WaitGroup method dispatch (no pointer-cmp fast paths currently)
    if (obj->waitData != nullptr) {
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleWaitGroupMethod(obj, methodName, argsView);
      // CoroBlock was called (wg.wait() with a pending counter): rewind PC so
      // the instruction re-dispatches on resume, and leave [obj, args...]
      // untouched so the resume sees the correct layout (also keeps the fused
      // LoadLocalCallMethodImm erase of its inserted obj copy correct).
      // parkTeardown keeps this true if a concurrent CoroUnblock already
      // flipped the state to READY (see the CallNative yield check).
      if (E().currentCoro_ != nullptr &&
          (E().currentCoro_->state == CORO_WAITING || E().currentCoro_->parkTeardown.load(std::memory_order_seq_cst))) {
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        E().coroYieldRequested_ = true;
        return;
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
  }

callmethodimm_fallback:
  // Inline cache check for class method dispatch: avoid hash lookups on repeated calls.
  // Cache key = (classCodeIndex << 32) | methodNameIdx, value = methodCodeIndex.
  size_t objClassCodeIndex = 0;
  bool objIsClassInstance = false;
  if (objSlot.Type() == SlotObject) {
    Object *obj = static_cast<Object *>(objSlot.GetPtr());
    // Module function fast path: object is a module (CodeModule type), no GC data.
    // Cache interned method name ID to avoid repeated InternName calls.
    if (obj->classCodeIndex != 0 && obj->classCodeIndex < codes_.size() &&
        codes_[obj->classCodeIndex].type == CodeModule && obj->listData == nullptr && obj->dictData == nullptr &&
        obj->setData == nullptr) {
      auto &callerCode = codes_[E().frame_->code];
      // constNameInternIds is lazily resized and filled per-Code; parallel
      // workers share the Code, so the resize and read-modify-write must
      // not interleave.
      uint32_t methodId = UINT32_MAX;
      {
        ContainerGuard containerGuard(*this);
        if (callerCode.constNameInternIds.size() < callerCode.constants.size()) {
          callerCode.constNameInternIds.resize(callerCode.constants.size(), UINT32_MAX);
        }
        if (methodNameIdx < callerCode.constNameInternIds.size()) {
          methodId = callerCode.constNameInternIds[methodNameIdx];
          if (methodId == UINT32_MAX) {
            methodId = InternName(methodStr ? methodStr : "");
            callerCode.constNameInternIds[methodNameIdx] = methodId;
          }
        }
      }
      // Copy the entry out under the global-vars lock (the receiver here is
      // a module namespace; its attrs map is owned by that lock).
      Slot callableSlot;
      {
        auto globalLock = LockGlobalVars();
        auto *foundAttr = obj->attrs.Find(methodId);
        if (foundAttr != nullptr) {
          callableSlot = *foundAttr;
        }
      }
      if (callableSlot.Type() == SlotFunction) {
        const Slot callable = callableSlot;
        const auto &moduleFnCode = codes_[static_cast<size_t>(callable.GetCallable()->codeIndex)];
        if (argsSize > moduleFnCode.argNames.size()) {
          throw TypeError("function '" + std::string(methodStr != nullptr ? methodStr : "") + "' arguments size(" +
                            std::to_string(argsSize) + ") should not exceed parameters size(" +
                            std::to_string(moduleFnCode.argNames.size()) + ").",
                          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        }
        Slot argSlotsBuf[8];
        Slot *argSlots = argSlotsBuf;
        if (argsSize > 8) {
          argSlots = new Slot[argsSize];
        }
        {
          auto &cs = CurrentStack();
          for (size_t i = 0; i < argsSize; ++i) {
            argSlots[i] = std::move(*(cs.rbegin() + argsSize - 1 - i));
          }
          for (size_t i = 0; i < argsSize + 1; ++i) {
            cs.PopBack();
          }
        }
        // Capture the caller's call-site position before the frame switch:
        // after PushFrame the position helpers read the callee frame.
        const int callerLineno = GetCurrentLineno();
        const int callerColStart = GetCurrentColStart();
        const int callerColLen = GetCurrentColLen();
        E().frame_ = PushFrame(callable.GetCallable()->codeIndex);
        E().frame_->moduleObject = static_cast<Object *>(callable.GetCallable()->module);
        E().frame_->upvalues = callable.GetCallable()->upvalues;
        // The frame carries the called closure's identity (an owning copy):
        // an own-name read inside the body compiles to LoadSelf, which reads
        // it off this field. The namespace attr may hold a nested closure, so
        // identity cannot be derived from the code alone.
        E().frame_->retainedCallable = callable;
        for (size_t i = 0; i < argsSize; ++i) {
          E().frame_->vars[i] = std::move(argSlots[i]);
        }
        size_t callableCodeIdx = callable.GetCallable()->codeIndex;
        const auto &callableCode = codes_[callableCodeIdx];
        size_t callableParamsSize = callableCode.argNames.size();
        for (size_t i = argsSize; i < callableParamsSize; ++i) {
          const auto &defaultVal = callableCode.argDefaults[i];
          if (!HasArgDefault(defaultVal)) {
            throw TypeError(
              "missing required argument '" + callableCode.argNames[i] + "' for " + callableCode.name + "'.",
              GetCurrentFileName(), callerLineno, callerColStart, callerColLen);
          }
          E().frame_->vars[i] = ConvertConstType(defaultVal);
        }
        ValidateParamTypes(callableCode, *E().frame_, argsSize, callerLineno, callerColStart, callerColLen);
        if (argsSize > 8) {
          delete[] argSlots;
        }
        E().AnchorIP();
        return;
      }
    }
    if (obj->classCodeIndex != 0 && obj->listData == nullptr && obj->dictData == nullptr && obj->setData == nullptr) {
      objClassCodeIndex = obj->classCodeIndex;
      objIsClassInstance = true;
      uint64_t cacheKey = (static_cast<uint64_t>(objClassCodeIndex) << 32) | static_cast<uint64_t>(methodNameIdx);
      // methodCallCache is shared per-Code across parallel workers; copy the
      // resolved code index out under the guard, another worker may rehash.
      size_t cachedMethodCodeIndex = SIZE_MAX;
      {
        ContainerGuard containerGuard(*this);
        auto *cacheVal = codes_[E().frame_->code].methodCallCache.Find(cacheKey);
        if (cacheVal != nullptr) {
          cachedMethodCodeIndex = *cacheVal;
        }
      }
      if (cachedMethodCodeIndex != SIZE_MAX) {
        size_t methodCodeIndex = cachedMethodCodeIndex;
        const auto &methodCode = codes_[methodCodeIndex];
        // Free-var methods need the interned method id to resolve the
        // per-instance closure - resolve it BEFORE PushFrame (methodNameIdx
        // and constNameInternIds belong to the CALLER's code, and
        // E().frame_->code changes once the callee frame is pushed). Gated on
        // freeVarNames so the plain-method hot path pays only an empty-vector
        // test; the resolved id is cached in constNameInternIds like the
        // module-namespace branch does.
        uint32_t cachedMethodId = UINT32_MAX;
        if (!methodCode.freeVarNames.empty()) {
          ContainerGuard containerGuard(*this);
          auto &callerCodeForId = codes_[E().frame_->code];
          if (callerCodeForId.constNameInternIds.size() < callerCodeForId.constants.size()) {
            callerCodeForId.constNameInternIds.resize(callerCodeForId.constants.size(), UINT32_MAX);
          }
          if (methodNameIdx < callerCodeForId.constNameInternIds.size()) {
            cachedMethodId = callerCodeForId.constNameInternIds[methodNameIdx];
            if (cachedMethodId == UINT32_MAX) {
              cachedMethodId = InternName(methodStr != nullptr ? methodStr : "");
              callerCodeForId.constNameInternIds[methodNameIdx] = cachedMethodId;
            }
          } else {
            cachedMethodId = InternName(methodStr != nullptr ? methodStr : "");
          }
        }
        // Move args from caller stack before PushFrame (which may resize E().frameStack_)
        Slot thisSlot = std::move(objSlot);
        Slot argSlotsBuf[8];
        Slot *argSlots = argSlotsBuf;
        if (argsSize > 8) {
          argSlots = new Slot[argsSize];
        }
        {
          auto &cs = CurrentStack();
          for (size_t i = 0; i < argsSize; ++i) {
            argSlots[i] = std::move(*(cs.rbegin() + argsSize - 1 - i));
          }
          for (size_t i = 0; i < argsSize + 1; ++i) {
            cs.PopBack();
          }
        }
        // Capture the caller's call-site position before the frame switch:
        // after PushFrame the position helpers read the callee frame.
        const int callerLineno = GetCurrentLineno();
        const int callerColStart = GetCurrentColStart();
        const int callerColLen = GetCurrentColLen();
        E().frame_ = PushFrame(methodCodeIndex);
        E().frame_->type = CodeFunction;
        // Bind the method's captured upvalues from the per-instance closure
        // (inline-cache path of the InstCallMethod binding below).
        if (!methodCode.freeVarNames.empty()) {
          CallableExt *methodClosure =
            FindMethodClosureWithUpvalues(static_cast<Object *>(thisSlot.GetPtr()), cachedMethodId);
          if (methodClosure == nullptr) {
            throw RuntimeError(
              "method '" + std::string(methodStr != nullptr ? methodStr : "") +
                "' captures free variables but no instance "
                "closure is available (the instance must be created while the captured variable is still in scope)",
              GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
          methodClosure->retain();
          E().frame_->upvalues = methodClosure->upvalues;
          E().frame_->retainedCallable = Slot::Function(methodClosure);
        }
        {
          // Use the defining module of the class that OWNS the method: for
          // cross-module inherited methods (resolved through LinkClassMethods)
          // this is the parent's class, whose imports the body was compiled
          // against. For own and same-module-inherited methods it equals the
          // receiver's class, so this is behavior-preserving there.
          size_t ownerIdx = objClassCodeIndex;
          size_t methodOwner = methodCode.parentClassCodeIndex;
          if (methodOwner != 0 && methodOwner < codes_.size() && codes_[methodOwner].type == CodeClass) {
            ownerIdx = methodOwner;
          }
          if (ownerIdx < codes_.size() && codes_[ownerIdx].definingModulePtr_ != 0) {
            E().frame_->moduleObject = reinterpret_cast<Object *>(codes_[ownerIdx].definingModulePtr_);
          }
        }
        if (argsSize + 1 > methodCode.argNames.size()) {
          throw TypeError("method '" + std::string(methodStr != nullptr ? methodStr : "") + "' arguments size(" +
                            std::to_string(argsSize) + ") should not exceed parameters size(" +
                            std::to_string(methodCode.argNames.size() - 1) + ").",
                          GetCurrentFileName(), callerLineno, callerColStart, callerColLen);
        }
        E().frame_->vars[0] = std::move(thisSlot);
        for (size_t i = 0; i < argsSize; ++i) {
          E().frame_->vars[i + 1] = std::move(argSlots[i]);
        }
        if (argsSize > 8) {
          delete[] argSlots;
        }
        size_t paramsSize = methodCode.argNames.size();
        for (size_t i = argsSize + 1; i < paramsSize; ++i) {
          const auto &defaultVal = methodCode.argDefaults[i];
          if (!HasArgDefault(defaultVal)) {
            throw TypeError("missing required argument for method", GetCurrentFileName(), callerLineno, callerColStart,
                            callerColLen);
          }
          E().frame_->vars[i] = ConvertConstType(defaultVal);
        }
        E().AnchorIP();
        return;
      }
    }
  }
  // Fallback: insert method name from const pool and delegate to InstCallMethod.
  // This handles class method dispatch, native calls, inheritance, etc.
  {
    Slot methodNameSlot = ConvertConstType(codes_[E().frame_->code].constants[methodNameIdx]);
    CurrentStack().Insert(CurrentStack().end() - static_cast<ssize_t>(argsSize), std::move(methodNameSlot));
    size_t callerCodeIndex = E().frame_->code;
    InstCallMethod(static_cast<ssize_t>(argsSize));
    // After InstCallMethod returns, E().frame_ points to the called method.
    // Update inline cache if it resolved a class method.
    if (objIsClassInstance && !E().coroYieldRequested_) {
      uint64_t cacheKey = (static_cast<uint64_t>(objClassCodeIndex) << 32) | static_cast<uint64_t>(methodNameIdx);
      const auto &methodTableFlat = codes_[objClassCodeIndex].methodTableFlat;
      const char *mName = codes_[callerCodeIndex].constants[methodNameIdx].value.str;
      if (mName != nullptr) {
        uint32_t mId = InternName(mName);
        auto *mVal = methodTableFlat.Find(mId);
        if (mVal != nullptr) {
          ContainerGuard containerGuard(*this);
          codes_[callerCodeIndex].methodCallCache.Insert(cacheKey, *mVal);
        }
      }
    }
    // If the native function yielded (coroutine block via CoroBlock), InstCallMethod rewound E().ip_
    // to re-dispatch the same CallMethodImm on resume. The method name we inserted above is now
    // dangling on the stack - remove it so the resume dispatch sees the correct [obj, args...] layout.
    if (E().coroYieldRequested_) {
      CurrentStack().Erase(CurrentStack().begin() + (CurrentStack().Size() - argsSize - 1));
    }
  }
}

// LoadLocalCallMethodImm: fused LoadLocal + CallMethodImm.
// Reads `this` directly from LocalVars, no stack push/pop for the object.
// offset = (argCount << 40) | (localOffset << 24) | constIdx
// Stack: [args...] (object is read from LocalVars[localOffset])
void VM::InstLoadLocalCallMethodImm(ssize_t offset) {
  size_t argsSize = static_cast<size_t>((static_cast<uint64_t>(offset) >> 40) & 0xFFFFFF);
  size_t localOffset = static_cast<size_t>((static_cast<uint64_t>(offset) >> 24) & 0xFFFF);
  size_t methodNameIdx = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFFF);
  // Arg count occupies exactly the 24 top bits of the operand, so this check
  // is unreachable for well-formed bytecode; it doubles as corrupt-stream
  // defense and keeps the allocation size below provably bounded for LTO
  // value-range analysis (-Walloc-size-larger-than).
  if (argsSize > 0xFFFFFF) {
    throw RuntimeError("invalid argument count for LoadLocalCallMethodImm", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }

  if (localOffset >= LocalVars().size()) {
    throw IndexError("LoadLocalCallMethodImm local index out of bounds", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
  }
  if (CurrentStack().Size() < argsSize) {
    throw RuntimeError("not enough slots for LoadLocalCallMethodImm", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }

  Slot &objSlot = LocalVars()[localOffset];

  // Local hooked to InstCallMethodImm. The fused instruction inserts a copy of
  // objSlot onto the operand stack before delegating; if the call yields, that
  // copy must be removed because the resume re-dispatches this whole instruction
  // and re-inserts a fresh object copy (InstCallMethodImm only removes the method
  // name it inserted). Leaking the object duplicate corrupts the operand stack
  // layout of subsequent instructions.
  auto callMethodImmFused = [&]() {
    InstCallMethodImm(static_cast<ssize_t>((argsSize << 24) | methodNameIdx));
    if (E().coroYieldRequested_) {
      CurrentStack().Erase(CurrentStack().begin() + (CurrentStack().Size() - argsSize - 1));
    }
  };

  // String method dispatch
  if (objSlot.Type() == SlotString) {
    // Insert obj before args on stack (CallMethodImm expects [obj, args...])
    // Copy objSlot to stack (don't move - objSlot is a reference to LocalVars)
    CurrentStack().Insert(CurrentStack().end() - static_cast<ssize_t>(argsSize), Slot(objSlot));
    callMethodImmFused();
    return;
  }

  if (objSlot.Type() == SlotObject) {
    Object *obj = static_cast<Object *>(objSlot.GetPtr());
    // Caller's constant-pool method name, captured before any PushFrame (the
    // fused upvalue-binding path below needs it after the callee frame is up).
    const char *fusedMethodStr = codes_[E().frame_->code].constants[methodNameIdx].value.str;

    // Built-in container method dispatch (same fast paths as InstCallMethodImm)
    if (obj->listData != nullptr) {
      ContainerGuard containerGuard(*this);
      const char *methodStr = codes_[E().frame_->code].constants[methodNameIdx].value.str;
      // Fused append: args already on stack; objSlot stays in LocalVars.
      // Push the arr result back onto the stack (caller consumes it).
      if (methodStr != nullptr && argsSize >= 1 && methodStr == CachedMethodName(0)) {
        Slot &arg = CurrentStack().Back();
        // ins-check (AL_GC_STATS token, no-op unless set): same contract as
        // HandleListMethod's append.
        CycleInsertionCheck(reinterpret_cast<GcHeader *>(obj), arg);
        if (obj->listData->intMode) {
          if (arg.IsInt()) {
            obj->listData->intElements.push_back(arg.GetInt());
          } else {
            obj->listData->FlushIntElements();
            obj->listData->elements.push_back(arg);
          }
        } else {
          obj->listData->elements.push_back(arg);
        }
        NotifyContainerWrite(obj, "append", Slot::Int(obj->listData->Len() - 1), arg, Slot::Void());
        CurrentStack().PopBack();  // pop arg
        CurrentStack().EmplaceBack(Slot(objSlot));
        return;
      }
      // Fused pop: result replaces obj on the stack, no obj copy needed.
      if (methodStr != nullptr && argsSize == 0 && methodStr == CachedMethodName(1)) {
        auto *arr = obj->listData;
        if (arr->intMode) {
          if (arr->intElements.empty()) {
            throw IndexError("list.pop() on empty list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                             GetCurrentColLen());
          }
          int64_t val = arr->intElements.back();
          arr->intElements.pop_back();
          // A removal write carries the removed element as its value.
          NotifyContainerWrite(obj, "pop", Slot::Int(arr->Len()), Slot::Int(val), Slot::Void(), true);
          CurrentStack().EmplaceBack(Slot::Int(val));
          return;
        }
        if (arr->elements.empty()) {
          throw IndexError("list.pop() on empty list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                           GetCurrentColLen());
        }
        Slot result = std::move(arr->elements.back());
        arr->elements.pop_back();
        // A removal write carries the removed element as its value.
        NotifyContainerWrite(obj, "pop", Slot::Int(arr->Len()), result, Slot::Void(), true);
        CurrentStack().EmplaceBack(std::move(result));
        return;
      }
      if (obj->dictData != nullptr || obj->setData != nullptr || obj->waitData != nullptr) {
        CurrentStack().Insert(CurrentStack().end() - static_cast<ssize_t>(argsSize), Slot(objSlot));
        callMethodImmFused();
        return;
      }
      // Fall through to class-method dispatch below for non-append/pop list methods.
      CurrentStack().Insert(CurrentStack().end() - static_cast<ssize_t>(argsSize), Slot(objSlot));
      callMethodImmFused();
      return;
    }
    if (obj->dictData != nullptr || obj->setData != nullptr || obj->waitData != nullptr) {
      CurrentStack().Insert(CurrentStack().end() - static_cast<ssize_t>(argsSize), Slot(objSlot));
      callMethodImmFused();
      return;
    }

    // Inline cache for class method dispatch
    if (obj->classCodeIndex != 0) {
      size_t objClassCodeIndex = obj->classCodeIndex;
      uint64_t cacheKey = (static_cast<uint64_t>(objClassCodeIndex) << 32) | static_cast<uint64_t>(methodNameIdx);
      // methodCallCache is shared per-Code across parallel workers; copy the
      // resolved code index out under the guard, another worker may rehash.
      size_t cachedMethodCodeIndex = SIZE_MAX;
      {
        ContainerGuard containerGuard(*this);
        auto *cacheVal = codes_[E().frame_->code].methodCallCache.Find(cacheKey);
        if (cacheVal != nullptr) {
          cachedMethodCodeIndex = *cacheVal;
        }
      }
      if (cachedMethodCodeIndex != SIZE_MAX) {
        // Cache hit: set up frame directly from LocalVars, no stack push/pop
        size_t methodCodeIndex = cachedMethodCodeIndex;
        const auto &methodCode = codes_[methodCodeIndex];
        // Free-var methods need the interned method id to resolve the
        // per-instance closure - resolve it BEFORE PushFrame (methodNameIdx
        // and constNameInternIds belong to the CALLER's code). Gated on
        // freeVarNames so the plain-method hot path pays only an
        // empty-vector test; the resolved id is cached in constNameInternIds.
        uint32_t cachedMethodId = UINT32_MAX;
        if (!methodCode.freeVarNames.empty()) {
          ContainerGuard containerGuard(*this);
          auto &callerCodeForId = codes_[E().frame_->code];
          if (callerCodeForId.constNameInternIds.size() < callerCodeForId.constants.size()) {
            callerCodeForId.constNameInternIds.resize(callerCodeForId.constants.size(), UINT32_MAX);
          }
          if (methodNameIdx < callerCodeForId.constNameInternIds.size()) {
            cachedMethodId = callerCodeForId.constNameInternIds[methodNameIdx];
            if (cachedMethodId == UINT32_MAX) {
              cachedMethodId = InternName(fusedMethodStr != nullptr ? fusedMethodStr : "");
              callerCodeForId.constNameInternIds[methodNameIdx] = cachedMethodId;
            }
          } else {
            cachedMethodId = InternName(fusedMethodStr != nullptr ? fusedMethodStr : "");
          }
        }

        // Move args from caller stack to buffer before PushFrame
        Slot argSlotsBuf[8];
        Slot *argSlots = argSlotsBuf;
        if (argsSize > 8) {
          // & 0xFFFFFF is a no-op here (argsSize is bounded by the 24-bit
          // field check at function entry) but keeps the allocation size
          // arithmetically bounded for LTO value-range analysis
          // (-Walloc-size-larger-than), which gives up on this large function.
          argSlots = new Slot[argsSize & 0xFFFFFF];
        }
        {
          auto &cs = CurrentStack();
          for (size_t i = 0; i < argsSize; ++i) {
            argSlots[i] = std::move(*(cs.rbegin() + argsSize - 1 - i));
          }
          cs.Resize(cs.Size() - argsSize);  // Truncate args (already moved)
        }

        // Capture the caller's call-site position before the frame switch:
        // after PushFrame the position helpers read the callee frame.
        const int callerLineno = GetCurrentLineno();
        const int callerColStart = GetCurrentColStart();
        const int callerColLen = GetCurrentColLen();
        E().frame_ = PushFrame(methodCodeIndex);
        E().frame_->type = CodeFunction;
        // Bind the method's captured upvalues from the per-instance closure
        // (inline-cache path of the InstCallMethod binding).
        if (!methodCode.freeVarNames.empty()) {
          CallableExt *methodClosure = FindMethodClosureWithUpvalues(obj, cachedMethodId);
          if (methodClosure == nullptr) {
            throw RuntimeError(
              "method '" + std::string(fusedMethodStr != nullptr ? fusedMethodStr : "") +
                "' captures free variables but no "
                "instance closure is available (the instance must be created while the captured variable is still in "
                "scope)",
              GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
          methodClosure->retain();
          E().frame_->upvalues = methodClosure->upvalues;
          E().frame_->retainedCallable = Slot::Function(methodClosure);
        }
        {
          // Use the defining module of the class that OWNS the method: for
          // cross-module inherited methods this is the parent's class, whose
          // global table the body was compiled against. For own and
          // same-module-inherited methods it equals the receiver's class.
          size_t ownerIdx = objClassCodeIndex;
          size_t methodOwner = methodCode.parentClassCodeIndex;
          if (methodOwner != 0 && methodOwner < codes_.size() && codes_[methodOwner].type == CodeClass) {
            ownerIdx = methodOwner;
          }
          if (ownerIdx < codes_.size() && codes_[ownerIdx].definingModulePtr_ != 0) {
            E().frame_->moduleObject = reinterpret_cast<Object *>(codes_[ownerIdx].definingModulePtr_);
          }
        }
        if (argsSize + 1 > methodCode.argNames.size()) {
          throw TypeError("method '" + std::string(fusedMethodStr != nullptr ? fusedMethodStr : "") +
                            "' arguments size(" + std::to_string(argsSize) + ") should not exceed parameters size(" +
                            std::to_string(methodCode.argNames.size() - 1) + ").",
                          GetCurrentFileName(), callerLineno, callerColStart, callerColLen);
        }
        E().frame_->vars[0] = objSlot;  // Copy from LocalVars (holds a reference)
        for (size_t i = 0; i < argsSize; ++i) {
          E().frame_->vars[i + 1] = std::move(argSlots[i]);
        }
        if (argsSize > 8) {
          delete[] argSlots;
        }
        size_t paramsSize = methodCode.argNames.size();
        for (size_t i = argsSize + 1; i < paramsSize; ++i) {
          const auto &defaultVal = methodCode.argDefaults[i];
          if (!HasArgDefault(defaultVal)) {
            throw TypeError("missing required argument for method", GetCurrentFileName(), callerLineno, callerColStart,
                            callerColLen);
          }
          E().frame_->vars[i] = ConvertConstType(defaultVal);
        }
        E().AnchorIP();
        return;
      }
    }
  }

  // Fallback: insert obj before args on stack and delegate to InstCallMethodImm
  // Must copy (not move) - objSlot is a reference to LocalVars; moving would leave it invalid
  CurrentStack().Insert(CurrentStack().end() - static_cast<ssize_t>(argsSize), Slot(objSlot));
  callMethodImmFused();
}

// LoadLocalAttrImm: fused LoadLocal + LoadAttrImm.
// Reads object from LocalVars[localOffset], loads flat attr by flatIndex.
// offset = (localOffset << 24) | flatAttrIndex
void VM::InstLoadLocalAttrImm(ssize_t offset) {
  size_t localOffset = static_cast<size_t>(offset) >> 24;
  size_t flatIndex = static_cast<size_t>(offset) & 0xFFFFFF;

  if (localOffset >= LocalVars().size()) {
    throw IndexError("LoadLocalAttrImm local index out of bounds", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
  }

  Slot &objSlot = LocalVars()[localOffset];

  if (objSlot.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[localOffset] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (objSlot.Type() == SlotObject) {
    size_t baseIdx = flatIndex;
    Object *obj = static_cast<Object *>(objSlot.GetPtr());
    baseIdx = RemapAttrFlatIdx(baseIdx, obj, E().frame_->code);
    // Same read discipline as InstLoadAttrImm: a deleted slot holds no value
    // and a void slot of a non-attribute symbol is an inherited nested-class
    // placeholder - both fall back to the generic resolution.
    if (baseIdx < obj->flatAttrs.size()) {
      const Slot &flatSlot = obj->flatAttrs[baseIdx];
      if (flatSlot.Type() != SlotInvalid && (flatSlot.Type() != SlotVoid || VoidFlatSlotIsAttrValue(obj, baseIdx))) {
        Slot loaded = flatSlot;
        if (WeakAttrFlatOn(obj, baseIdx)) {
          loaded = WeakAttrUnwrap(std::move(loaded));
        }
        CurrentStack().EmplaceBack(std::move(loaded));
        return;
      }
    }
  }

  // Fallback: push obj to stack and delegate to LoadAttrImm
  CurrentStack().EmplaceBack(Slot(objSlot));
  InstLoadAttrImm(static_cast<ssize_t>(flatIndex));
}

// LoadLocalStoreAttrImm: fused LoadLocal + [value loads] + StoreAttrImm.
// Reads object from LocalVars[localOffset], reads value from stack top,
// stores value[flatIndex] = value. Stores directly to LocalVars object.
// offset = (localOffset << 24) | flatAttrIndex
void VM::InstLoadLocalStoreAttrImm(ssize_t offset) {
  size_t localOffset = static_cast<size_t>(offset) >> 24;
  size_t flatIndex = static_cast<size_t>(offset) & 0xFFFFFF;

  if (localOffset >= LocalVars().size()) {
    throw IndexError("LoadLocalStoreAttrImm local index out of bounds", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
  }
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for LoadLocalStoreAttrImm", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }

  Slot &objSlot = LocalVars()[localOffset];
  Slot valueSlot = std::move(CurrentStack().Back());
  CurrentStack().PopBack();

  if (objSlot.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[localOffset] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (objSlot.Type() == SlotObject) {
    size_t baseIdx = flatIndex;
    Object *obj = static_cast<Object *>(objSlot.GetPtr());
    baseIdx = RemapAttrFlatIdx(baseIdx, obj, E().frame_->code);
    if (baseIdx < obj->flatAttrs.size()) {
      // A `weak` store forms no strong edge, so the insertion probe does
      // not apply to it (mirrors InstStoreAttr).
      if (WeakAttrFlatOn(obj, baseIdx)) {
        obj->flatAttrs[baseIdx] = WeakAttrWrap(valueSlot);
      } else {
        // ins-check (AL_GC_STATS token, no-op unless set): probe before the
        // value is moved out of the slot.
        CycleInsertionCheck(reinterpret_cast<GcHeader *>(obj), valueSlot);
        obj->flatAttrs[baseIdx] = std::move(valueSlot);
      }
      obj->NoteAttrValue(obj->flatAttrs[baseIdx]);
      return;
    }
    // Outside the receiver's layout (remap failure sentinel or missing
    // slot): the generic store resolves the attr by name instead of
    // dropping the write.
  }

  // Fallback: push obj and value to stack, delegate to StoreAttrImm
  CurrentStack().EmplaceBack(Slot(objSlot));
  CurrentStack().EmplaceBack(std::move(valueSlot));
  InstStoreAttrImm(static_cast<ssize_t>(flatIndex));
}

// LoadAttrReturn: fused LoadAttrImm + ReturnVal.
// Loads flat attr from top-of-stack object and returns it directly.
// offset = flatAttrIndex.
// Eliminates one dispatch cycle for getter methods.
void VM::InstLoadAttrReturn(ssize_t offset) {
  Slot objSlot = std::move(CurrentStack().Back());
  CurrentStack().PopBack();

  size_t flatIdx = static_cast<size_t>(offset);
  if (objSlot.Type() == SlotObject) {
    size_t baseIdx = flatIdx;
    Object *obj = static_cast<Object *>(objSlot.GetPtr());
    baseIdx = RemapAttrFlatIdx(baseIdx, obj, E().frame_->code);
    // Same read discipline as InstLoadAttrImm: a deleted slot holds no value
    // and a void slot of a non-attribute symbol is an inherited nested-class
    // placeholder - both fall back to the generic resolution.
    if (baseIdx < obj->flatAttrs.size()) {
      const Slot &flatSlot = obj->flatAttrs[baseIdx];
      if (flatSlot.Type() != SlotInvalid && (flatSlot.Type() != SlotVoid || VoidFlatSlotIsAttrValue(obj, baseIdx))) {
        Slot loaded = flatSlot;
        if (WeakAttrFlatOn(obj, baseIdx)) {
          loaded = WeakAttrUnwrap(std::move(loaded));
        }
        CurrentStack().EmplaceBack(std::move(loaded));
        InstReturnVal(0);
        return;
      }
    }
  }

  // Fallback: push obj and delegate to LoadAttrImm + ReturnVal
  CurrentStack().EmplaceBack(std::move(objSlot));
  InstLoadAttrImm(offset);
  InstReturnVal(0);
}

// Call method with keyword args. offset = (posCount << 20) | kwPairCount
// Stack layout: [obj, methodName, posArg0..posArgN-1, kwNameStr0, kwVal0, ...]
void VM::InstCallMethodKw(ssize_t offset) {
  auto posCount = static_cast<size_t>(static_cast<uint64_t>(offset) >> 20);
  auto kwPairCount = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFF);
  auto &stack = CurrentStack();
  auto totalSlotsOnStack = posCount + kwPairCount * 2 + 2;  // obj + methodName + pos args + kw pairs
  if (stack.Size() < totalSlotsOnStack) {
    throw RuntimeError("invalid keyword method call. stack size: " + std::to_string(stack.Size()), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Pop keyword pairs from stack
  std::vector<std::pair<std::string, Slot>> kwPairs(kwPairCount);
  for (size_t i = kwPairCount; i > 0; --i) {
    kwPairs[i - 1].second = stack.Back();
    stack.PopBack();  // kwValue
    const Slot &kwNameSlot = stack.Back();
    kwPairs[i - 1].first = kwNameSlot.GetString()->c_str();
    stack.PopBack();  // kwNameStr
  }

  // Pop positional args from stack
  std::vector<Slot> posArgs(posCount);
  for (size_t i = posCount; i > 0; --i) {
    posArgs[i - 1] = stack.Back();
    stack.PopBack();
  }

  // Pop method name and object
  Slot methodNameSlot = stack.Back();
  stack.PopBack();
  Slot objSlot = stack.Back();
  stack.PopBack();

  // Resolve the method and reorder keyword args
  // This follows a similar pattern to InstCallMethod but with keyword arg resolution
  const std::string methodName = methodNameSlot.GetString()->c_str();

  // For string/list/dict/set built-in methods, keyword args are not supported
  if (objSlot.Type() == SlotString) {
    throw AttributeError("string method '" + methodName + "' does not support keyword arguments", GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (objSlot.Type() != SlotObject) {
    throw TypeError("keyword method calls require an object, got: " + std::string(GetSlotTypeStr(objSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  Object *obj = static_cast<Object *>(objSlot.GetPtr());
  CHECK_IF_FAIL(obj != nullptr);

  // Check for built-in container methods
  if (obj->listData != nullptr || obj->dictData != nullptr || obj->setData != nullptr || obj->waitData != nullptr) {
    // Push everything back and delegate to InstCallMethod (keyword args on built-in methods = positional)
    // But built-in methods don't have named params, so reject keyword args
    throw TypeError("built-in method '" + methodName + "' does not support keyword arguments", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Module namespace receiver resolving to a class attribute: instantiate the
  // class with keyword-arg binding, mirroring InstCallMethod's module + class
  // branch for positional calls. Rebuild the stack in DoCallKw layout and
  // delegate, so named / mixed initializers work through module prefixes
  // regardless of which compiler path emitted the method call.
  if (obj->classCodeIndex != 0 && obj->classCodeIndex < codes_.size() &&
      codes_[obj->classCodeIndex].type == CodeModule) {
    uint32_t classAttrId = InternName(methodName);
    // Copy the entry out under the global-vars lock (the receiver is a module
    // namespace; its attrs map is owned by that lock).
    Slot foundClass;
    {
      auto globalLock = LockGlobalVars();
      auto *found = obj->attrs.Find(classAttrId);
      if (found != nullptr) {
        foundClass = *found;
      }
    }
    if (foundClass.Type() == SlotClass) {
      stack.EmplaceBack(foundClass);
      for (auto &arg : posArgs) {
        stack.EmplaceBack(std::move(arg));
      }
      for (auto &kw : kwPairs) {
        stack.EmplaceBack(Slot::InternedString(InternString(kw.first.c_str())));
        stack.EmplaceBack(std::move(kw.second));
      }
      InstDoCallKw(static_cast<ssize_t>((posCount << 20) | kwPairCount));
      return;
    }
  }

  // Declared class methods win over attribute-held callables (mirrors the
  // position path's method-table-first dispatch): reorder keyword args
  // against the method's parameter names and delegate to InstCallMethod.
  uint32_t methodId = InternName(methodName);
  if (obj->classCodeIndex < codes_.size() && codes_[obj->classCodeIndex].type == CodeClass) {
    const auto &classCode = codes_[obj->classCodeIndex];
    auto *methodVal = classCode.methodTableFlat.Find(methodId);
    if (methodVal != nullptr) {
      size_t methodCodeIndex = *methodVal;
      const auto &methodCode = codes_[methodCodeIndex];
      const auto &methodArgNames = methodCode.argNames;

      // Count user-visible params (skip 'this' at argNames[0])
      size_t thisSlotOffset = 0;
      if (!methodArgNames.empty() && methodArgNames[0] == "this") {
        thisSlotOffset = 1;
      }
      size_t userParamCount = methodArgNames.size() - thisSlotOffset;

      if (posCount > userParamCount) {
        throw TypeError("too many positional arguments (" + std::to_string(posCount) + ") for method '" + methodName +
                          "' (max: " + std::to_string(userParamCount) + ")",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }

      // Build reordered args by parameter order
      std::vector<Slot> reorderedArgs(userParamCount);
      std::unordered_map<std::string, std::string> filledNames;
      // Fill positional args
      for (size_t i = 0; i < posCount; ++i) {
        reorderedArgs[i] = std::move(posArgs[i]);
        filledNames[methodArgNames[i + thisSlotOffset]] = "positional";
      }
      // Fill keyword args by name
      for (auto &kw : kwPairs) {
        ssize_t paramIdx = -1;
        for (size_t pi = 0; pi < userParamCount; ++pi) {
          if (methodArgNames[pi + thisSlotOffset] == kw.first) {
            paramIdx = static_cast<ssize_t>(pi);
            break;
          }
        }
        if (paramIdx == -1) {
          throw TypeError("method '" + methodName + "' has no parameter named '" + kw.first + "'", GetCurrentFileName(),
                          GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        }
        if (filledNames.count(kw.first)) {
          throw TypeError("parameter '" + kw.first + "' already provided as " + filledNames[kw.first] + " argument",
                          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        }
        reorderedArgs[paramIdx] = std::move(kw.second);
        filledNames[kw.first] = "keyword";
      }
      // Fill defaults for unfilled slots
      for (size_t i = 0; i < userParamCount; ++i) {
        if (!filledNames.count(methodArgNames[i + thisSlotOffset])) {
          size_t argIdx = i + thisSlotOffset;
          if (argIdx < methodCode.argDefaults.size()) {
            const auto &def = methodCode.argDefaults[argIdx];
            if (HasArgDefault(def)) {
              reorderedArgs[i] = ConvertConstType(def);
              continue;
            }
          }
          throw TypeError(
            "missing required argument '" + methodArgNames[i + thisSlotOffset] + "' for method '" + methodName + "'",
            GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        }
      }

      // Push obj, methodName, reordered args, then delegate to InstCallMethod
      stack.EmplaceBack(objSlot);
      stack.EmplaceBack(methodNameSlot);
      for (auto &arg : reorderedArgs) {
        stack.EmplaceBack(std::move(arg));
      }
      InstCallMethod(static_cast<ssize_t>(userParamCount));
      return;
    }
  }

  // Fallback for non-class objects and method-miss receivers (module
  // functions, attribute-held callables, etc.): look up the name in the
  // object's attributes, de-kwargs against the callable's parameter names.
  // Copy the entry out under the container lock - the bucket pointer does
  // not survive a concurrent Rehash on the shared receiver. A weak-declared
  // attr unwraps to its target like the value-read paths do; a dead target
  // leaves void, which the callable checks below reject.
  Slot callableSlot;
  {
    ContainerGuard containerGuard(*this);
    auto *foundAttr = FindAttrForCall(obj, methodId);
    if (foundAttr != nullptr) {
      callableSlot = WeakAttrOn(obj, methodId) ? WeakAttrUnwrap(*foundAttr) : *foundAttr;
    }
  }
  // A native method bound to the class of the instance dispatches like a
  // native function attribute (the declared class methods were checked first).
  if (callableSlot.Type() == SlotInvalid) {
    callableSlot = FindBoundNativeMethod(obj, methodId);
  }
  if (callableSlot.Type() == SlotNativeFunc) {
    // Native function attribute (e.g. module.func(...)). Reorders kw args
    // against the registered parameter names and invokes the native.
    auto *nativeFuncExt = callableSlot.GetNativeFunc();
    bool yielded = false;
    // Set receiver so native methods can access their object state (__ctx
    // etc.). heapFrame/resumeContext are set by CallNative (via CallNativeKw)
    // - do NOT touch coroResumingNative here or resume would be lost.
    auto *apiStructKw = static_cast<LangModuleApi *>(nativeFuncExt->api);
    // Namespace-obj restore scope (same receiver-borrow contract as the
    // non-kw method branch): restore the previous value on every exit.
    auto *apiStateKw = ModuleApiState::From(apiStructKw);
    void *savedNamespaceObjKw = apiStateKw->receiver;
    struct NamespaceObjRestoreKw {
      ModuleApiState *state;
      void *saved;
      ~NamespaceObjRestoreKw() { state->receiver = saved; }
    } namespaceObjRestoreKw{apiStateKw, savedNamespaceObjKw};
    apiStateKw->receiver = obj;
    GateNativeCall(nativeFuncExt, posArgs.data(), posArgs.size());
    Slot vmResult = CallNativeKw(nativeFuncExt, posArgs, kwPairs, posCount, &yielded);
    if (yielded) {
      // CallNative rewound PC; restore the original stack layout for
      // re-dispatch: [obj, methodName, posArgs..., kwName0, kwVal0, ...].
      stack.EmplaceBack(objSlot);
      stack.EmplaceBack(Slot::InternedString(InternString(methodName.c_str())));
      for (auto &arg : posArgs) {
        stack.EmplaceBack(std::move(arg));
      }
      for (auto &kw : kwPairs) {
        stack.EmplaceBack(Slot::InternedString(InternString(kw.first.c_str())));
        stack.EmplaceBack(std::move(kw.second));
      }
      return;
    }
    CurrentStack().EmplaceBack(std::move(vmResult));
    return;
  }
  if (callableSlot.Type() == SlotFunction || callableSlot.Type() == SlotGraph) {
    const Slot callable = callableSlot;
    size_t funcCodeIndex = callable.GetCallable()->codeIndex;
    CHECK_IF_FAIL(funcCodeIndex < codes_.size());
    const auto &funcCode = codes_[funcCodeIndex];
    const auto &funcArgNames = funcCode.argNames;

    // Handle 'this' slot for class methods found via attrs
    size_t thisSlotOffset = 0;
    if (!funcArgNames.empty() && funcArgNames[0] == "this") {
      thisSlotOffset = 1;
    }
    size_t userParamCount = funcArgNames.size() - thisSlotOffset;

    if (posCount > userParamCount) {
      throw TypeError("too many positional arguments (" + std::to_string(posCount) + ") for function '" + methodName +
                        "' (max: " + std::to_string(userParamCount) + ")",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }

    std::vector<Slot> reorderedArgs(userParamCount);
    std::unordered_map<std::string, std::string> filledNames;
    for (size_t i = 0; i < posCount; ++i) {
      reorderedArgs[i] = std::move(posArgs[i]);
      filledNames[funcArgNames[i + thisSlotOffset]] = "positional";
    }
    for (auto &kw : kwPairs) {
      if (kw.first.empty()) {
        throw TypeError("invalid keyword argument name (empty string)", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      ssize_t paramIdx = -1;
      for (size_t pi = 0; pi < userParamCount; ++pi) {
        if (funcArgNames[pi + thisSlotOffset] == kw.first) {
          paramIdx = static_cast<ssize_t>(pi);
          break;
        }
      }
      if (paramIdx == -1) {
        throw TypeError("function '" + methodName + "' has no parameter named '" + kw.first + "'", GetCurrentFileName(),
                        GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      if (filledNames.count(kw.first)) {
        throw TypeError("parameter '" + kw.first + "' already provided as " + filledNames[kw.first] + " argument",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      reorderedArgs[paramIdx] = std::move(kw.second);
      filledNames[kw.first] = "keyword";
    }
    for (size_t i = 0; i < userParamCount; ++i) {
      if (!filledNames.count(funcArgNames[i + thisSlotOffset])) {
        size_t argIdx = i + thisSlotOffset;
        if (argIdx < funcCode.argDefaults.size()) {
          const auto &def = funcCode.argDefaults[argIdx];
          if (HasArgDefault(def)) {
            reorderedArgs[i] = ConvertConstType(def);
            continue;
          }
        }
        throw TypeError(
          "missing required argument '" + funcArgNames[i + thisSlotOffset] + "' for function '" + methodName + "'",
          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
    }

    // Push the receiver then reordered user args, so CallCode maps
    // vars[0]=this, vars[1..]=user params matching argNames order. Module
    // namespace functions take no receiver: pushing objSlot anyway would
    // leave it unconsumed on the operand stack (CallCode pops exactly
    // funcArgNames.size() slots) and misalign every subsequent instruction.
    if (thisSlotOffset > 0) {
      stack.EmplaceBack(objSlot);
    }
    for (auto &arg : reorderedArgs) {
      stack.EmplaceBack(std::move(arg));
    }
    auto *moduleObject = static_cast<Object *>(callable.GetCallable()->module);
    auto *upvalues = callable.GetCallable()->upvalues;
    // The func slot is not on the operand stack here (dispatch by name);
    // pass the callable copy as the anchor for a generator target.
    Slot closureAnchor = callable;
    CallCode(funcCodeIndex, funcArgNames.size(), moduleObject, upvalues, &closureAnchor);
    return;
  }

  // Neither a declared method nor an attribute-held callable: report the
  // miss with the most specific message the receiver shape allows.
  if (obj->classCodeIndex >= codes_.size() || codes_[obj->classCodeIndex].type != CodeClass) {
    throw AttributeError("object has no class for method call '" + methodName + "'", GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  throw AttributeError(
    al::AppendSuggestion("class '" + codes_[obj->classCodeIndex].name + "' has no method named '" + methodName + "'",
                         SuggestAttrName(obj, methodName)),
    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
}

// Call known built-in method. Stack: [object, arg1, ..., argN]
// Offset packs: (methodId << 24) | argCount. No method name string on stack.
void VM::InstCallBuiltinMethod(ssize_t offset) {
  LOG_D << "offset: " << offset;
  int methodId = static_cast<int>((static_cast<size_t>(offset) >> 24) & 0xFF);
  size_t argsSize = static_cast<size_t>(offset & 0xFFFFFF);

  if (CurrentStack().Size() < argsSize + 1) {
    throw RuntimeError("not enough slots for CallBuiltinMethod. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  // Every builtin dispatched here is a pure container/value op (no parks), so
  // one guard covers the whole dispatch.
  ContainerGuard containerGuard(*this);

  const auto &objSlot = *(CurrentStack().rbegin() + argsSize);

  switch (methodId) {
    case BUILTIN_APPEND: {
      if (objSlot.Type() != SlotObject || argsSize < 1) {
        throw TypeError("list.append() requires a list and an argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      if (!obj->listData) {
        throw TypeError("list.append() called on non-list object", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      {
        Slot &arg = CurrentStack().Back();
        if (obj->listData->intMode) {
          if (arg.IsInt()) {
            obj->listData->intElements.push_back(arg.GetInt());
          } else {
            obj->listData->FlushIntElements();
            obj->listData->elements.push_back(arg);
          }
        } else {
          obj->listData->elements.push_back(arg);
        }
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(Slot::MakeObject(obj));
      return;
    }
    case BUILTIN_POP: {
      if (!objSlot.IsObject()) {
        throw TypeError("list.pop() requires a list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                        GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      if (!obj->listData ||
          (obj->listData->intMode ? obj->listData->intElements.empty() : obj->listData->elements.empty())) {
        throw IndexError("list.pop() on empty list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
      }
      Slot result;
      if (obj->listData->intMode) {
        result = Slot::Int(obj->listData->intElements.back());
        obj->listData->intElements.pop_back();
      } else {
        auto &elements = obj->listData->elements;
        result = std::move(elements.back());
        elements.pop_back();
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    case BUILTIN_CONTAINS: {
      if (objSlot.Type() != SlotObject || argsSize < 1) {
        throw TypeError("contains() requires an object and a key argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      bool found = false;
      if (obj->dictData) {
        found = obj->dictData->entries.Contains(CurrentStack()[CurrentStack().Size() - argsSize]);
      } else if (obj->setData) {
        found = obj->setData->members.Contains(CurrentStack()[CurrentStack().Size() - argsSize]);
      } else {
        throw TypeError("contains() called on non-dict/non-set object", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      NotifyContainerRead(obj, CurrentStack()[CurrentStack().Size() - argsSize]);
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      Slot result;
      result = Slot::Bool(found);
      result = Slot::Bool(found);
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    case BUILTIN_GET: {
      if (objSlot.Type() != SlotObject || argsSize < 1) {
        throw TypeError("dict.get() requires a dict and a key argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      if (!obj->dictData) {
        throw TypeError("dict.get() called on non-dict object", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Slot *found = obj->dictData->entries.Find(CurrentStack()[CurrentStack().Size() - argsSize]);
      if (found == nullptr) {
        throw KeyError("dict.get() key not found: " + ToString(CurrentStack()[CurrentStack().Size() - argsSize]),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(*found);
      return;
    }
    case BUILTIN_PUT: {
      if (objSlot.Type() != SlotObject || argsSize < 2) {
        throw TypeError("dict.put() requires a dict, key, and value", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      if (!obj->dictData) {
        throw TypeError("dict.put() called on non-dict object", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      // Stack: [..., obj, key, val] with val on top
      Slot *oldEntry = ContainerTracked(reinterpret_cast<GcHeader *>(obj))
                         ? obj->dictData->entries.Find(*(CurrentStack().rbegin() + 1))
                         : nullptr;
      Slot oldValue = oldEntry != nullptr ? *oldEntry : Slot::Void();
      obj->dictData->entries.Insert(*(CurrentStack().rbegin() + 1), CurrentStack().Back());
      NotifyContainerWrite(obj, oldEntry != nullptr ? "set" : "add", *(CurrentStack().rbegin() + 1),
                           CurrentStack().Back(), oldValue);
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(Slot::MakeObject(obj));
      return;
    }
    case BUILTIN_ADD: {
      if (objSlot.Type() != SlotObject || argsSize < 1) {
        throw TypeError("set.add() requires a set and an element", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      if (!obj->setData) {
        throw TypeError("set.add() called on non-set object", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      if (!IsLegalContainerKey(CurrentStack().Back())) {
        throw TypeError(
          "set element must be a hashable value type (int, float, bool, str, bytes) or a class instance, not a "
          "container, got: " +
            std::string(GetSlotTypeStr(CurrentStack().Back())),
          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      // A set holds each element once: an add of an element that is already
      // a member changes nothing and raises no event.
      bool inserted = obj->setData->members.Insert(CurrentStack().Back());
      if (inserted) {
        NotifyContainerWrite(obj, "add", CurrentStack().Back(), CurrentStack().Back(), Slot::Void());
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(Slot::MakeObject(obj));
      return;
    }
    case BUILTIN_LEN: {
      if (objSlot.Type() != SlotObject || argsSize != 0) {
        throw TypeError(".len requires an object and no arguments", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      size_t len = 0;
      if (obj->listData) {
        len = obj->listData->Len();
      } else if (obj->dictData) {
        len = obj->dictData->entries.Size();
      } else if (obj->setData) {
        len = obj->setData->members.Size();
      } else {
        throw TypeError(".len() called on object without length", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      Slot result;
      result = Slot::Int(static_cast<ssize_t>(len));
      result = Slot::Int(static_cast<ssize_t>(len));
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    case BUILTIN_REMOVE: {
      if (objSlot.Type() != SlotObject || argsSize < 1) {
        throw TypeError(".remove() requires an object and a key", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      if (obj->dictData) {
        if (!obj->dictData->entries.Erase(CurrentStack().Back())) {
          throw KeyError(".remove() key not found in dict", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
        }
      } else if (obj->setData) {
        if (!obj->setData->members.Erase(CurrentStack().Back())) {
          throw ValueError(".remove() element not found in set", GetCurrentFileName(), GetCurrentLineno(),
                           GetCurrentColStart(), GetCurrentColLen());
        }
      } else {
        throw AttributeError(".remove() called on object without remove support", GetCurrentFileName(),
                             GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(Slot::MakeObject(obj));
      return;
    }
    default:
      throw RuntimeError("unknown builtin method ID: " + std::to_string(methodId), GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

// Call method with explicit target class (ParentClass.method())
// Stack: [object, methodName, args...]
// Offset: number of arguments (excluding implicit this)
void VM::InstCallMethodExplicit(ssize_t offset) {
  LOG_D << "offset: " << offset;
  // Same arg-count cap rationale as InstCallMethod.
  if (offset < 0 || offset > 0xFFFFFF) {
    throw RuntimeError("invalid argument count for CallMethodExplicit", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  size_t argsSize = static_cast<size_t>(offset);

  // Stack layout (from compiler): [obj, targetClassName, methodName, args...]
  // Total items on stack: argsSize + 3

  if (CurrentStack().Size() < argsSize + 3) {
    throw RuntimeError("not enough slots for CallMethodExplicit. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Read from stack top using rbegin (same pattern as InstCallMethod):
  // stack top = last arg, then more args, then methodName, targetClassName, obj
  auto &callerStack = CurrentStack();

  // methodName is at position (argsSize + 0) from top (just below args)
  Slot methodNameSlot = *(callerStack.rbegin() + argsSize);
  if (methodNameSlot.Type() != SlotString) {
    throw TypeError("expected string slot for methodName in CallMethodExplicit", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // targetClassName is at position (argsSize + 1) from top
  Slot targetClassNameSlot = *(callerStack.rbegin() + argsSize + 1);
  if (targetClassNameSlot.Type() != SlotString) {
    throw TypeError("expected string slot for targetClassName in CallMethodExplicit", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // obj is at position (argsSize + 2) from top
  Slot objSlot = *(callerStack.rbegin() + argsSize + 2);
  if (objSlot.Type() != SlotObject) {
    throw TypeError("expected object slot for CallMethodExplicit, got: " + std::string(GetSlotTypeStr(objSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (objSlot.GetPtr() == nullptr) {
    throw RuntimeError("null object in CallMethodExplicit", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }

  Object *obj = static_cast<Object *>(objSlot.GetPtr());
  const std::string &methodName = methodNameSlot.GetString()->c_str() ? methodNameSlot.GetString()->c_str() : "";
  const std::string &targetClassName =
    targetClassNameSlot.GetString()->c_str() ? targetClassNameSlot.GetString()->c_str() : "";

  // Resolve the target class. The compiler prefixes the defining module
  // before a unit separator when the import binding knows it (module\x1fclass):
  // two modules can define classes with one name, and a bare-name scan hands
  // the call to whichever same-named module loaded last - which recurses when
  // the subclass carries the parent's name. Scoped lookup first, the bare
  // name scan second (entry-script classes and other unqualified targets).
  std::string bareTargetClassName = targetClassName;
  size_t targetClassIndex = 0;
  {
    const size_t sep = targetClassName.find('\x1f');
    if (sep != std::string::npos) {
      const std::string definingModule = targetClassName.substr(0, sep);
      bareTargetClassName = targetClassName.substr(sep + 1);
      targetClassIndex = FindClassInModuleRange(definingModule, bareTargetClassName);
    }
  }
  if (targetClassIndex == 0) {
    targetClassIndex = FindClassCodeIndex(bareTargetClassName);
  }
  if (targetClassIndex == 0) {
    throw NameError("target class '" + bareTargetClassName + "' not found", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }

  // Use pre-computed method table for direct lookup (no MRO needed for explicit call)
  size_t methodCodeIndex = 0;
  bool foundMethod = false;

  const auto &methodTableFlat = codes_[targetClassIndex].methodTableFlat;
  uint32_t methodId = InternName(methodName);
  auto *methodVal = methodTableFlat.Find(methodId);
  if (methodVal != nullptr) {
    methodCodeIndex = *methodVal;
    foundMethod = true;
  }

  if (!foundMethod) {
    throw AttributeError(al::AppendSuggestion("class '" + bareTargetClassName + "' has no method '" + methodName + "'",
                                              SuggestAttrName(obj, methodName)),
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Create new frame for method call
  const auto &methodCode = codes_[methodCodeIndex];
  // Capture the caller's call-site position before the frame switch:
  // after PushFrame the position helpers read the callee frame.
  const int callerLineno = GetCurrentLineno();
  const int callerColStart = GetCurrentColStart();
  const int callerColLen = GetCurrentColLen();
  E().frame_ = PushFrame(methodCodeIndex);
  E().frame_->type = CodeFunction;
  // Bind the method's captured upvalues from the receiver's per-instance
  // closure (same contract as InstCallMethod). The closure lookup keys on the
  // receiver's own class layout; an inherited free-var method whose defining
  // scope is gone has no instance closure and fails loudly below instead of
  // faulting on a null upvalue array.
  if (!methodCode.freeVarNames.empty()) {
    CallableExt *methodClosure = FindMethodClosureWithUpvalues(obj, methodId);
    if (methodClosure == nullptr) {
      throw RuntimeError("method '" + methodName + "' of '" + targetClassName +
                           "' captures free variables but no instance closure is "
                           "available (the instance must be created while the captured variable is still in scope)",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    methodClosure->retain();
    E().frame_->upvalues = methodClosure->upvalues;
    E().frame_->retainedCallable = Slot::Function(methodClosure);
  }

  // Set moduleObject - use the defining module of the class that OWNS the
  // method. For explicit parent calls the target class is usually the owner;
  // when the target inherited the method cross-module (linked table entry)
  // the owner is the parent's class, whose imports the body was compiled
  // against.
  {
    size_t ownerIdx = targetClassIndex;
    size_t methodOwner = methodCode.parentClassCodeIndex;
    if (methodOwner != 0 && methodOwner < codes_.size() && codes_[methodOwner].type == CodeClass) {
      ownerIdx = methodOwner;
    }
    if (ownerIdx < codes_.size() && codes_[ownerIdx].definingModulePtr_ != 0) {
      E().frame_->moduleObject = reinterpret_cast<Object *>(codes_[ownerIdx].definingModulePtr_);
    } else {
      Object *foundModule = nullptr;
      {
        ContainerGuard containerGuard(*this);
        auto *modPtr = classDefiningModule_.Find(ownerIdx);
        if (modPtr != nullptr) {
          foundModule = *modPtr;
        }
      }
      if (foundModule != nullptr) {
        E().frame_->moduleObject = foundModule;
      } else {
        for (int fi = static_cast<int>(E().frameDepth_) - 2; fi >= 0; --fi) {
          if (E().frameStack_[fi].moduleObject != nullptr) {
            E().frame_->moduleObject = E().frameStack_[fi].moduleObject;
            break;
          }
        }
      }
    }
  }

  // Push 'this' (the object) as first argument
  if (argsSize + 1 > methodCode.argNames.size()) {
    throw TypeError("method '" + methodName + "' arguments size(" + std::to_string(argsSize) +
                      ") should not exceed parameters size(" + std::to_string(methodCode.argNames.size() - 1) + ").",
                    GetCurrentFileName(), callerLineno, callerColStart, callerColLen);
  }
  E().frame_->vars[0] = objSlot;

  // Copy positional arguments from callerStack (same rbegin pattern as InstCallMethod)
  for (size_t i = 0; i < argsSize; ++i) {
    E().frame_->vars[i + 1] = *(callerStack.rbegin() + argsSize - 1 - i);
  }

  // Fill default values for omitted arguments (vars[0] is 'this', user params start at vars[1])
  size_t paramsSize = methodCode.argNames.size();
  for (size_t i = argsSize + 1; i < paramsSize; ++i) {
    const auto &defaultVal = methodCode.argDefaults[i];
    if (!HasArgDefault(defaultVal)) {
      throw TypeError("missing required argument '" + methodCode.argNames[i] + "' for method '" + methodName + "'",
                      GetCurrentFileName(), callerLineno, callerColStart, callerColLen);
    }
    E().frame_->vars[i] = ConvertConstType(defaultVal);
  }
  ValidateParamTypes(methodCode, *E().frame_, argsSize + 1, callerLineno, callerColStart, callerColLen);

  if (traceActive_) {
    E().lastTraceLineno_ = 0;
    CallTraceHook("call", Slot::String(InternString(methodName.c_str())));
  }

  // Restore closure for inherited methods (same logic as CallMethod)
  size_t parentClassCodeIndex = methodCode.parentClassCodeIndex;
  if (parentClassCodeIndex != 0 && parentClassCodeIndex != targetClassIndex) {
    const Code &parentClassCode = codes_[parentClassCodeIndex];
    for (size_t i = 0; i < parentClassCode.symbols.size(); ++i) {
      const std::string &symName = parentClassCode.symbols[i];
      Slot slot;
      bool hasValidSlot = false;

      if (i < parentClassCode.constants.size() && parentClassCode.constants[i].type != End) {
        slot = ConvertConstType(parentClassCode.constants[i]);
        hasValidSlot = true;
      } else {
        for (size_t c = parentClassCodeIndex + 1; c < codes_.size(); ++c) {
          if (codes_[c].type == CodeClass && codes_[c].name == symName) {
            auto *callable = new CallableExt();
            callable->codeIndex = c;
            callable->module = nullptr;
            slot = Slot::Class(callable);
            hasValidSlot = true;
            break;
          }
        }
      }

      if (hasValidSlot) {
        E().frame_->Names()[symName] = slot;
      }
    }
    LOG_D << "CallMethodExplicit: restored closure from parent class " << parentClassCode.name;
  }

  // Pop all items from caller stack: args + methodName + targetClassName + obj = argsSize + 3
  for (size_t i = 0; i < argsSize + 3; ++i) {
    callerStack.PopBack();
  }

  E().AnchorIP();

  LOG_D << "Call method explicit: " << targetClassName << "." << methodName << " on object of class " << obj->className;
}

// Unary tilde: bitwise NOT on int, list reverse (~arr)
// Guiding-error helper: closest known attribute/method name on an object
// (class instances, class objects, and module namespaces alike). Candidates
// come from the class layout's interned attribute ids and the object's own
// attrs map. Error-path only.
std::string VM::SuggestAttrName(Object *obj, const std::string &name) {
  if (obj == nullptr) {
    return "";
  }
  std::vector<std::string> candidates;
  if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size()) {
    for (uint32_t id : codes_[obj->classCodeIndex].symInternIds) {
      candidates.push_back(NameFromId(id));
    }
  }
  obj->attrs.ForEach([&candidates, this](const uint32_t &id, Slot &) { candidates.push_back(NameFromId(id)); });
  return al::SuggestName(name, candidates);
}

// Captures the active executor frames innermost-first as plain
// (code-table index, pc) pairs. At most maxFrames entries are kept;
// totalDepth records the frame depth at capture time so a renderer can
// report the dropped tail. Frames resolve through the code table on read -
// the table only grows, so an index stays valid for the process lifetime.
void VM::CaptureAlangStackFrames(ExceptionCallStack &out, size_t maxFrames) {
  out.frameCount = 0;
  out.totalDepth = E().frameDepth_;
  for (ssize_t depth = static_cast<ssize_t>(E().frameDepth_) - 1; depth >= 0; --depth) {
    if (out.frameCount >= maxFrames) {
      break;
    }
    const Frame &frame = E().frameStack_[depth];
    out.frames[out.frameCount++] = ExceptionFrame{frame.code, frame.pc};
  }
}

// Renders a captured call stack in the uncaught-report format. The
// throw-point frame intentionally repeats the ReportException header line --
// it anchors the innermost position in the chain.
std::string VM::RenderAlangStackFrames(const ExceptionCallStack &stack) {
  if (stack.frameCount == 0) {
    return "";
  }
  std::string out = "Stack trace (most recent call first):\n";
  for (size_t i = 0; i < stack.frameCount; ++i) {
    const ExceptionFrame &frame = stack.frames[i];
    if (frame.codeIndex >= codes_.size()) {
      continue;
    }
    const Code &code = codes_[frame.codeIndex];
    std::string fnName = (code.type == CodeModule || code.name.empty()) ? std::string("<main>") : code.name;
    int lineno = 0;
    if (frame.pc > 0 && frame.pc <= code.insts.size()) {
      lineno = static_cast<int>(code.insts[frame.pc - 1].lineno);
    }
    out += "  at " + fnName + " (" + code.sourceFile + ":" + std::to_string(lineno) + ")\n";
  }
  if (stack.totalDepth > stack.frameCount) {
    out += "  ... (" + std::to_string(stack.totalDepth - stack.frameCount) + " more frames)\n";
  }
  return out;
}

void VM::TakeExceptionCallStack(Exception &ex, ExceptionCallStack &out) {
  if (ex.hasCapturedFrames()) {
    out = ex.capturedFrames();
    return;
  }
  if (E().frameDepth_ > 0) {
    CaptureAlangStackFrames(out);
    ex.setCapturedFrames(out);
  }
}

void VM::AttachExceptionCallStack(ExceptionInfo *info) {
  if (info == nullptr || info->stack.frameCount != 0 || E().frameDepth_ <= 0) {
    return;
  }
  CaptureAlangStackFrames(info->stack);
}

// Top-level uncaught-exception call stack: walk the active executor frames
// innermost-first and render "at <function> (<file>:<line>)" per frame, same
// frame->code/pc source mapping as the watchdog's coroutine stack dump.
// AL_STACKTRACE=0/off/false opts out (default on).
std::string VM::FormatAlangStackTrace(size_t maxFrames) {
  const char *env = std::getenv("AL_STACKTRACE");
  if (env != nullptr) {
    std::string val = env;
    for (char &c : val) {
      c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    }
    if (val == "0" || val == "off" || val == "false") {
      return "";
    }
  }
  if (E().frameDepth_ <= 0) {
    return "";
  }
  ExceptionCallStack stack;
  CaptureAlangStackFrames(stack, maxFrames);
  return RenderAlangStackFrames(stack);
}

// Parameter-annotation validation. providedArgs counts the
// arguments the caller supplied (including an explicit receiver slot for
// methods); defaults filled from the Code are trusted (the compiler built
// them). Builtin annotations match slot tags; class annotations walk the
// parent-class chain. Note: no numeric promotion (annotation rules are
// strict both ways, matching variable annotations).
bool VM::SlotMatchesClass(const Slot &val, const std::string &expected) {
  if (!val.IsObject() || val.GetPtr() == nullptr) {
    return false;
  }
  auto *obj = static_cast<Object *>(val.GetPtr());
  // Instance-of against the class chain: the argument's own class code plus
  // every ancestor reachable through baseClassCodeIndexes (populated by the
  // class linking step at definition time, so a defined instance always has
  // the chain available). A bounded breadth-first walk covers multiple
  // inheritance; the bound keeps a malformed chain from spinning.
  std::vector<int> toVisit{static_cast<int>(obj->classCodeIndex)};
  std::set<int> visited;
  for (size_t qi = 0; qi < toVisit.size() && qi < 64; ++qi) {
    const int cur = toVisit[qi];
    if (cur <= 0 || cur >= static_cast<int>(codes_.size())) {
      continue;
    }
    if (!visited.insert(cur).second) {
      continue;
    }
    if (codes_[static_cast<size_t>(cur)].name == expected) {
      return true;
    }
    for (size_t baseIdx : codes_[static_cast<size_t>(cur)].baseClassCodeIndexes) {
      const int base = static_cast<int>(baseIdx);
      if (base > 0 && base < static_cast<int>(codes_.size())) {
        toVisit.push_back(base);
      }
    }
  }
  return false;
}

// The element annotation for parameter position idx of a parameterized
// container annotation: the nested structured annotation when present, else
// the plain name; wildcard positions yield an unconstrained annotation.
static TypeAnnotation ElementAnnotationOf(const TypeAnnotation &ann, size_t idx) {
  if (idx < ann.paramAnnotations.size() && !ann.paramAnnotations[idx].baseType.empty()) {
    return ann.paramAnnotations[idx];
  }
  TypeAnnotation plain;
  if (idx < ann.paramTypes.size() && ann.paramTypes[idx] != "*") {
    plain.baseType = ann.paramTypes[idx];
  }
  return plain;
}

// Render an annotation back to source form ("list[int]", "dict[str, int]")
// for mismatch messages; mirrors the compiler's renderer closely enough for
// diagnostics (nested annotations recurse through paramAnnotations).
static std::string RenderAnnotation(const TypeAnnotation &ann) {
  std::string s = ann.baseType;
  if (!ann.paramTypes.empty()) {
    s += "[";
    for (size_t i = 0; i < ann.paramTypes.size(); ++i) {
      if (i > 0) {
        s += ", ";
      }
      if (i < ann.paramAnnotations.size() && !ann.paramAnnotations[i].baseType.empty()) {
        s += RenderAnnotation(ann.paramAnnotations[i]);
      } else {
        s += ann.paramTypes[i];
      }
    }
    s += "]";
  }
  return s;
}

bool VM::ValidateElementValue(const Slot &val, const TypeAnnotation &ann, std::string *mismatch) {
  const std::string &base = ann.baseType;
  if (base.empty() || ann.wildcard) {
    return true;  // unconstrained position (wildcard or unannotated element)
  }
  std::string got;
  bool ok = true;
  if (base == "int") {
    ok = val.Type() == SlotInt;
    got = GetSlotTypeStr(val);
  } else if (base == "float") {
    ok = val.Type() == SlotFloat;
    got = GetSlotTypeStr(val);
  } else if (base == "bool") {
    ok = val.Type() == SlotBool;
    got = GetSlotTypeStr(val);
  } else if (base == "str" || base == "string") {
    ok = val.IsString();
    got = GetSlotTypeStr(val);
  } else if (base == "bytes") {
    ok = val.IsBytes();
    got = GetSlotTypeStr(val);
  } else if (base == "list") {
    ok = val.IsObject() && val.GetPtr() != nullptr && static_cast<Object *>(val.GetPtr())->listData != nullptr;
    got = GetSlotTypeStr(val);
    if (ok && !ann.paramTypes.empty()) {
      auto *listObj = static_cast<Object *>(val.GetPtr());
      auto *listData = listObj->listData;
      TypeAnnotation elemAnn = ElementAnnotationOf(ann, 0);
      if (listData->intMode) {
        // The compact all-int representation: every element is an int64, so
        // the list passes an int element annotation and fails any other.
        if (elemAnn.baseType.empty() || elemAnn.wildcard) {
          return true;
        }
        if (elemAnn.baseType != "int") {
          ok = false;
          got = "int";
        }
      } else {
        for (const Slot &elem : listData->elements) {
          if (!ValidateElementValue(elem, elemAnn, &got)) {
            ok = false;
          }
        }
      }
    }
  } else if (base == "set") {
    ok = val.IsObject() && val.GetPtr() != nullptr && static_cast<Object *>(val.GetPtr())->setData != nullptr;
    got = GetSlotTypeStr(val);
    if (ok && !ann.paramTypes.empty()) {
      auto *setObj = static_cast<Object *>(val.GetPtr());
      TypeAnnotation elemAnn = ElementAnnotationOf(ann, 0);
      setObj->setData->members.ForEach([&](const Slot &elem) {
        if (!ValidateElementValue(elem, elemAnn, &got)) {
          ok = false;
        }
      });
    }
  } else if (base == "dict") {
    ok = val.IsObject() && val.GetPtr() != nullptr && static_cast<Object *>(val.GetPtr())->dictData != nullptr;
    got = GetSlotTypeStr(val);
    if (ok && ann.paramTypes.size() >= 2) {
      auto *dictObj = static_cast<Object *>(val.GetPtr());
      TypeAnnotation keyAnn = ElementAnnotationOf(ann, 0);
      TypeAnnotation valAnn = ElementAnnotationOf(ann, 1);
      dictObj->dictData->entries.ForEach([&](const Slot &key, const Slot &value) {
        if (!ValidateElementValue(key, keyAnn, &got)) {
          ok = false;
        }
        if (!ValidateElementValue(value, valAnn, &got)) {
          ok = false;
        }
      });
    }
  } else if (!base.empty() && isupper(static_cast<unsigned char>(base[0]))) {
    ok = SlotMatchesClass(val, base);
    got = val.IsObject() && val.GetPtr() != nullptr ? static_cast<Object *>(val.GetPtr())->className
                                                    : std::string(GetSlotTypeStr(val));
  } else {
    return true;  // tensor/void and other bases: no element check in this pass
  }
  if (!ok && mismatch != nullptr) {
    *mismatch = got;
  }
  return ok;
}

void VM::ValidateParamTypes(const Code &code, const Frame &frame, size_t providedArgs, int callLineno, int callColStart,
                            int callColLen) {
  if (code.argTypes.empty() && code.argClassTypes.empty()) {
    return;
  }
  for (size_t i = 0; i < providedArgs && i < code.argNames.size(); ++i) {
    const Slot &val = frame.vars[i];
    std::string mismatch;
    if (i < code.argClassTypes.size() && !code.argClassTypes[i].empty()) {
      // User-class annotation: the argument must be an instance of that
      // class or of a subclass (the class chain walk covers multiple
      // inheritance).
      const std::string &expected = code.argClassTypes[i];
      if (!SlotMatchesClass(val, expected)) {
        std::string mismatch = "<invalid>";
        if (val.IsObject() && val.GetPtr() != nullptr) {
          mismatch = static_cast<Object *>(val.GetPtr())->className;
        } else {
          mismatch = std::string(GetSlotTypeStr(val));
        }
        throw TypeError("parameter '" + code.argNames[i] + "' expects class '" + expected + "', got '" + mismatch + "'",
                        GetCurrentFileName(), callLineno, callColStart, callColLen);
      }
      continue;
    }
    if (i >= code.argTypes.size() || code.argTypes[i] == End) {
      continue;
    }
    bool ok = false;
    std::string expectedName;
    switch (code.argTypes[i]) {
      case ConstType_int:
        ok = val.Type() == SlotInt;
        expectedName = "int";
        break;
      case ConstType_float:
        ok = val.Type() == SlotFloat;
        expectedName = "float";
        break;
      case ConstType_bool:
        ok = val.Type() == SlotBool;
        expectedName = "bool";
        break;
      case ConstType_str:
        ok = val.IsString();
        expectedName = "str";
        break;
      case ConstType_bytes:
        ok = val.IsBytes();
        expectedName = "bytes";
        break;
      case ConstType_list:
        ok = val.IsObject() && val.GetPtr() != nullptr && static_cast<Object *>(val.GetPtr())->listData != nullptr;
        expectedName = "list";
        break;
      case ConstType_set:
        ok = val.IsObject() && val.GetPtr() != nullptr && static_cast<Object *>(val.GetPtr())->setData != nullptr;
        expectedName = "set";
        break;
      case ConstType_dict:
        ok = val.IsObject() && val.GetPtr() != nullptr && static_cast<Object *>(val.GetPtr())->dictData != nullptr;
        expectedName = "dict";
        break;
      case ConstType_void:
        ok = val.Type() == SlotVoid;
        expectedName = "void";
        break;
      default:
        ok = true;
        break;  // fstr/tensor: no runtime tag check in this pass
    }
    if (ok && i < code.argAnnotations.size() && !code.argAnnotations[i].paramTypes.empty()) {
      // Parameterized container annotation: the shape matched, now the
      // elements (list/set members, dict keys+values) must satisfy the
      // element annotations. The check walks the whole container once per
      // call - the cost is bounded by the argument's own size and applies
      // only to annotated container parameters.
      std::string elemMismatch;
      if (!ValidateElementValue(val, code.argAnnotations[i], &elemMismatch)) {
        throw TypeError("parameter '" + code.argNames[i] + "' expects '" + RenderAnnotation(code.argAnnotations[i]) +
                          "', got element '" + elemMismatch + "'",
                        GetCurrentFileName(), callLineno, callColStart, callColLen);
      }
    }
    if (!ok) {
      throw TypeError("parameter '" + code.argNames[i] + "' expects '" + expectedName + "', got '" +
                        std::string(GetSlotTypeStr(val)) + "'",
                      GetCurrentFileName(), callLineno, callColStart, callColLen);
    }
  }
}

Slot *VM::FindLoadedName(const std::string &str, bool *fromFrameVars) {
  if (fromFrameVars != nullptr) {
    *fromFrameVars = false;
  }
  uint32_t internId = FindNameId(str);
  for (ssize_t depth = static_cast<ssize_t>(E().frameDepth_) - 1; depth >= 0; --depth) {
    Frame &frame = E().frameStack_[depth];
    auto *names = frame.names.get();
    if (names) {
      auto nameIter = names->find(str);
      if (nameIter != names->end()) {
        Slot *slot = &nameIter->second;
        return slot;
      }
    }
    auto *symIdxVal = codes_[frame.code].symbolIndexFlat.Find(internId);
    if (symIdxVal == nullptr) {
      if (frame.moduleObject != nullptr) {
        if (internId != kUnknownNameId) {
          auto *found = frame.moduleObject->attrs.Find(internId);
          if (found != nullptr) {
            return found;
          }
        }
      }
      continue;
    }
    auto index = static_cast<size_t>(*symIdxVal);
    if (index < frame.vars.size() && frame.vars[index].Type() != SlotInvalid && frame.vars[index].Type() != SlotEnd) {
      if (fromFrameVars != nullptr) {
        *fromFrameVars = true;
      }
      return &frame.vars[index];
    }
    if (!frame.vars.empty() && frame.vars[0].Type() == SlotObject) {
      Object *obj = static_cast<Object *>(frame.vars[0].GetPtr());
      if (obj != nullptr && internId != kUnknownNameId) {
        // Search flatAttrs first (always current - IC stores write here directly)
        if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() && !obj->flatAttrs.empty()) {
          auto &classCode = codes_[obj->classCodeIndex];
          for (size_t fi = 0; fi < classCode.symInternIds.size() && fi < obj->flatAttrs.size(); ++fi) {
            if (classCode.symInternIds[fi] == internId) {
              return &obj->flatAttrs[fi];
            }
          }
        }
        auto *found = obj->attrs.Find(internId);
        if (found != nullptr) {
          return found;
        }
      }
    }
    if (frame.moduleObject != nullptr) {
      if (internId != kUnknownNameId) {
        auto *found = frame.moduleObject->attrs.Find(internId);
        if (found != nullptr) {
          return found;
        }
      }
    }
  }
  return nullptr;
}

SlotStack &VM::CurrentStack() { return E().frame_->slots; }

// Push a new frame onto the stack. Grows E().frameStack_ if capacity is exceeded.
// Sets all frame fields from the Code at codeIndex. After warmup, grow is rare.

std::unordered_map<std::string, Slot> &VM::names() { return E().frame_->Names(); }

std::vector<Slot> &VM::LocalVars() { return E().frame_->vars; }
std::vector<Slot> &VM::GlobalVars() { return E().frameStack_.front().vars; }

GcStringPool &VM::stringPool() { return stringPool_; }

void VM::PrepareArguments(Frame &topFrame, const std::vector<Argument> &args) {
  constexpr size_t codeIndex = 0;
  if (singleFunctionMode_) {
    const auto &code = codes()[codeIndex];
    topFrame.type = code.type;
    // Initialize arguments.
    const auto &argIndexes = code.argIndexes;
    CHECK_IF_FAIL(args.size() == argIndexes.size());
    for (size_t i = 0; i < args.size(); ++i) {
      auto argIndex = argIndexes[i];
      topFrame.vars[argIndex] = args[i];
      AddGraphParameter(code, args[i]);
      LOG_D << "Bind argument, arg[" << i << "]: " << ToString(args[i]);
    }
  }
}

void VM::ReleaseExitHandlerAnchor(HeapFrame *mainCoro) {
  if (exitHandlerAnchorHeld_) {
    exitHandlerAnchorHeld_ = false;
    GcUnref(reinterpret_cast<GcHeader *>(mainCoro));
  }
}

Result VM::Run(const std::vector<Argument> &args) {
  if (codes().empty()) {
    throw RuntimeError("no executable code", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  currentForDump_ = this;
  // Set entry script directory as primary module search path (replaces cwd).
  // A --code entry has no script directory: modules resolve against the
  // current working directory (matching a script run from it), which also
  // lets reload find the source file of a search-path module.
  std::string entryDir = std::filesystem::path(filename_).parent_path().string();
  if (entryDir.empty()) {
    std::error_code ec;
    entryDir = std::filesystem::current_path(ec).string();
    if (ec) {
      entryDir = ".";
    }
  }
  nativeModuleLoader_.SetEntryDirectory(entryDir);

  constexpr size_t codeIndex = 0;
  const auto &topCode = codes()[codeIndex];

  // Initialize frame stack with one pre-allocated slot for the initial module frame.
  E().frameStack_.clear();
  E().frameStack_.resize(64);
  E().frameDepth_ = 0;
  E().frame_ = PushFrame(codeIndex);
  E().frame_->type = CodeModule;
  // Give the entry module a namespace object (same lifetime model as imported
  // modules) so top-level DefineFunc captures a non-null defining module.
  // Without it, entry-module functions resolve LOAD_GLOBAL/STORE_GLOBAL through
  // the coroutine-root fallback (GlobalSyms()/GlobalVars()), which uses the
  // WRONG module's symbol table inside coroutines rooted at an imported module
  // (e.g. `co core.AgentTurn(...)` running a repl.al event listener) and throws
  // "global symbol offset out of bounds".
  auto *entryNamespace = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(entryNamespace));  // covers E().frame_->moduleObject below
  // Structural anchor for the trial-deletion collector (see kModuleNsFlag):
  // the entry namespace outlives every frame that references it weakly.
  entryNamespace->header.sweepGrace.fetch_or(kModuleNsFlag, std::memory_order_relaxed);
  entryNamespace->className = topCode.name;
  entryNamespace->classCodeIndex = codeIndex;
  E().frame_->moduleObject = entryNamespace;
  // GC root for the namespace: moduleCache_ is traced by the collector and
  // keeps the object (and thus every entry-module global) alive even after the
  // main coroutine's frame is torn down, so exit handlers can still read
  // entry-module globals through the module-attr path.
  moduleCache_[codeIndex] = Slot::MakeObject(entryNamespace);
  for (size_t i = 0; i < topCode.symbols.size(); ++i) {
    E().frame_->SymbolIndex()[topCode.symbols[i]] = static_cast<ssize_t>(i);
  }
  if (singleFunctionMode_) {
    StartGraph(topCode);
    PrepareArguments(E().frameStack_[0], args);
  }

  // Go-like scheduler: main code runs as a HeapFrame (coroutine) via RunCoroUntilDone.
  // This replaces the old inline dispatch loop - the scheduler handles instruction dispatch,
  // I/O pumping, and cooperative multitasking among all ready coroutines.

  // Runtime diagnostics classify as [AL3xxx] for the rest of the run.
  frontend::DiagStageGuard stageGuard{frontend::DiagStage::Runtime};

  // The sysmon thread (sysmon.{h,cc}) is the coroutine runtime's service
  // thread, a design cousin of Go's sysmon: it polls the registered executors
  // every 500us and preempts slices that outlive AL_CO_PREEMPT_MS (targeted
  // SIGURG), retakes local queues stranded by long native calls, and nudges
  // stuck GC safepoints. This observation loop is the slice fair-share
  // authority, so the thread starts unconditionally. The classic watchdog
  // hang-abort checks (stale timer in basic mode, heartbeat stall in full
  // mode; AL_VM_WATCHDOG) ride on the same thread at a 500ms cadence -
  // AL_VM_WATCHDOG=off silences only those abort checks.
#ifndef _WIN32
  // Must precede Start(): the sysmon's first poll can already observe the
  // main executor's slice and targets vmPthread_. (mainThreadId_ was already
  // recorded by the constructor; Run must not rewrite it - a host thread may
  // be comparing against it inside EnsureExecBound concurrently.)
  vmPthread_ = pthread_self();
#endif
  sysmonActive_ = true;
  // Arm the wall-clock run budget (--timeout-ms / --agent bundle): the
  // dispatch cadence turns a soft budget into a catchable
  // BudgetExceededError; the sysmon poll turns a hard budget into the
  // watchdog terminal (covers expiry inside a native call).
  if (timeoutBudgetMs_ > 0) {
    runBudgetDeadline_.store(std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutBudgetMs_),
                             std::memory_order_relaxed);
  }
  // Parallel runtime (AL_CO_MN forms; AL_CO_MAXPROCS is the pool ceiling -
  // MnConfigure MUST precede sysmon_.Start: the poll loop reads vm_->sched_
  // (retake scan, GC nudge) and would race the scheduler allocation below.
  MnConfigure();
  sysmon_.Start(WatchdogTimeoutSec() * 1000, this);
  // Async preemption plumbing (SIGURG): installed unconditionally like the
  // dump trigger (Start installs the dump handler on POSIX; this explicit
  // call covers Windows and re-runs are idempotent). Signaling a thread that
  // never consumes the flag (no VM work) is harmless - the flag stays set
  // until the thread runs VM code.
  SysMon::InstallDumpRequestSignalHandler();
  SysMon::InstallAsyncPreemptSignalHandler();
  MnStartWorkers();

  HeapFrame *mainCoro = GcNew<HeapFrame>();
  // The main coroutine owns scheduling id 1: the id is assigned at creation,
  // before any spawned coroutine can exist, so sys.coroId() in the main body
  // reads 1 regardless of which executor slices first (the SPEC pins main to
  // 1; a first-slice assignment handed id 1 to whichever coroutine a worker
  // picked first under parallel scheduling).
  mainCoro->logCoroId = coroLogIdSeq_.fetch_add(1, std::memory_order_relaxed) + 1;
  mainCoro->ForceState(CORO_READY);
  mainCoro->stack.reserve(32);
  mainCoro->stack.push_back(std::move(E().frameStack_[0]));
  mainCoro->stack.resize(32);
  mainCoro->stackDepth = 1;
  if (memdbg::MemDebugOn() && mainCoro->stackDepth > 0) {
    mainCoro->suspendPc = mainCoro->stack[mainCoro->stackDepth - 1].pc;
    mainCoro->suspendCode = mainCoro->stack[mainCoro->stackDepth - 1].code;
  }
  // GcRef for the readyQueue_ ownership. RunCoroUntilDone's cleanup GcUnref's
  // DONE coroutines, balancing this ref so mainCoro is freed when it finishes.
  // Without this, mainCoro's refcount stays 0 and GcUnref is a no-op, leaking
  // the entire main execution stack (frames, vars, module objects).
  GcRef(reinterpret_cast<GcHeader *>(mainCoro));
  // queuePinned marks the reference above as the readyQueue_ entry backing
  // (FinishCoro consumes it; re-enqueues during park/run cycles reuse it).
  mainCoro->queuePinned.store(true, std::memory_order_relaxed);
  readyQueue_.push_back(mainCoro);
  mainCoro_ = mainCoro;
  // The exit-handler window anchor is installed by FinishCoro when main
  // completes (see exitHandlerAnchorHeld_): that is the point where the
  // ownership unref below-in-FinishCoro would otherwise free main's frame,
  // while the handler slices' module-var sync still resolves its partner
  // through mainCoro_ after Run() unwinds into the catch paths. The anchor
  // is released after RunExitHandlers on every exit path below.
  E().frameStack_.clear();
  E().frameDepth_ = 0;
  // Module-API host handshake: a host thread waiting to drive ALang on its
  // own exec polls this flag (load-acquire) - the release store pairs with
  // it and publishes everything written above (module namespace, scheduler,
  // mainCoro_) without any other synchronization edge.
  runReady_.store(true, std::memory_order_release);

  Slot runResult = Slot::Void();
  try {
    runResult = RunCoroUntilDone(mainCoro);
  } catch (const std::bad_alloc &) {
    sysmon_.Stop();
    sysmonActive_ = false;
    MnShutdownWorkers(false);
    // GC heap exhausted: release everything first so report/exit paths can
    // allocate, then report as a typed fatal error (typed MemoryError).
    int line = GetCurrentLineno();
    std::string fn = filename();
    EmergencyReleaseAll();
    ::ReportException(fn, line, 0, 1, "MemoryError", "out of memory");
    RunExitHandlers();
    ReleaseExitHandlerAnchor(mainCoro);
    exit(EXIT_FAILURE);
  } catch (Exception &ex) {
    if (CoroTraceEnabled()) {
      std::fprintf(stderr,
                   "[COROTRACE] run-catch class=%s msg=%.80s valType=%d "
                   "redeliv=%d tid=%s\n",
                   ex.className().c_str(), ex.what(), (int)ex.value().Type(), (int)ex.isCoroFaultRedelivery(),
                   GetTidStr().c_str());
    }
    sysmon_.Stop();
    sysmonActive_ = false;
    // SystemExit: throw from sys.exit()/exit() - exit with the requested code
    // instead of reporting an error. The .code attribute defaults to 0.
    if (ex.className() == "SystemExit") {
      int code = 0;
      auto it = ex.extAttrs().find("code");
      if (it != ex.extAttrs().end() && it->second.kind == ExceptionAttrValue::INT) {
        code = static_cast<int>(it->second.intVal);
      }
      // Abandon mode: exit() must terminate even when live coroutines keep
      // requeueing themselves on the workers (drain would never finish).
      MnShutdownWorkers(false);
      RunExitHandlers();
      ReleaseExitHandlerAnchor(mainCoro);
      EmergencyReleaseAll();
      exit(code);
    }
    // Strip "unhandled exception in coroutine: " prefix added by RunCoroSlice
    // for the main coroutine - main errors should use the original format.
    std::string msg = ex.what();
    const std::string kCoroPrefix = "unhandled exception in coroutine: ";
    if (msg.size() >= kCoroPrefix.size() && msg.compare(0, kCoroPrefix.size(), kCoroPrefix) == 0) {
      msg = msg.substr(kCoroPrefix.size());
    }
    int line = ex.lineno() != -1 ? ex.lineno() : GetCurrentLineno();
    int colStart = ex.colStart();
    int colLen = ex.colLen();
    std::string fn = !ex.filename().empty() ? ex.filename() : filename();
    std::string className = ex.className();
    // the uncaught report preserves the original throw
    // shape. The slice-level rethrow composes its message via ToString(value),
    // which embeds position for exception values, so prefer the ExceptionInfo
    // carried by the thrown slot (raw message, original position, true class
    // name - "Exception" root renders without the class segment).
    if (ex.value().Type() == SlotException && ex.value().GetException() != nullptr) {
      auto *info = ex.value().GetException();
      msg = info->message;
      className = info->className;
      if (!info->filename.empty()) {
        fn = info->filename;
      }
      if (info->lineno > 0) {
        line = info->lineno;
      }
      if (info->colStart > 0) {
        colStart = info->colStart;
      }
      if (info->colLen > 0) {
        colLen = info->colLen;
      }
    }
    EmitExceptionEvent("uncaught_exception", className, msg, fn, line, mainCoro != nullptr ? mainCoro->logCoroId : 0,
                       filename());
    ::ReportException(fn, line, colStart, colLen, className, msg);
    // Full ALang call chain after the throw-point header (default on;
    // AL_STACKTRACE=0 opts out). Captured at the slice fault-record point
    // where the executor frames were still live.
    const std::string stackTrace = E().coroExceptionStackTrace_;
    if (!stackTrace.empty()) {
      *lang::frontend::DiagOutputStream() << stackTrace;
      std::cout.flush();
    }
    // Release GC heap before exit - exit() skips ~VM(), so without this all
    // GC objects and manually-refcounted extensions would leak (ASAN reports).
    MnShutdownWorkers(false);
    RunExitHandlers();
    ReleaseExitHandlerAnchor(mainCoro);
    EmergencyReleaseAll();
    exit(EXIT_FAILURE);
  } catch (const std::exception &e) {
    // Non-ALang std exception escaping dispatch (import/filesystem surfaces,
    // conversion paths): report with the current position and exit cleanly -
    // nothing may propagate out of Run into std::terminate. Must stay AFTER
    // the Exception& handler above: lang::vm::Exception derives from
    // std::exception, and SystemExit reaches the designed flow there.
    EmitExceptionEvent("uncaught_exception", "InternalError", e.what(), GetCurrentFileName(), GetCurrentLineno());
    ::ReportException(GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen(),
                      "InternalError", e.what());
    MnShutdownWorkers(false);
    RunExitHandlers();
    ReleaseExitHandlerAnchor(mainCoro);
    EmergencyReleaseAll();
    exit(EXIT_FAILURE);
  }

  // NOTE: RunCoroUntilDone's cleanup GcUnref's mainCoro when it finishes;
  // with the exit-handler window anchor FinishCoro installed, that unref
  // leaves the frame alive (rc 1) until the anchor release below. The result
  // must still come from the return value, never from reading
  // mainCoro->result after the call (the frame's slots are torn down at
  // completion regardless).
  // The anchor release moved below RunExitHandlers: the handler window must
  // see the main frame anchored (the same containment contract the
  // exit()/fault paths install), and the anchor release points stay after
  // the handler join on every path.
  // Quiescent pipeline flush (before the scheduler dismantles): the
  // round-deferred data-child pin releases stay pinned until a barrier
  // round, so a script that ends mid-pipeline would carry its last
  // round-duration of churn into teardown and every live stat would read
  // the pipeline depth. One final round at this quiescent point closes the
  // books: the round's own drain empties the pending queue, and the destroy
  // cascades unwind (a drained child's death re-queues its own data
  // children - one cascade level per round, bounded depth). Full round, not
  // drain-only, so the printed live set is the true O(1) remainder.
  // One trailing round after the queue clears prints the settled state
  // (the last draining round's stats still count its own cascade's level).
  for (int flush = 0; flush < 9; ++flush) {
    const bool more = flush < 8 && GcCollector::instance().HasPendingDataReleases();
    if (flush > 0 && !more) {
      break;
    }
    HandleGcThreshold(false);
    MnEnterSafepointIfRequested();
  }
  sysmon_.Stop();
  sysmonActive_ = false;
  MnShutdownWorkers();
  // Deferred method-form __finalize dispatch at normal completion: drain
  // entries queued during the run, then enqueue every still-live object
  // carrying a method-form __finalize and drain until the queue empties
  // (a finalizer may drop further method-form objects). Runs AFTER the
  // worker shutdown - the enqueue walk visits every live object with a
  // lock-free attribute read, which is only single-thread-safe once no
  // worker can mutate attrs concurrently - and before the embed-teardown
  // gate: the teardown's wholesale release then frees already-finalized
  // objects through their no-op native leg.
  {
    auto &gc = GcCollector::instance();
    gc.DrainPendingFinalizes();
    gc.QueueLiveMethodFinalizers();
    while (gc.HasPendingFinalizes()) {
      gc.DrainPendingFinalizes();
    }
  }
  // Fatal-panic backstop: a worker flagged an unrecovered panic while main
  // completed its own program normally - still kill with the panic contract
  // (workers already shut down above, so this is teardown + exit only).
  if (fatalPanicPending_.load(std::memory_order_acquire)) {
    RunFatalPanicExit();
  }
  // Deferred unobserved-fault contract (parallel runtime): a coroutine fault
  // nobody observed surfaces here - report it and exit non-zero, matching
  // the legacy fire-and-forget fatal without racing observers that register
  // a moment after the fault completes.
  if (unobservedFault_.load(std::memory_order_acquire)) {
    RunExitHandlers();
    mainCoro_ = nullptr;
    ReleaseExitHandlerAnchor(mainCoro);
    ::ReportException(unobservedFaultFile_, unobservedFaultLine_, unobservedFaultCol_, 1, unobservedFaultClass_,
                      unobservedFaultMsg_);
    EmergencyReleaseAll();
    exit(EXIT_FAILURE);
  }
  RunExitHandlers();
  mainCoro_ = nullptr;
  ReleaseExitHandlerAnchor(mainCoro);
  // Bytecode dump at Run END (AL_DUMP_CODE): every module's codes are loaded
  // by now, so the dump covers the full code table - the start-of-Run dump
  // only ever showed the entry module, useless for mapping a dead-object
  // dump's (code, pc) stamps to source functions.
  DumpBytecode();
  // Normal completion reached: arm the exit leak canary (env-gated inside;
  // panic/error/SystemExit paths exit() before this line and never arm).
  GcCollector::instance().ArmLeakCanary();
  if (runResult.Type() != SlotVoid) {
    return runResult;
  }
  Slot resultVoid;
  resultVoid = Slot::Void();
  return resultVoid;
}

}  // namespace vm
}  // namespace lang
