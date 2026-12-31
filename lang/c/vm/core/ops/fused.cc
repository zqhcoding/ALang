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

// Fused/optimized instructions (instruction_opt.list order): const
// arith, int-specialized arith, compare-jump superinstructions,
// inc/dec locals and the fused returns, extracted verbatim from
// vm.cc.

#include "vm/vm.h"
#ifdef _WIN32
#include "native/win_module_loader.h"
#endif
#include "common/logger.h"
#include "vm/core/coro/coro_internal.h"
#include "jit/ir.h"
#include "jit/trace_recorder.h"
#include "jit/trace_compiler_arch.h"
#include "jit/jit_runtime.h"

#include <vector>

namespace lang {
namespace vm {

Object *VM::EnsureNativeModuleLoaded(const std::string &moduleName) {
  auto cachedIter = nativeModuleCache_.find(moduleName);
  if (cachedIter != nativeModuleCache_.end()) {
    // Same ownership contract as the create paths below: the caller receives
    // ONE reference and releases it after taking over (the stack slot on the
    // import path, the module-api wrapper otherwise). A borrow here made the
    // caller's balancing unref consume the cache's own unit - the second
    // on-demand load freed the cached namespace and left the cache and the
    // GC root walk dangling over freed memory.
    GcRef(reinterpret_cast<GcHeader *>(cachedIter->second.namespaceObj));
    return cachedIter->second.namespaceObj;
  }

  // Capability gate: loading native code (dlopen or built-in module) is a
  // gated capability -- the whitelist (--allow-native=<mod>) or
  // --no-native decides. Audit mode records and continues.
  EnforceCapability(CheckNativeModuleLoad(moduleName), CapabilityKind::NativeLoad, moduleName);

  // Built-in native module: bound by the VM itself, no shared library on
  // disk. Same namespace/caching/reference contract as the dlopen path
  // below - the cache holds ONE unit, the caller's creation ref transfers.
  if (IsBuiltinNativeModuleName(moduleName)) {
    GcGuard _g;
    Object *namespaceObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(namespaceObj));
    // Structural anchor for the trial-deletion collector (see kModuleNsFlag):
    // built-in namespaces live in nativeModuleCache_ for the VM lifetime.
    namespaceObj->header.sweepGrace.fetch_or(kModuleNsFlag, std::memory_order_relaxed);
    namespaceObj->className = moduleName;
    namespaceObj->classCodeIndex = 0;
    auto *builtinState = new ModuleApiState();
    PopulateModuleApi(builtinState, this, namespaceObj);
    auto *api = builtinState->Public();
    InitBuiltinNativeModule(moduleName, api);
    GcRef(reinterpret_cast<GcHeader *>(namespaceObj));
    NativeModuleEntry entry;
    entry.dlopenHandle = nullptr;
    entry.namespaceObj = namespaceObj;
    entry.api = api;
    nativeModuleCache_[moduleName] = entry;
    LOG_D << "Loaded built-in native module: " << moduleName;
    return namespaceObj;
  }

  // Find native module file via ModuleLoader
  std::string libPath = nativeModuleLoader_.FindNativeModuleFile(moduleName, filename_);
  if (libPath.empty()) {
    throw ImportError("cannot find native module '" + moduleName + "'", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
  }

  // Load the shared library
#ifdef _WIN32
  ModuleLoadResult loadResult = LoadModuleWithDeps(libPath);
  if (loadResult.handle == nullptr) {
    // Same contract as the POSIX path: a native library that fails to load
    // (garbage file, missing deps, bad PE) raises a catchable ImportError
    // at import time.
    throw ImportError(FormatModuleLoadError(moduleName, libPath, loadResult), GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
  }
  void *handle = loadResult.handle;

  // Find LangModuleInit symbol
  auto initFunc =
    reinterpret_cast<int (*)(LangModuleApi *)>(GetProcAddress(static_cast<HMODULE>(handle), "LangModuleInit"));
  if (initFunc == nullptr) {
    FreeLibrary(static_cast<HMODULE>(handle));
    throw ImportError("native module '" + moduleName + "' <" + libPath + "> missing LangModuleInit entry point",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
#else
  void *handle = dlopen(libPath.c_str(), RTLD_LAZY);
  if (handle == nullptr) {
    throw ImportError("failed to load native module '" + moduleName + "' <" + libPath + ">: " + std::string(dlerror()),
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Find LangModuleInit symbol
  auto initFunc = reinterpret_cast<int (*)(LangModuleApi *)>(dlsym(handle, "LangModuleInit"));
  if (initFunc == nullptr) {
    dlclose(handle);
    throw ImportError("native module '" + moduleName + "' <" + libPath + "> missing LangModuleInit entry point",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
#endif

  // Create namespace Object
  GcGuard _g;
  Object *namespaceObj = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(namespaceObj));
  // Structural anchor for the trial-deletion collector (see kModuleNsFlag):
  // native namespaces live in nativeModuleCache_ for the VM lifetime.
  namespaceObj->header.sweepGrace.fetch_or(kModuleNsFlag, std::memory_order_relaxed);
  namespaceObj->className = moduleName;
  namespaceObj->classCodeIndex = 0;

  // Populate API and call init (heap-allocated for persistence)
  auto *moduleState = new ModuleApiState();
  PopulateModuleApi(moduleState, this, namespaceObj);
  auto *api = moduleState->Public();

  // The import path runs outside any native-call boundary: wrap the init in
  // a scope so its handouts (registered function slots, setup containers)
  // release here instead of accumulating for the process lifetime.
  LangSlotScopeGuard initScope;
  int initResult = initFunc(api);
  CleanupUnconsumedArgs(nullptr, 0);
  if (initResult != 0) {
    delete moduleState;
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(handle));
#else
    dlclose(handle);
#endif
    throw ImportError("native module '" + moduleName + "' init failed with code: " + std::to_string(initResult),
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Cache result (api lives as long as the module). The cache takes ONE
  // reference: callers' creation refs are theirs to release (the stack slot
  // on the import path, the EnsureNativeModuleLoaded wrapper otherwise), and
  // a module loaded only via the wrapper must stay alive for the VM
  // lifetime - without this unit the wrapper's release hits the immediate
  // free path and the cached namespace dangles.
  GcRef(reinterpret_cast<GcHeader *>(namespaceObj));
  NativeModuleEntry entry;
  entry.dlopenHandle = handle;
  entry.namespaceObj = namespaceObj;
  entry.api = api;
  nativeModuleCache_[moduleName] = entry;

  LOG_D << "Loaded native module: " << moduleName << " from " << libPath;

  // Ownership: the creation GcRef transfers to the CALLER. Releasing it
  // here would free the namespace before the caller's slot takes the
  // reference (GcUnref at prevRc==1 runs the immediate free path).
  return namespaceObj;
}

void VM::InstImportNativeModule(ssize_t offset) {
  size_t pairCount = static_cast<size_t>(offset);
  size_t argsSize = pairCount * 2;

  // Pop initializer name/value pairs
  std::vector<Slot> initArgs(argsSize);
  auto argStartIndex = CurrentStack().Size() - argsSize;
  for (size_t i = 0; i < argsSize; ++i) {
    initArgs[i] = CurrentStack()[argStartIndex + i];
  }
  CurrentStack().Erase(CurrentStack().begin() + argStartIndex, CurrentStack().end());

  // Pop module name string (from LoadConst)
  Slot nameSlot = std::move(CurrentStack().Back());
  CurrentStack().PopBack();

  if (nameSlot.Type() != SlotString) {
    throw TypeError("expected module name string for ImportNativeModule, got: " + std::string(GetSlotTypeStr(nameSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  const std::string moduleName(nameSlot.GetString()->c_str());

  // The loader returns the creation-owned reference; the stack slot takes
  // it over via MakeObject and the explicit unref balances the loader's
  // GcRef - the exact sequence of the pre-refactor instruction.
  Object *namespaceObj = EnsureNativeModuleLoaded(moduleName);
  CurrentStack().EmplaceBack(Slot::MakeObject(namespaceObj));
  GcUnref(reinterpret_cast<GcHeader *>(namespaceObj));
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"

// Cold diagnostic builder for the fused binary-const handlers. The ToString /
// stringstream expansion must stay out of these always_inline bodies - inlined
// here, it bloats the dispatcher loop and perturbs its hot-path layout.
std::string __attribute__((noinline)) VM::BuildBinopConstTypeMessage(const char *prefix, const Slot &lhs,
                                                                     const Constant &cons) {
  Slot rhs = ConvertConstType(cons);
  std::string msg = std::string(prefix) + ", but got {" + ToString(lhs) + ", " + ToString(rhs) + "}.";
  // Guiding hint (canonical-style route): the Python corpus repeats strings
  // with '*'; ALang strings repeat via the repeat() method.
  if (lhs.IsString() && cons.type == ConstType_int) {
    msg += " -- strings repeat via 's.repeat(n)'";
  }
  return msg;
}

void __attribute__((always_inline)) VM::InstBinaryAddConst(ssize_t offset) {
  GcGuard _g;
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < consts().size());
  const auto &cons = consts()[offset];
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for binary add const", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  auto lhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  if (lhs.Type() == SlotInt && cons.type == ConstType_int) {
    Slot slot;
    slot = Slot::Int(AddWrap64(lhs.GetInt(), cons.value.int_));
    CurrentStack().EmplaceBack(std::move(slot));
  } else if (lhs.Type() == SlotObject && lhs.GetPtr() != nullptr &&
             static_cast<Object *>(lhs.GetPtr())->listData != nullptr) {
    // List + const: create new list with appended element
    Object *srcObj = static_cast<Object *>(lhs.GetPtr());
    List *srcData = srcObj->listData;
    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "list";
    newObj->classCodeIndex = 0;
    List *newData = GcNew<List>();
    newObj->SetListData(newData);
    if (srcData->intMode) {
      newData->intElements = srcData->intElements;
    } else {
      newData->intMode = false;
      newData->elements = srcData->elements;
    }
    Slot rhs = ConvertConstType(cons);
    if (newData->intMode && rhs.IsInt()) {
      newData->intElements.push_back(rhs.GetInt());
    } else {
      if (newData->intMode) {
        newData->FlushIntElements();
      }
      newData->elements.push_back(std::move(rhs));
    }
    Slot slot = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
    CurrentStack().EmplaceBack(std::move(slot));
  } else if (lhs.Type() == SlotBytes && cons.type == ConstType_bytes) {
    // Bytes + bytes literal (bytes follow Python 3 semantics).
    Slot rhs = ConvertConstType(cons);
    GcBytes *lb = lhs.GetBytes();
    GcBytes *rb = rhs.GetBytes();
    GcStrData result;
    result.reserve((lb != nullptr ? lb->ByteLen() : 0) + (rb != nullptr ? rb->ByteLen() : 0));
    if (lb != nullptr) {
      result.append(lb->data.data(), lb->ByteLen());
    }
    if (rb != nullptr) {
      result.append(rb->data.data(), rb->ByteLen());
    }
    Slot slot = Slot::Bytes(GcNew<GcBytes>(std::move(result)));
    CurrentStack().EmplaceBack(std::move(slot));
  } else if (lhs.Type() == SlotString && (cons.type == ConstType_str || cons.type == ConstType_fstr)) {
    Slot rhs = ConvertConstType(cons);
    const size_t lhsBytes = GetSlotStrLen(lhs);
    GcStrData result;
    result.reserve(lhsBytes + GetSlotStrLen(rhs));
    AppendSlotStr(lhs, result);
    AppendSlotStr(rhs, result);
    // Both operands are string slots: carry the summed codepoint count
    // instead of rewalking the whole result (see GcString trusted ctors).
    // Invalid-byte operands break count additivity (their raw bytes can join
    // into a valid sequence across the concat boundary), so those keep the
    // validating constructor.
    Slot slot = Slot::String(
      (SlotStrHasInvalidBytes(lhs) || SlotStrHasInvalidBytes(rhs))
        ? stringPool_.StoreUnique(std::move(result))
        : stringPool_.StoreUniqueTrusted(std::move(result), GetSlotCodepointCount(lhs) + GetSlotCodepointCount(rhs)));
    CurrentStack().EmplaceBack(std::move(slot));
  } else if (lhs.Type() == SlotString || cons.type == ConstType_str || cons.type == ConstType_fstr) {
    // Mixed str+non-str addition is a TypeError (no implicit
    // concatenation) - "1 + \"s\"" must not silently produce "1s".
    Slot rhs = ConvertConstType(cons);
    throw TypeError(std::string("'") + GetSlotTypeStr(lhs) + "' and '" + GetSlotTypeStr(rhs) +
                      "' cannot be added; use str(x) for explicit conversion",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_float) {
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() + cons.value.float_);
    CurrentStack().EmplaceBack(std::move(slot));
  } else if (lhs.Type() == SlotInt && cons.type == ConstType_float) {
    Slot slot;
    slot = Slot::Float(lhs.GetInt() + cons.value.float_);
    CurrentStack().EmplaceBack(std::move(slot));
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_int) {
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() + cons.value.int_);
    CurrentStack().EmplaceBack(std::move(slot));
  } else {
    throw TypeError(BuildBinopConstTypeMessage("only support int, float or string binary operation[+]", lhs, cons),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}
#pragma GCC diagnostic pop

void VM::InstBinarySubConst(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < consts().size());
  const auto &cons = consts()[offset];
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for binary sub const", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  auto lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && cons.type == ConstType_int) {
    Slot slot;
    slot = Slot::Int(SubWrap64(lhs.GetInt(), cons.value.int_));
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_float) {
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() - cons.value.float_);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotInt && cons.type == ConstType_float) {
    Slot slot;
    slot = Slot::Float(lhs.GetInt() - cons.value.float_);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_int) {
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() - cons.value.int_);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError(BuildBinopConstTypeMessage("only support int or float binary operation[-]", lhs, cons),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

void VM::InstBinaryMulConst(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < consts().size());
  const auto &cons = consts()[offset];
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for binary mul const", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  auto lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && cons.type == ConstType_int) {
    Slot slot;
    slot = Slot::Int(MulWrap64(lhs.GetInt(), cons.value.int_));
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_float) {
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() * cons.value.float_);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotInt && cons.type == ConstType_float) {
    Slot slot;
    slot = Slot::Float(lhs.GetInt() * cons.value.float_);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_int) {
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() * cons.value.int_);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError(BuildBinopConstTypeMessage("only support int or float binary operation[*]", lhs, cons),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

void VM::InstBinaryDivConst(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < consts().size());
  const auto &cons = consts()[offset];
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for binary div const", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  auto lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && cons.type == ConstType_int) {
    if (cons.value.int_ == 0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    Slot slot;
    slot = Slot::Float(static_cast<double>(lhs.GetInt()) / static_cast<double>(cons.value.int_));
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_float) {
    if (cons.value.float_ == 0.0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() / cons.value.float_);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotInt && cons.type == ConstType_float) {
    if (cons.value.float_ == 0.0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    Slot slot;
    slot = Slot::Float(lhs.GetInt() / cons.value.float_);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_int) {
    if (cons.value.int_ == 0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() / cons.value.int_);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError(BuildBinopConstTypeMessage("only support int or float binary operation[/]", lhs, cons),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

// Type-specialized binary ops: assume both operands are int, type guard + fast path.
// On type guard failure, re-push operands and delegate to the generic version.

void VM::InstBinaryAddInt(ssize_t offset) {
  (void)offset;
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for BinaryAddInt", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot &lhs = CurrentStack().Back();
  if (lhs.IsInlineInt() && rhs.IsInlineInt()) {
    // Hot path: both inline Int47 - exact single-tag test + branch-free
    // decode, no heap-box branch on the common int-int add.
    Slot::StoreInt(lhs, AddWrap64(lhs.GetInlineInt(), rhs.GetInlineInt()));
    return;
  }
  if (lhs.IsInt() && rhs.IsInt()) {
    // One or both heap-boxed int64 - box-aware decode (cold).
    Slot::StoreInt(lhs, AddWrap64(lhs.GetInt(), rhs.GetInt()));
    return;
  }
  CurrentStack().EmplaceBack(std::move(rhs));
  InstBinaryAdd(0);
}

void VM::InstBinarySubInt(ssize_t offset) {
  (void)offset;
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for BinarySubInt", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot &lhs = CurrentStack().Back();
  if (lhs.IsInlineInt() && rhs.IsInlineInt()) {
    // Hot path: both inline Int47 - exact single-tag test + branch-free
    // decode, no heap-box branch on the common int-int sub.
    Slot::StoreInt(lhs, SubWrap64(lhs.GetInlineInt(), rhs.GetInlineInt()));
    return;
  }
  if (lhs.IsInt() && rhs.IsInt()) {
    // One or both heap-boxed int64 - box-aware decode (cold).
    Slot::StoreInt(lhs, SubWrap64(lhs.GetInt(), rhs.GetInt()));
    return;
  }
  CurrentStack().EmplaceBack(std::move(rhs));
  InstBinarySub(0);
}

void VM::InstBinaryMulInt(ssize_t offset) {
  (void)offset;
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for BinaryMulInt", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot &lhs = CurrentStack().Back();
  if (lhs.IsInlineInt() && rhs.IsInlineInt()) {
    // Hot path: both inline Int47 - exact single-tag test + branch-free
    // decode. Unsigned mul: well-defined two's-complement wraparound (signed
    // overflow is UB); matches BinaryMulConstInt's semantics.
    Slot::StoreInt(lhs, MulWrap64(lhs.GetInlineInt(), rhs.GetInlineInt()));
    return;
  }
  if (lhs.IsInt() && rhs.IsInt()) {
    // One or both heap-boxed int64 - box-aware decode (cold).
    lhs = Slot::Int(MulWrap64(lhs.GetInt(), rhs.GetInt()));
    return;
  }
  CurrentStack().EmplaceBack(std::move(rhs));
  InstBinaryMul(0);
}

void VM::InstBinaryModInt(ssize_t offset) {
  (void)offset;
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for BinaryModInt", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot &lhs = CurrentStack().Back();
  if (lhs.IsInlineInt() && rhs.IsInlineInt()) {
    auto l = lhs.GetInlineInt();
    auto r = rhs.GetInlineInt();
    if (r != 0) {
      // Hot path: both inline Int47 - branch-free decode. l is Int47-ranged,
      // so INT64_MIN % -1 cannot occur here.
      Slot::StoreInt(lhs, l % r);
      return;
    }
    // r == 0: fall through to the general path for the modulo-by-zero error.
  }
  if (lhs.IsInt() && rhs.IsInt()) {
    // One or both heap-boxed int64 - box-aware decode (cold).
    auto l = lhs.GetInt();
    auto r = rhs.GetInt();
    if (r == 0) {
      CurrentStack().EmplaceBack(std::move(rhs));
      throw ZeroDivisionError("modulo by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    // Guard INT64_MIN % -1, which would otherwise raise SIGFPE (UB in C++).
    Slot::StoreInt(lhs, (l == std::numeric_limits<int64_t>::min() && r == -1) ? 0 : l % r);
    return;
  }
  CurrentStack().EmplaceBack(std::move(rhs));
  InstBinaryMod(0);
}

void VM::InstBinaryMulConstInt(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < consts().size());
  const auto &cons = consts()[offset];
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for BinaryMulConstInt", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  if (CurrentStack().Back().IsInt() && cons.type == ConstType_int) {
    // Unsigned mul: well-defined two's-complement wraparound (signed overflow is UB).
    int64_t res = static_cast<int64_t>(static_cast<uint64_t>(CurrentStack().Back().GetInt()) *
                                       static_cast<uint64_t>(cons.value.int_));
    CurrentStack().Back() = Slot::Int(res);
    return;
  }
  InstBinaryMulConst(offset);
}

void VM::InstBinaryDivConstInt(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < consts().size());
  const auto &cons = consts()[offset];
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for BinaryDivConstInt", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  if (CurrentStack().Back().IsInt() && cons.type == ConstType_int) {
    if (cons.value.int_ == 0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    double res = static_cast<double>(CurrentStack().Back().GetInt()) / static_cast<double>(cons.value.int_);
    CurrentStack().Back() = Slot::Float(res);
    return;
  }
  InstBinaryDivConst(offset);
}

// Combined Compare + JumpFalse/JumpTrue superinstructions.
// Packed offset: (compareOp << 32) | jumpTarget
// Eliminates intermediate bool Slot push/pop and one dispatch cycle.
#define COMPARE_JUMP_INST(InstName, JumpCond)                                                                  \
  void VM::InstName(ssize_t offset) {                                                                          \
    ssize_t compareOp = offset >> 32;                                                                          \
    ssize_t jumpTarget = offset & 0xFFFFFFFFLL;                                                                \
    Slot rhs = std::move(CurrentStack().Back());                                                               \
    CurrentStack().PopBack();                                                                                  \
    Slot lhs = std::move(CurrentStack().Back());                                                               \
    CurrentStack().PopBack();                                                                                  \
    bool res;                                                                                                  \
    if (lhs.IsInt() && rhs.IsInt()) {                                                                          \
      const auto lhsVal = lhs.GetInt();                                                                        \
      const auto rhsVal = rhs.GetInt();                                                                        \
      switch (compareOp) {                                                                                     \
        case OpId_Equal: {                                                                                     \
          res = lhsVal == rhsVal;                                                                              \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_NotEqual: {                                                                                  \
          res = lhsVal != rhsVal;                                                                              \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_GreaterThan: {                                                                               \
          res = lhsVal > rhsVal;                                                                               \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_LessThan: {                                                                                  \
          res = lhsVal < rhsVal;                                                                               \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_GreaterEqual: {                                                                              \
          res = lhsVal >= rhsVal;                                                                              \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_LessEqual: {                                                                                 \
          res = lhsVal <= rhsVal;                                                                              \
          break;                                                                                               \
        }                                                                                                      \
        default: {                                                                                             \
          throw RuntimeError("unsupported compare op in " #InstName, GetCurrentFileName(), GetCurrentLineno(), \
                             GetCurrentColStart(), GetCurrentColLen());                                        \
        }                                                                                                      \
      }                                                                                                        \
    } else if (lhs.IsVoid() || rhs.IsVoid()) {                                                                 \
      switch (compareOp) {                                                                                     \
        case OpId_Equal: {                                                                                     \
          res = (lhs.IsVoid() && rhs.IsVoid());                                                                \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_NotEqual: {                                                                                  \
          res = !(lhs.IsVoid() && rhs.IsVoid());                                                               \
          break;                                                                                               \
        }                                                                                                      \
        default: {                                                                                             \
          res = false;                                                                                         \
          break;                                                                                               \
        }                                                                                                      \
      }                                                                                                        \
    } else {                                                                                                   \
      switch (compareOp) {                                                                                     \
        case OpId_Equal: {                                                                                     \
          res = ValuesEqual(lhs, rhs);                                                                         \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_NotEqual: {                                                                                  \
          res = !ValuesEqual(lhs, rhs);                                                                        \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_GreaterThan: {                                                                               \
          res = lhs > rhs;                                                                                     \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_LessThan: {                                                                                  \
          res = lhs < rhs;                                                                                     \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_GreaterEqual: {                                                                              \
          res = lhs >= rhs;                                                                                    \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_LessEqual: {                                                                                 \
          res = lhs <= rhs;                                                                                    \
          break;                                                                                               \
        }                                                                                                      \
        default: {                                                                                             \
          throw RuntimeError("unsupported compare op in " #InstName, GetCurrentFileName(), GetCurrentLineno(), \
                             GetCurrentColStart(), GetCurrentColLen());                                        \
        }                                                                                                      \
      }                                                                                                        \
    }                                                                                                          \
    if (JumpCond) {                                                                                            \
      E().frame_->pc = jumpTarget;                                                                             \
      E().AnchorIP();                                                                                          \
    }                                                                                                          \
    LOG_D << #InstName << ": op=" << compareOp << ", res=" << res << ", jumpTo=" << jumpTarget;                \
  }

COMPARE_JUMP_INST(InstCompareJumpTrue, res)
COMPARE_JUMP_INST(InstCompareJumpFalse, !res)

void VM::InstCompareLocalConstJumpFalse(ssize_t offset) {
  const auto packed = static_cast<uint64_t>(offset);
  const auto compareOp = static_cast<ssize_t>(packed >> 56);
  const auto localIndex = static_cast<size_t>((packed >> 40) & 0xFFFFULL);
  const auto constIndex = static_cast<size_t>((packed >> 24) & 0xFFFFULL);
  const auto jumpTarget = static_cast<ssize_t>(packed & 0xFFFFFFULL);
  CHECK_IF_FAIL(localIndex < LocalVars().size());
  const auto &lhs = LocalVars()[localIndex];
  if (lhs.IsInvalid()) {
    CHECK_IF_FAIL(localIndex < LocalSyms().size());
    const auto &name = LocalSyms()[localIndex];
    throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  CHECK_IF_FAIL(constIndex < consts().size());
  const auto &cons = consts()[constIndex];

  bool res;
  if (lhs.IsInt() && cons.type == ConstType_int) {
    // Inline Int47 decode when possible (branch-free); GetInt() covers the
    // heap-box fallback.
    auto lhsVal = lhs.IsInlineInt() ? lhs.GetInlineInt() : lhs.GetInt();
    const auto rhsVal = cons.value.int_;
    switch (compareOp) {
      case OpId_Equal:
        res = lhsVal == rhsVal;
        break;
      case OpId_NotEqual:
        res = lhsVal != rhsVal;
        break;
      case OpId_GreaterThan:
        res = lhsVal > rhsVal;
        break;
      case OpId_LessThan:
        res = lhsVal < rhsVal;
        break;
      case OpId_GreaterEqual:
        res = lhsVal >= rhsVal;
        break;
      case OpId_LessEqual:
        res = lhsVal <= rhsVal;
        break;
      default:
        throw RuntimeError("unsupported compare op in CompareLocalConstJumpFalse", GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  } else if (lhs.IsVoid()) {
    Slot rhs = ConvertConstType(cons);
    switch (compareOp) {
      case OpId_Equal:
        res = rhs.IsVoid();
        break;
      case OpId_NotEqual:
        res = !rhs.IsVoid();
        break;
      default:
        res = false;
        break;
    }
  } else if (lhs.IsString() && cons.type == ConstType_str) {
    GcString *lhsStr = lhs.GetString();
    // The import path interns every string constant and records the pooled
    // object per constant index, so a pointer test against that object
    // answers equality without a byte scan (same object always has equal
    // content).
    const void *rhsGcPtr = (static_cast<size_t>(constIndex) < codes_[E().frame_->code].constInternedGcStrings.size())
                             ? codes_[E().frame_->code].constInternedGcStrings[constIndex]
                             : nullptr;
    int cmp_res;
    if (lhsStr == nullptr && rhsGcPtr == nullptr) {
      cmp_res = 0;
    } else if (lhsStr == nullptr || rhsGcPtr == nullptr) {
      cmp_res = (lhsStr == nullptr) ? -1 : 1;
    } else if (lhsStr == rhsGcPtr) {
      cmp_res = 0;
    } else {
      const GcString *rhsStr = static_cast<const GcString *>(rhsGcPtr);
      // Full lexicographic ordering (the base Slot string compare's
      // std::string::compare semantics): compare the common prefix, break
      // ties by length. A length-first rule gave "b" < "aa" true in this
      // fused form and false in the expression form.
      const size_t lhsLen = lhsStr->data.size();
      const size_t rhsLen = rhsStr->data.size();
      const size_t commonLen = (lhsLen < rhsLen) ? lhsLen : rhsLen;
      cmp_res = (commonLen != 0) ? memcmp(lhsStr->data.data(), rhsStr->data.data(), commonLen) : 0;
      if (cmp_res == 0 && lhsLen != rhsLen) {
        cmp_res = (lhsLen < rhsLen) ? -1 : 1;
      }
    }
    switch (compareOp) {
      case OpId_Equal:
        res = cmp_res == 0;
        break;
      case OpId_NotEqual:
        res = cmp_res != 0;
        break;
      case OpId_GreaterThan:
        res = cmp_res > 0;
        break;
      case OpId_LessThan:
        res = cmp_res < 0;
        break;
      case OpId_GreaterEqual:
        res = cmp_res >= 0;
        break;
      case OpId_LessEqual:
        res = cmp_res <= 0;
        break;
      default:
        throw RuntimeError("unsupported compare op in CompareLocalConstJumpFalse", GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  } else {
    Slot rhs = ConvertConstType(cons);
    switch (compareOp) {
      case OpId_Equal:
        res = lhs == rhs;
        break;
      case OpId_NotEqual:
        res = lhs != rhs;
        break;
      case OpId_GreaterThan:
        res = lhs > rhs;
        break;
      case OpId_LessThan:
        res = lhs < rhs;
        break;
      case OpId_GreaterEqual:
        res = lhs >= rhs;
        break;
      case OpId_LessEqual:
        res = lhs <= rhs;
        break;
      default:
        throw RuntimeError("unsupported compare op in CompareLocalConstJumpFalse", GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }

  if (!res) {
    // Skip the unrecordable-branch kill when the recorder claimed THIS
    // dispatch: the taken jump is the continuation it recorded (flipped
    // guard + expectedNextPc), so the branch is representable and the
    // recording must survive (vm_exec.h jitRecInstClaimed_).
    if (E().jitRecording_ && E().jitRecorder_ != nullptr && !E().jitRecInstClaimed_) {
      uint64_t abortKey = JitHotKey(E().frame_->code, static_cast<size_t>(E().jitRecorder_->startPc_));
      E().untraceable_.Insert(abortKey);
      E().hotCounters_.erase(abortKey);
      E().jitRecording_ = false;
      E().jitRecorder_->Abort();
    }
    E().frame_->pc = jumpTarget;
    E().AnchorIP();
  }
  LOG_D << "CompareLocalConstJumpFalse: code=" << codes_[E().frame_->code].name << ", op=" << compareOp
        << ", res=" << res << ", jumpTo=" << jumpTarget;
}

void VM::InstLoadLocalReturn(ssize_t offset) {
  // Trace hook: "return" event
  if (traceActive_) {
    CallTraceHook("return", LocalVars()[offset]);
  }

  auto &slot = LocalVars()[offset];
  if (slot.Type() == SlotInvalid) {
    const auto &name = LocalSyms()[offset];
    throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  Slot ret = slot;

  // Self-recursive return: push to CurrentStack() instead of prevFrame
  if (E().frame_->returnStack && !E().frame_->returnStack->empty()) {
    CurrentStack().EmplaceBack(std::move(ret));
    size_t retEntry = E().frame_->returnStack->back();
    E().frame_->returnStack->pop_back();
    // The finishing recursive invocation reused this frame's vars storage;
    // close its open upvalues before the saved vars are restored over them.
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

  // Module-level return (E().frameDepth_ == 1): push to CurrentStack for dispatch loop.
  // Set pc to instsCount so a return in the middle of the module bytecode stops
  // execution instead of running on past the return (mirrors InstReturnVal).
  if (E().frameDepth_ == 1) {
    E().frame_->pc = E().frame_->instsCount;
    CurrentStack().EmplaceBack(std::move(ret));
    E().moduleReturnedFlag_ = true;
    return;
  }

  // Same contract as InstReturnVal's slow path: return-type annotations are
  // checked (same strictness as the parameter path - containers by data
  // pointer, not the bare slot tag) and graphs are finalized before the
  // frame goes away.
  const auto &returnCode = codes_[E().frame_->code];
  if (!returnCode.returnType.empty()) {
    compiler::TypeAnnotation returnAnn;
    returnAnn.baseType = returnCode.returnType;
    std::string got;
    if (!ValidateElementValue(ret, returnAnn, &got)) {
      throw TypeError("return type mismatch, function '" + returnCode.name + "' expects '" + returnCode.returnType +
                        "' but got '" + got + "'.",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }
  auto &prevFrame = E().frameStack_[E().frameDepth_ - 2];
  prevFrame.slots.EmplaceBack(std::move(ret));
  FinishGraph(E().frameStack_[E().frameDepth_ - 1]);
  if (E().openUpvalues_ != nullptr) {
    CloseUpvaluesForFrame(E().frame_);
  }
  PopFrame();
  E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
  E().AnchorIP();
}

void VM::InstBinaryAddReturn(ssize_t offset) {
  InstBinaryAdd(offset);

  // Trace hook: "return" event - result is on stack after InstBinaryAdd
  if (traceActive_ && !CurrentStack().Empty()) {
    CallTraceHook("return", CurrentStack().Back());
  }

  // Self-recursive return: result already on CurrentStack()
  if (E().frame_->returnStack && !E().frame_->returnStack->empty()) {
    size_t retEntry = E().frame_->returnStack->back();
    E().frame_->returnStack->pop_back();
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

  // Module-level return (E().frameDepth_ == 1): result already on CurrentStack.
  // Set pc to instsCount so the dispatch loop's module_check breaks
  // out of the inner loop instead of continuing past the return.
  if (E().frameDepth_ == 1) {
    E().frame_->pc = E().frame_->instsCount;
    E().moduleReturnedFlag_ = true;
    return;
  }

  // Same contract as InstReturnVal's slow path: return-type annotations are
  // checked (same strictness as the parameter path - containers by data
  // pointer, not the bare slot tag), graphs are finalized and open upvalues
  // are closed before the frame goes away (a closure captured this frame's
  // slots - leaving them open points the upvalue at a popped frame).
  const auto &returnCode = codes_[E().frame_->code];
  if (!returnCode.returnType.empty()) {
    compiler::TypeAnnotation returnAnn;
    returnAnn.baseType = returnCode.returnType;
    Slot &retSlot = CurrentStack().Back();
    std::string got;
    if (!ValidateElementValue(retSlot, returnAnn, &got)) {
      throw TypeError("return type mismatch, function '" + returnCode.name + "' expects '" + returnCode.returnType +
                        "' but got '" + got + "'.",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }
  auto &prevFrame = E().frameStack_[E().frameDepth_ - 2];
  prevFrame.slots.EmplaceBack(std::move(CurrentStack().Back()));
  FinishGraph(E().frameStack_[E().frameDepth_ - 1]);
  if (E().openUpvalues_ != nullptr) {
    CloseUpvaluesForFrame(E().frame_);
  }
  PopFrame();
  E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
  E().AnchorIP();
}

// Increment local by constant (fused: LoadLocal + LoadConst + BinaryAdd + StoreLocal)
// Offset packed: (localIndex << 16) | constIndex
// Effect: vars[localIndex] += consts[constIndex]
static bool TryAppendUniqueString(GcString *target, std::string_view suffix) {
  if (target == nullptr || IsInterned(&target->header) || target->header.refcount != 1) {
    return false;
  }

  target->data.append(suffix.data(), suffix.size());
  target->codepointCount += CountCodepoints(suffix);
  return true;
}

void VM::InstIncLocal(ssize_t offset) {
  GcGuard _g;
  const auto localIndex = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto constIndex = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  auto &lhs = LocalVars()[localIndex];
  if (lhs.Type() == SlotInvalid) {
    const auto &name = LocalSyms()[localIndex];
    throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[constIndex];
  // List append: arr += element becomes push arr, push element, BinaryAdd, pop result, store
  if (lhs.Type() == SlotObject && static_cast<Object *>(lhs.GetPtr())->listData != nullptr) {
    CurrentStack().PushBack(lhs);
    Slot rhs;
    rhs = Slot();
    if (cons.type == ConstType_int) {
      rhs = Slot::Int(cons.value.int_);
    } else if (cons.type == ConstType_float) {
      rhs = Slot::Float(cons.value.float_);
    } else if (cons.type == ConstType_str || cons.type == ConstType_fstr) {
      rhs = Slot::InternedString(stringPool_.Intern(cons.value.str));
    } else if (cons.type == ConstType_bool) {
      rhs = Slot::Bool(cons.value.bool_);
    } else if (cons.type == ConstType_list) {
      rhs = Slot::MakeObject(static_cast<Object *>(cons.value.addr));
    } else if (cons.type == ConstType_bytes) {
      // List += bytes element: the stack InstBinaryAdd list branch accepts
      // any element type, so the fused append must too (matrix alignment).
      rhs = ConvertConstType(cons);
    } else {
      throw RuntimeError("unsupported constant type for list append.", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    CurrentStack().PushBack(std::move(rhs));
    InstBinaryAdd(0);
    lhs = std::move(CurrentStack().Back());
    CurrentStack().PopBack();
    SyncMutatedModuleLocal(localIndex, lhs);
    return;
  }
  if (lhs.Type() == SlotInt && cons.type == ConstType_int) {
    lhs = Slot::Int(AddWrap64(lhs.GetInt(), cons.value.int_));
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_float) {
    lhs = Slot::Float(lhs.GetFloat() + cons.value.float_);
  } else if (lhs.Type() == SlotInt && cons.type == ConstType_float) {
    lhs = Slot::Float(static_cast<double>(lhs.GetInt()) + cons.value.float_);
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_int) {
    lhs = Slot::Float(lhs.GetFloat() + static_cast<double>(cons.value.int_));
  } else if ((lhs.Type() == SlotString || cons.type == ConstType_str || cons.type == ConstType_fstr) &&
             cons.type != End) {
    // String concatenation: s = s + "str" - BOTH sides must be strings
    // (no implicit concatenation).
    if (lhs.Type() != SlotString || !(cons.type == ConstType_str || cons.type == ConstType_fstr)) {
      throw TypeError(std::string("'") + GetSlotTypeStr(lhs) + "' and '" +
                        std::string(ToStr(static_cast<LtId>(cons.type))) +
                        "' cannot be added; use str(x) for explicit conversion",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    {
      const char *suffix = cons.value.str != nullptr ? cons.value.str : "";
      if (TryAppendUniqueString(lhs.GetString(), suffix)) {
        LOG_D << "IncLocal: local[" << localIndex << "] += const[" << constIndex << "] = " << ToString(lhs);
        SyncMutatedModuleLocal(localIndex, lhs);
        return;
      }
    }
    GcStrData result;
    result.reserve(GetSlotStrLen(lhs) + (cons.value.str ? strlen(cons.value.str) : 0));
    AppendSlotStr(lhs, result);
    if (cons.value.str) {
      result += cons.value.str;
    }
    lhs = Slot::String(stringPool_.StoreUnique(std::move(result)));
  } else if (lhs.Type() == SlotBytes && cons.type == ConstType_bytes) {
    // Bytes += bytes literal - same slab-routed concat as
    // the stack InstBinaryAddConst bytes path; the function-level GcGuard
    // covers the allocation window.
    GcBytes *lb = lhs.GetBytes();
    const char *raw = cons.value.str != nullptr ? cons.value.str : "";
    const size_t rbLen = cons.strLen > 0 ? cons.strLen : std::strlen(raw);
    GcStrData result;
    result.reserve((lb != nullptr ? lb->ByteLen() : 0) + rbLen);
    if (lb != nullptr) {
      result.append(lb->data.data(), lb->ByteLen());
    }
    result.append(raw, rbLen);
    lhs = Slot::Bytes(GcNew<GcBytes>(std::move(result)));
  } else {
    throw TypeError("IncLocal only supports int, float, string or bytes, but got {" + std::string(GetSlotTypeStr(lhs)) +
                      ", " + std::string(ToStr(static_cast<LtId>(cons.type))) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  SyncMutatedModuleLocal(localIndex, lhs);
  LOG_D << "IncLocal: local[" << localIndex << "] += const[" << constIndex << "] = " << ToString(lhs);
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
void __attribute__((always_inline)) VM::InstIncLocalInt(ssize_t offset) {
  const auto localIndex = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto constIndex = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  auto &lhs = LocalVars()[localIndex];
  if (lhs.Type() == SlotInvalid) {
    const auto &name = LocalSyms()[localIndex];
    throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[constIndex];
  // Dispatch on the runtime slot type: an int-annotated local transitions to
  // float after `/=` (true division stores a float) and the annotation does
  // not re-check assignments. Decoding a float slot's raw bits as an int
  // compounding garbage. The generic fused handler covers every type pair.
  if (!lhs.IsInt()) {
    InstIncLocal(offset);
    return;
  }
  // Inline Int47 decode when possible (branch-free); GetInt() covers the
  // heap-box fallback.
  int64_t cur = lhs.IsInlineInt() ? lhs.GetInlineInt() : lhs.GetInt();
  Slot::StoreInt(lhs, AddWrap64(cur, cons.value.int_));
  SyncMutatedModuleLocal(localIndex, lhs);
  LOG_D << "IncLocalInt: local[" << localIndex << "] += const[" << constIndex << "] = " << ToString(lhs);
}
#pragma GCC diagnostic pop

void VM::InstIncLocalFloat(ssize_t offset) {
  const auto localIndex = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto constIndex = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  auto &lhs = LocalVars()[localIndex];
  if (lhs.Type() == SlotInvalid) {
    const auto &name = LocalSyms()[localIndex];
    throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[constIndex];
  // Dispatch on the runtime slot type: a float-annotated local can hold an
  // int slot (assignments flow through dynamically-typed values), and
  // GetFloat() on an int slot reads the NaN-boxed raw bits as a double. The
  // generic fused handler covers every type pair.
  if (!lhs.IsDouble()) {
    InstIncLocal(offset);
    return;
  }
  if (cons.type == ConstType_int) {
    lhs = Slot::Float(lhs.GetFloat() + static_cast<double>(cons.value.int_));
  } else {
    lhs = Slot::Float(lhs.GetFloat() + cons.value.float_);
  }
  SyncMutatedModuleLocal(localIndex, lhs);
  LOG_D << "IncLocalFloat: local[" << localIndex << "] += const[" << constIndex << "] = " << ToString(lhs);
}

// --- ArithLocal fused instructions ---
// Operate directly on vars[] slots, bypassing operand stack entirely.
// Each replaces: LoadLocal a + LoadLocal b + BinaryOp + StoreLocal a
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
void __attribute__((always_inline)) VM::InstArithAddLocal(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto b = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(b < LocalVars().size());
  auto &lhs = LocalVars()[a];
  auto &rhs = LocalVars()[b];

  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (rhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[b] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    // Inline Int47 decode when possible (branch-free); GetInt() covers the
    // heap-box fallback.
    int64_t l = lhs.IsInlineInt() ? lhs.GetInlineInt() : lhs.GetInt();
    int64_t r = rhs.IsInlineInt() ? rhs.GetInlineInt() : rhs.GetInt();
    Slot::StoreInt(lhs, AddWrap64(l, r));
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotFloat) {
    lhs = Slot::Float(lhs.GetFloat() + rhs.GetFloat());
  } else if (lhs.Type() == SlotInt && rhs.Type() == SlotFloat) {
    lhs = Slot::Float(static_cast<double>(lhs.GetInt()) + rhs.GetFloat());
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotInt) {
    lhs = Slot::Float(lhs.GetFloat() + static_cast<double>(rhs.GetInt()));
  } else if (lhs.Type() == SlotString && rhs.Type() == SlotString) {
    // Both operands are string slots: carry the summed codepoint count
    // instead of rewalking the whole result (see GcString trusted ctors).
    // Invalid-byte operands break count additivity (their raw bytes can join
    // into a valid sequence across the concat boundary), so those keep the
    // validating constructor.
    GcStrData result;
    result.reserve(GetSlotStrLen(lhs) + GetSlotStrLen(rhs));
    AppendSlotStr(lhs, result);
    AppendSlotStr(rhs, result);
    lhs = Slot::String(
      (SlotStrHasInvalidBytes(lhs) || SlotStrHasInvalidBytes(rhs))
        ? stringPool_.StoreUnique(std::move(result))
        : stringPool_.StoreUniqueTrusted(std::move(result), GetSlotCodepointCount(lhs) + GetSlotCodepointCount(rhs)));
  } else if (lhs.Type() == SlotBytes && rhs.Type() == SlotBytes) {
    // Bytes + bytes concat (b1 + b2 is legal bytes
    // concatenation). Same slab-routed buffer as the stack InstBinaryAdd
    // bytes path. No GcGuard: operands are rooted local slots (the string
    // branches above rely on the same) and the result is published to the
    // target slot right after GcNew - the newborn net covers the
    // allocation-to-publication window.
    GcBytes *lb = lhs.GetBytes();
    GcBytes *rb = rhs.GetBytes();
    GcStrData result;
    result.reserve((lb != nullptr ? lb->ByteLen() : 0) + (rb != nullptr ? rb->ByteLen() : 0));
    if (lb != nullptr) {
      result.append(lb->data.data(), lb->ByteLen());
    }
    if (rb != nullptr) {
      result.append(rb->data.data(), rb->ByteLen());
    }
    lhs = Slot::Bytes(GcNew<GcBytes>(std::move(result)));
  } else if (lhs.Type() == SlotString || rhs.Type() == SlotString) {
    // Mixed str+non-str addition is a TypeError (no implicit
    // concatenation; += is plain sugar for the binary form).
    // This fused path must agree with the stack InstBinaryAdd and the slice
    // hot path, which reject the same shape (the bytes matrix: bytes
    // never concat into str).
    throw TypeError(std::string("'") + GetSlotTypeStr(lhs) + "' and '" + GetSlotTypeStr(rhs) +
                      "' cannot be added; use str(x) for explicit conversion",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  } else if (lhs.Type() == SlotObject && lhs.GetPtr() != nullptr &&
             static_cast<Object *>(lhs.GetPtr())->listData != nullptr) {
    // List + element/list: fall back to stack-based approach. The pushes must
    // copy the local slots: when the augmented form aliases (a == b, or any
    // second reference to the same slot), a move resets the source slot to
    // invalid and the second push feeds BinaryAdd a dead rhs (corrupting the
    // list with an invalid element) or strands the rhs local in the
    // moved-from state.
    CurrentStack().EmplaceBack(lhs);
    CurrentStack().EmplaceBack(rhs);
    InstBinaryAdd(0);
    lhs = std::move(CurrentStack().Back());
    CurrentStack().PopBack();
  } else {
    throw TypeError("unsupported types for binary operation[+]: {" + ToString(lhs) + ", " + ToString(rhs) + "}",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstArithSubLocal(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto b = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(b < LocalVars().size());
  auto &lhs = LocalVars()[a];
  auto &rhs = LocalVars()[b];

  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (rhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[b] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    // Inline Int47 decode when possible (branch-free); GetInt() covers the
    // heap-box fallback.
    int64_t l = lhs.IsInlineInt() ? lhs.GetInlineInt() : lhs.GetInt();
    int64_t r = rhs.IsInlineInt() ? rhs.GetInlineInt() : rhs.GetInt();
    Slot::StoreInt(lhs, SubWrap64(l, r));
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotFloat) {
    lhs = Slot::Float(lhs.GetFloat() - rhs.GetFloat());
  } else if (lhs.Type() == SlotInt && rhs.Type() == SlotFloat) {
    lhs = Slot::Float(static_cast<double>(lhs.GetInt()) - rhs.GetFloat());
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotInt) {
    lhs = Slot::Float(lhs.GetFloat() - static_cast<double>(rhs.GetInt()));
  } else {
    throw TypeError("unsupported types for binary operation[-]: {" + ToString(lhs) + ", " + ToString(rhs) + "}",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstArithMulLocal(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto b = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(b < LocalVars().size());
  auto &lhs = LocalVars()[a];
  auto &rhs = LocalVars()[b];

  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (rhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[b] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    // Inline Int47 decode when possible (branch-free); GetInt() covers the
    // heap-box fallback. Unsigned mul: well-defined wraparound.
    int64_t l = lhs.IsInlineInt() ? lhs.GetInlineInt() : lhs.GetInt();
    int64_t r = rhs.IsInlineInt() ? rhs.GetInlineInt() : rhs.GetInt();
    Slot::StoreInt(lhs, MulWrap64(l, r));
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotFloat) {
    lhs = Slot::Float(lhs.GetFloat() * rhs.GetFloat());
  } else if (lhs.Type() == SlotInt && rhs.Type() == SlotFloat) {
    lhs = Slot::Float(static_cast<double>(lhs.GetInt()) * rhs.GetFloat());
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotInt) {
    lhs = Slot::Float(lhs.GetFloat() * static_cast<double>(rhs.GetInt()));
  } else {
    throw TypeError("unsupported types for binary operation[*]: {" + ToString(lhs) + ", " + ToString(rhs) + "}",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstArithDivLocal(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto b = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(b < LocalVars().size());
  auto &lhs = LocalVars()[a];
  auto &rhs = LocalVars()[b];

  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (rhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[b] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    if (rhs.GetInt() == 0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    Slot result;
    result = Slot::Float(static_cast<double>(lhs.GetInt()) / static_cast<double>(rhs.GetInt()));
    result = Slot::Float(static_cast<double>(lhs.GetInt()) / static_cast<double>(rhs.GetInt()));
    lhs = std::move(result);
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotFloat) {
    if (rhs.GetFloat() == 0.0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    lhs = Slot::Float(lhs.GetFloat() / rhs.GetFloat());
  } else if (lhs.Type() == SlotInt && rhs.Type() == SlotFloat) {
    if (rhs.GetFloat() == 0.0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    lhs = Slot::Float(static_cast<double>(lhs.GetInt()) / rhs.GetFloat());
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotInt) {
    if (rhs.GetInt() == 0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    lhs = Slot::Float(lhs.GetFloat() / static_cast<double>(rhs.GetInt()));
  } else {
    throw TypeError("unsupported types for binary operation[/]: {" + ToString(lhs) + ", " + ToString(rhs) + "}",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  SyncMutatedModuleLocal(a, lhs);
}

// --- ArithConstLocal fused instructions ---
// Operate directly on vars[] slots, bypassing operand stack.
// Each replaces: LoadLocal a + LoadConst c + Binary{Sub,Mul,Div} + StoreLocal a

void VM::InstDecLocalInt(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto c = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(c < consts().size());
  auto &lhs = LocalVars()[a];
  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[c];
  // Runtime slot dispatch (see InstIncLocalInt): an int-annotated local can
  // hold a float slot after `/=`; decode it as its actual type instead.
  if (lhs.IsDouble()) {
    double sub = cons.type == ConstType_int ? static_cast<double>(cons.value.int_) : cons.value.float_;
    lhs = Slot::Float(lhs.GetFloat() - sub);
    SyncMutatedModuleLocal(a, lhs);
    return;
  }
  if (!lhs.IsInt()) {
    throw TypeError("-= only supports int or float, got: " + ToString(lhs), GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  lhs = Slot::Int(SubWrap64(lhs.GetInt(), cons.value.int_));
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstDecLocalFloat(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto c = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(c < consts().size());
  auto &lhs = LocalVars()[a];
  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[c];
  // Runtime slot dispatch (see InstIncLocalFloat): a float-annotated local
  // can hold an int slot; GetFloat() on it would read NaN.
  if (lhs.IsInt()) {
    lhs = Slot::Float(static_cast<double>(lhs.GetInt()) -
                      (cons.type == ConstType_int ? static_cast<double>(cons.value.int_) : cons.value.float_));
    SyncMutatedModuleLocal(a, lhs);
    return;
  }
  if (!lhs.IsDouble()) {
    throw TypeError("-= only supports int or float, got: " + ToString(lhs), GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  if (cons.type == ConstType_int) {
    lhs = Slot::Float(lhs.GetFloat() - static_cast<double>(cons.value.int_));
  } else {
    lhs = Slot::Float(lhs.GetFloat() - cons.value.float_);
  }
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstMulLocalInt(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto c = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(c < consts().size());
  auto &lhs = LocalVars()[a];
  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[c];
  // Runtime slot dispatch (see InstIncLocalInt).
  if (lhs.IsDouble()) {
    double mul = cons.type == ConstType_int ? static_cast<double>(cons.value.int_) : cons.value.float_;
    lhs = Slot::Float(lhs.GetFloat() * mul);
    SyncMutatedModuleLocal(a, lhs);
    return;
  }
  if (!lhs.IsInt()) {
    throw TypeError("*= only supports int or float, got: " + ToString(lhs), GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  lhs = Slot::Int(MulWrap64(lhs.GetInt(), cons.value.int_));
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstMulLocalFloat(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto c = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(c < consts().size());
  auto &lhs = LocalVars()[a];
  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[c];
  // Runtime slot dispatch (see InstIncLocalFloat).
  if (lhs.IsInt()) {
    lhs = Slot::Float(static_cast<double>(lhs.GetInt()) *
                      (cons.type == ConstType_int ? static_cast<double>(cons.value.int_) : cons.value.float_));
    SyncMutatedModuleLocal(a, lhs);
    return;
  }
  if (!lhs.IsDouble()) {
    throw TypeError("*= only supports int or float, got: " + ToString(lhs), GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  if (cons.type == ConstType_int) {
    lhs = Slot::Float(lhs.GetFloat() * static_cast<double>(cons.value.int_));
  } else {
    lhs = Slot::Float(lhs.GetFloat() * cons.value.float_);
  }
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstDivLocalInt(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto c = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(c < consts().size());
  auto &lhs = LocalVars()[a];
  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[c];
  double divisor;
  if (cons.type == ConstType_int) {
    if (cons.value.int_ == 0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    divisor = static_cast<double>(cons.value.int_);
  } else {
    if (cons.value.float_ == 0.0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    divisor = cons.value.float_;
  }
  // '/' is true division: the result is always a float, so an int-annotated
  // local transitions to float after the FIRST fused division. Dispatch on
  // the runtime slot type - unconditionally calling GetInt() would read the
  // NaN-boxed raw bits of the stored float as an integer and compound garbage
  // across iterations.
  double numerator;
  if (lhs.IsDouble()) {
    numerator = lhs.GetFloat();
  } else if (lhs.IsInt()) {
    numerator = static_cast<double>(lhs.GetInt());
  } else {
    throw TypeError("division only supports int or float, got: " + ToString(lhs), GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  lhs = Slot::Float(numerator / divisor);
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstDivLocalFloat(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto c = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(c < consts().size());
  auto &lhs = LocalVars()[a];
  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[c];
  double divisor;
  if (cons.type == ConstType_int) {
    if (cons.value.int_ == 0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    divisor = static_cast<double>(cons.value.int_);
  } else {
    if (cons.value.float_ == 0.0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    divisor = cons.value.float_;
  }
  // Dispatch on the runtime slot type: a float-annotated local can hold an
  // int (e.g. assigned a literal before the loop), and GetFloat() on an int
  // slot reads the NaN-boxed raw bits as a double.
  double numerator;
  if (lhs.IsDouble()) {
    numerator = lhs.GetFloat();
  } else if (lhs.IsInt()) {
    numerator = static_cast<double>(lhs.GetInt());
  } else {
    throw TypeError("division only supports int or float, got: " + ToString(lhs), GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  lhs = Slot::Float(numerator / divisor);
  SyncMutatedModuleLocal(a, lhs);
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
void __attribute__((always_inline)) VM::InstCompareLocalLocalJumpFalse(ssize_t offset) {
  const auto packed = static_cast<uint64_t>(offset);
  const auto compareOp = static_cast<ssize_t>(packed >> 56);
  const auto aIdx = static_cast<size_t>((packed >> 40) & 0xFFFFULL);
  const auto bIdx = static_cast<size_t>((packed >> 24) & 0xFFFFULL);
  const auto jumpTarget = static_cast<ssize_t>(packed & 0xFFFFFFULL);
  CHECK_IF_FAIL(aIdx < LocalVars().size());
  CHECK_IF_FAIL(bIdx < LocalVars().size());
  const auto &lhs = LocalVars()[aIdx];
  const auto &rhs = LocalVars()[bIdx];

  if (lhs.Type() == SlotInvalid) {
    CHECK_IF_FAIL(aIdx < LocalSyms().size());
    throw NameError("variable '" + LocalSyms()[aIdx] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (rhs.Type() == SlotInvalid) {
    CHECK_IF_FAIL(bIdx < LocalSyms().size());
    throw NameError("variable '" + LocalSyms()[bIdx] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  bool res = CompareValues(lhs, rhs, compareOp);

  if (!res) {
    // Same claimed-dispatch exemption as InstCompareLocalConstJumpFalse.
    if (E().jitRecording_ && E().jitRecorder_ != nullptr && !E().jitRecInstClaimed_) {
      uint64_t abortKey = JitHotKey(E().frame_->code, static_cast<size_t>(E().jitRecorder_->startPc_));
      E().untraceable_.Insert(abortKey);
      E().hotCounters_.erase(abortKey);
      E().jitRecording_ = false;
      E().jitRecorder_->Abort();
    }
    E().frame_->pc = jumpTarget;
    E().AnchorIP();
  }
  LOG_D << "CompareLocalLocalJumpFalse: op=" << compareOp << ", res=" << res << ", jumpTo=" << jumpTarget;
}
#pragma GCC diagnostic pop

void VM::InstTailCallSelf(ssize_t offset) {
  const size_t argc = static_cast<size_t>(offset);
  // Generator codes never receive this instruction (the pass skips them: a
  // generator self-call must build a fresh generator object, not run the
  // body inline). Bust on one anyway - it can only come from a bytecode
  // cache compiled before that rule.
  if (codes_[E().frame_->code].isGenerator) {
    throw RuntimeError("tail self-call in a generator code (stale bytecode cache); rebuild the module",
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (argc > E().frame_->numVars) {
    throw RuntimeError("tail call with more arguments than local variables.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  auto &callerStack = CurrentStack();
  if (callerStack.Size() < argc) {
    throw RuntimeError("tail call not enough arguments on stack.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  const auto argStartIndex = callerStack.Size() - argc;
  for (size_t i = 0; i < argc; ++i) {
    E().frame_->vars[i] = std::move(callerStack[argStartIndex + i]);
  }
  callerStack.Resize(argStartIndex);
  // Same recursion budget as a real frame push: the reuse does not move
  // frameDepth_, so an unbounded self tail chain would spin forever without
  // any diagnostic. The counter resets on the next real call (PushFrame).
  ++E().frame_->tailCallDepth_;
  if (E().frameDepth_ + E().frame_->tailCallDepth_ >= maxFrameDepth_) {
    throw RuntimeError("maximum recursion depth exceeded (limit " + std::to_string(maxFrameDepth_) + ")",
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  // Reset remaining vars, then fill omitted trailing parameters from the
  // declared defaults - the base call paths do this and the fusion must not
  // hand the re-entered frame uninitialized slots (observed as NameError on
  // the second round of a default-arg self recursion).
  for (size_t i = argc; i < E().frame_->numVars; ++i) {
    E().frame_->vars[i] = Slot();
  }
  const auto &selfCode = codes_[E().frame_->code];
  const size_t paramCount = selfCode.argNames.size();
  for (size_t i = argc; i < E().frame_->numVars && i < paramCount; ++i) {
    const auto &def = selfCode.argDefaults[i];
    if (HasArgDefault(def)) {
      E().frame_->vars[i] = ConvertConstType(def);
    } else {
      throw TypeError("missing required argument '" + selfCode.argNames[i] + "' for function '" + selfCode.name + "'",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }
  // Same parameter-annotation validation as the base call paths.
  ValidateParamTypes(selfCode, *E().frame_, argc, GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  // Jump to start of function - no returnStack push means this is a true tail call.
  // Non-tail self-recursive calls in the same chain keep their returnStack entries.
  if (traceActive_) {
    E().lastTraceLineno_ = 0;
    CallTraceHook("call", Slot::String(InternString(code().name.c_str())));
  }
  E().frame_->pc = 0;
  E().AnchorIP();
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
void __attribute__((always_inline)) VM::InstStoreLocalFast(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < LocalVars().size());
  LocalVars()[offset] = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
}
#pragma GCC diagnostic pop

}  // namespace vm
}  // namespace lang
