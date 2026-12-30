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

// Load/store instruction family: constants, name/local/global slots,
// block enter, dup, and the closure upvalue accessors, extracted
// verbatim from vm.cc.

#include "vm/vm.h"
#include "common/logger.h"
#include "common/corpus_hints.h"
#include "common/spell.h"

#include <string>
#include <vector>

// Name table of the compiler's intrinsic preset (defined in compiler.cc);
// extern here so runtime symbol suggestions include the builtin functions
// without pulling the compiler headers into the VM.
namespace lang::compiler {
extern const char *const kCompilerIntrinsicNames[];
extern const size_t kCompilerIntrinsicNameCount;
}  // namespace lang::compiler

namespace lang {
namespace vm {

void VM::InstLoadConst(ssize_t offset) {
  if (offset == -1) {
    // Placeholder for non-literal default (will be filled by class bytecode execution)
    LOG_D << "offset: -1 (placeholder for class init)";
    Slot placeholder;
    placeholder = Slot::Void();
    CurrentStack().EmplaceBack(std::move(placeholder));
    return;
  }
  if (offset < 0 || static_cast<size_t>(offset) >= consts().size()) {
    throw IndexError(
      "constant pool index " + std::to_string(offset) + " out of bounds (size=" + std::to_string(consts().size()) + ")",
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[offset];
  LOG_D << "offset: " << offset << ", type: " << cons.type;

  // Direct load from pre-converted constant - no string parsing
  Slot slot;
  switch (cons.type) {
    case ConstType_void:
      slot = Slot::Void();
      break;
    case ConstType_list:
    case ConstType_set:
    case ConstType_dict:
      // Container-aggregate pool constant (kw-call default fills emit these):
      // build a FRESH container per load so mutable defaults never alias
      // across calls, same contract as the runtime default-fill path.
      slot = ConvertConstAggregate(cons);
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
    case ConstType_fstr: {
      // Reuse the pre-interned GcString for this constant (filled by
      // PreInternCodeStringConstants) to avoid a hash lookup per LoadConst.
      const auto &code = codes_[E().frame_->code];
      GcString *gs = (static_cast<size_t>(offset) < code.constInternedGcStrings.size())
                       ? const_cast<GcString *>(
                           static_cast<const GcString *>(code.constInternedGcStrings[static_cast<size_t>(offset)]))
                       : nullptr;
      if (gs == nullptr) {
        if (memdbg::ConstAuditOn() && !memdbg::ConstAuditLive(cons.value.str)) {
          memdbg::BustConstantDangle(static_cast<uint32_t>(E().frame_->code), static_cast<uint32_t>(offset),
                                     cons.value.str);
        }
        gs = stringPool_.Intern(cons.value.str);
      }
      slot = Slot::InternedString(gs);
      break;
    }
    case ConstType_bytes: {
      const char *raw = cons.value.str != nullptr ? cons.value.str : "";
      auto *gb = GcNew<GcBytes>(raw, cons.strLen > 0 ? cons.strLen : std::strlen(raw));
      slot = Slot::Bytes(gb);
      break;
    }
    default:
      throw TypeError("unexpected constant type " + std::to_string(cons.type), GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
  }
  CurrentStack().EmplaceBack(std::move(slot));
}

// Known cross-language trap names: spellings that models habitually carry
// over from other languages (guiding errors; see
// design/ai_affinity_plan.md). Table lives in common/corpus_hints.h so the
// gen-stubs LLM bundle renders the same list.
static const char *GuidingNameHint(const std::string &name) {
  for (const auto &hint : common::kCorpusHints) {
    if (name == hint.name) {
      return hint.hint;
    }
  }
  return nullptr;
}

// Guiding-error helper: closest known name for a failed symbol load.
// Candidates: every active frame's code symbols, each module namespace's
// attrs, and the compiler's intrinsic preset. Error-path only, so the
// linear collection cost is fine.
std::string VM::SuggestLoadedName(const std::string &name) {
  std::vector<std::string> candidates;
  for (ssize_t depth = static_cast<ssize_t>(E().frameDepth_) - 1; depth >= 0; --depth) {
    const Frame &frame = E().frameStack_[depth];
    if (frame.code >= codes_.size()) {
      continue;
    }
    for (const auto &sym : codes_[frame.code].symbols) {
      if (!sym.empty()) {
        candidates.push_back(sym);
      }
    }
    if (frame.moduleObject != nullptr) {
      frame.moduleObject->attrs.ForEach(
        [&candidates, this](const uint32_t &id, Slot &) { candidates.push_back(NameFromId(id)); });
    }
  }
  for (size_t i = 0; i < lang::compiler::kCompilerIntrinsicNameCount; ++i) {
    candidates.push_back(lang::compiler::kCompilerIntrinsicNames[i]);
  }
  return al::SuggestName(name, candidates);
}

// Load a value by name which stored before.
void VM::InstLoadName(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < LocalSyms().size());
  const auto &name = LocalSyms()[offset];

  LOG_D << "offset: " << offset << ", name: " << name;

  // Check inline cache first (only for data values: int, float, bool, string)
  // NOT for functions, classes, or closure refs which need FindLoadedName's full resolution
  size_t pc = E().frame_->pc - 1;  // Current instruction index (pc was already incremented)
  uint64_t cacheKey = (static_cast<uint64_t>(E().frame_->code) << 32) | pc;
  auto *cacheVal = E().inlineCache_.Find(cacheKey);
  if (cacheVal != nullptr) {
    auto [frameDepth, varIndex, isValid] = *cacheVal;
    // Only depth 0 (the current frame) may hit. The key (code, pc) does not
    // identify an activation: entries recorded at distance d > 0 point at
    // whatever frame sat below the top when cached, and after the call
    // returns that array slot holds an inactive or unrelated frame whose
    // vars still carry old values - the type-tag check below happily serves
    // them. Frames are recycled at the same array index, so no cheap
    // identity check can rescue a d > 0 entry; only the current frame is
    // self-identifying (frameStack_.back() by construction).
    if (isValid && frameDepth == 0 && varIndex >= 0 &&
        varIndex < static_cast<ssize_t>(E().frameStack_.back().vars.size())) {
      Frame &cachedFrame = E().frameStack_.back();
      Slot &slot = cachedFrame.vars[varIndex];
      // Only use cache for simple data types (int, float, bool, string)
      if (slot.Type() == SlotInt || slot.Type() == SlotFloat || slot.Type() == SlotBool || slot.Type() == SlotString) {
        LOG_D << "inline cache hit: depth=" << frameDepth << ", index=" << varIndex;
        CurrentStack().EmplaceBack(slot);
        return;
      }
    }
  }

  // A reset slot read (loop-body binding before its first assignment of the
  // iteration) raises here: the deferred load must not walk outer frames,
  // whose same-name bindings the body binding shadows.
  if (IsResetSlot(offset) && offset < static_cast<ssize_t>(LocalVars().size()) &&
      LocalVars()[static_cast<size_t>(offset)].Type() == SlotInvalid) {
    ThrowResetSlotReadError(offset);
  }

  // Cache miss or complex type - use full resolution
  auto *slot = FindLoadedName(name);
  if (slot == nullptr) {
    const char *hint = GuidingNameHint(name);
    if (hint != nullptr) {
      throw NameError("not defined symbol: '" + name + "'. -- " + hint, GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    throw NameError(al::AppendSuggestion("not defined symbol: '" + name + "'.", SuggestLoadedName(name)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Cache only simple data types found in the CURRENT frame's vars (not
  // functions, objects, refs, and not parent-frame slots - see hit path).
  if (slot->Type() == SlotInt || slot->Type() == SlotFloat || slot->Type() == SlotBool || slot->Type() == SlotString) {
    Frame &cur = E().frameStack_.back();
    if (cur.vars.size() > 0 && slot >= &cur.vars[0] && slot < &cur.vars[0] + cur.vars.size()) {
      ssize_t idx = static_cast<ssize_t>(slot - &cur.vars[0]);
      E().inlineCache_.Insert(cacheKey, {0, idx, true});
      LOG_D << "cached: depth=0, index=" << idx;
    }
  }

  LOG_D << "load: " << ToString(*slot);
  CurrentStack().EmplaceBack(*slot);
}

// Store a slot by name for latish load.
void VM::InstStoreName(ssize_t offset) {
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack is empty.\nfail to store name.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &name = LocalSyms()[offset];
  LOG_D << "offset: " << offset << ", name: " << name;

  // Check inline cache first (fast path: direct vars access)
  size_t pc = E().frame_->pc - 1;
  uint64_t cacheKey = (static_cast<uint64_t>(E().frame_->code) << 32) | pc;
  auto *cacheVal = E().storeCache_.Find(cacheKey);
  if (cacheVal != nullptr) {
    auto [frameDepth, varIndex, isVars] = *cacheVal;
    // Same activation rule as the load cache: only depth 0 (the current
    // frame) may hit. A d > 0 entry writes into whatever frame now sits at
    // that distance - after the cached call returned, that is an inactive or
    // unrelated frame, so the stored value would land outside the live
    // activation entirely.
    if (frameDepth == 0) {
      Frame &cachedFrame = E().frameStack_.back();
      if (isVars && varIndex >= 0 && varIndex < static_cast<ssize_t>(cachedFrame.vars.size())) {
        cachedFrame.vars[varIndex] = std::move(CurrentStack().Back());
        CurrentStack().PopBack();
        LOG_D << "store cache hit: depth=" << frameDepth << ", vars index=" << varIndex;
        return;
      }
    }
  }

  // Cache miss - use full resolution
  Slot *slot = FindLoadedName(name);
  if (slot == nullptr) {
    // Not found - create new variable in current frame's names
    LOG_D << "no defined symbol: '" + name + "' in current frame, creating new.";
    names()[name] = std::move(CurrentStack().Back());
  } else {
    // Check if the found slot belongs to a parent frame (not the current eval frame).
    // StoreName is only used for module-level code and eval/exec - closures use
    // StoreUpvalue for outer scope variables. If the slot is in a parent frame,
    // redirect the store to the current frame's names dict so eval/exec with
    // custom namespace dicts properly capture the variable.
    bool isCurrentFrame = !E().frame_->vars.empty() && slot >= &E().frame_->vars[0] &&
                          slot < &E().frame_->vars[0] + E().frame_->vars.size();
    if (!isCurrentFrame) {
      LOG_D << "slot in parent frame, redirecting to names dict.";
      names()[name] = std::move(CurrentStack().Back());
    } else {
      LOG_D << "found symbol: '" + name + "', storing value.";
      *slot = std::move(CurrentStack().Back());

      // Cache the location for future stores (only for vars slots, not names
      // hash map; only the current frame's vars - see the hit path above).
      Frame &cur = E().frameStack_.back();
      if (cur.vars.size() > 0 && slot >= &cur.vars[0] && slot < &cur.vars[0] + cur.vars.size()) {
        ssize_t idx = static_cast<ssize_t>(slot - &cur.vars[0]);
        E().storeCache_.Insert(cacheKey, {0, idx, true});
        LOG_D << "store cached: depth=0, vars index=" << idx;
      }
    }
  }
  CurrentStack().PopBack();
}

// Load a value by offset which stored before.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
void __attribute__((always_inline)) VM::InstLoadLocal(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < LocalVars().size());
  auto &slot = LocalVars()[offset];
  if (slot.Type() == SlotInvalid) {
    // A reset slot is a loop-body binding whose body reads it before the
    // first top-level assignment of the iteration: the reset at iteration
    // start makes the read a NameError. The fall-through below must not
    // answer it from an outer frame - the body binding shadows that binding
    // for the whole loop.
    if (IsResetSlot(offset)) {
      ThrowResetSlotReadError(offset);
    }
    // SlotInvalid means the variable was never assigned in this scope.
    // This can happen with forward-referenced variables added by the
    // compiler's fallback path (e.g., variables referenced before their
    // defining exec() call).  Fall through to FindLoadedName to search
    // the full active frame stack.
    const auto &name = LocalSyms()[offset];
    Slot *found = FindLoadedName(name);
    if (found != nullptr) {
      CurrentStack().EmplaceBack(*found);
      return;
    }
    throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  // Hot-path trace gate: the decision is cached at first call so the disabled
  // cost is one plain load + branch instead of the logger's atomic gate read
  // on every instruction dispatch. These traces are Verbose-level so
  // AL_LOG_MODULES=vm:debug stays readable (use vm:verbose for them).
  static const bool sTraceLocals = ::lang::log::ShouldLog(::lang::log::Level::Verbose, __FILE__);
  if (sTraceLocals) {
    const auto &dbgName = LocalSyms()[offset];
    LOG_V << "offset: " << offset << ", name: " << dbgName << ", load: " << ToString(slot);
  }
  CurrentStack().EmplaceBack(slot);
}
#pragma GCC diagnostic pop

// Mirror a store into the main module frame's global-var array (moduleVarsMirror_).
// Only mirrors when the store targets the actual main module root frame
// (E().frameStack_[0] with code index 0) - function-local stores use function-
// symbol offsets and must NOT be mirrored. The mirror survives the main
// coroutine's DONE cleanup (which clears the real module frame) so exit
// handlers can read module globals after the program's main code has finished.
void VM::MirrorMainModuleVar(ssize_t offset, const Slot &slot) {
  if (E().frame_ == nullptr || &E().frameStack_[0] != E().frame_ || E().frame_->type != CodeModule ||
      E().frame_->code != 0) {
    return;
  }
  auto globalLock = LockGlobalVars();
  if (offset + 1 > static_cast<ssize_t>(moduleVarsMirror_.size())) {
    moduleVarsMirror_.resize(offset + 1);
  }
  moduleVarsMirror_[offset] = slot;
}

// A fused in-place arithmetic op (IncLocal/ArithLocal/DecLocalInt family)
// mutated a module-frame local. Module-frame locals ARE module globals, so
// the new value must reach the module namespace attrs exactly like the
// StoreLocal module branch does; otherwise function-frame LoadGlobal readers
// resolve through the attrs and see a stale value
// (test_http_post_streaming_large.al: the http handler read the pre-loop
// bigBody). Block-scoped slots are skipped: their binding dies at block or
// loop exit and the namespace never sees its value. Self-guarded:
// function/class frames return immediately.
void VM::SyncMutatedModuleLocal(size_t localIndex, const Slot &slot) {
  if (E().frame_ != nullptr && E().frame_->type == CodeModule && E().frame_->moduleObject != nullptr) {
    if (IsBlockScopedSym(static_cast<ssize_t>(localIndex))) {
      return;
    }
    SyncModuleAttr(LocalSyms()[localIndex], slot);
    MirrorMainModuleVar(static_cast<ssize_t>(localIndex), slot);
  }
}

// Store a slot by offset for latish load.
void VM::InstStoreLocal(ssize_t offset) {
  // Same cached hot-path trace gate as InstLoadLocal (see comment there).
  static const bool sTraceLocals = ::lang::log::ShouldLog(::lang::log::Level::Verbose, __FILE__);
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack is empty.\nfail to store local.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  auto slot = CurrentStack().Back();
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < LocalSyms().size());
  if (E().frame_->moduleObject != nullptr && E().frame_->type == CodeModule) {
    // Module frame: needs name lookup, initializer override, module attr sync.
    // A block-scoped slot (a loop element, a block-owned binding) stays in
    // frame storage only: its binding dies at block exit, so the namespace
    // must never see its value - the initializer override is a module-global
    // mechanism and is skipped with the sync and the mirror.
    const auto &name = LocalSyms()[offset];
    const bool blockScoped = IsBlockScopedSym(offset);
    if (!blockScoped) {
      slot = ApplyModuleInitializerOverride(name, slot);
    }
    GrowFrameVars(static_cast<size_t>(offset));
    LocalVars()[offset] = slot;
    if (!blockScoped) {
      if (E().frameDepth_ == 1 && E().frame_ == &E().frameStack_[0]) {
        E().syncedVarWrites_.push_back(offset);
      }
      SyncModuleAttr(name, slot);
      MirrorMainModuleVar(offset, slot);
    }
    if (sTraceLocals) {
      LOG_V << "offset: " << offset << ", name: " << name << ", store: " << ToString(slot);
    }
  } else if (!LocalVars().empty() && LocalVars()[0].Type() == SlotObject) {
    GrowFrameVars(static_cast<size_t>(offset));
    Object *obj = static_cast<Object *>(LocalVars()[0].GetPtr());
    uint32_t nameId = SymInternId(offset);
    // ins-check (AL_GC_STATS token, no-op unless set): the synced local
    // becomes an attribute of the receiver - a value reaching the receiver
    // closes a cycle.
    CycleInsertionCheck(reinterpret_cast<GcHeader *>(obj), slot);
    // The receiver object can be shared across workers: guard the Find+Insert
    // pair against a concurrent dynamic-attr Insert's Rehash.
    {
      ContainerGuard containerGuard(*this);
      if (obj != nullptr && obj->attrs.Find(nameId) != nullptr &&
          (LocalVars()[offset].Type() == SlotInvalid || LocalVars()[offset].Type() == SlotEnd)) {
        obj->attrs.Insert(nameId, slot);
        obj->NoteAttrValue(slot);
      }
    }
    LocalVars()[offset] = slot;
    if (sTraceLocals) {
      const auto &name = LocalSyms()[offset];
      LOG_V << "offset: " << offset << ", name: " << name << ", store: " << ToString(slot);
    }
  } else {
    // Regular function: fast path - just store directly, no function calls or lookups
    LocalVars()[offset] = slot;
    MirrorMainModuleVar(offset, slot);
    if (sTraceLocals) {
      const auto &name = LocalSyms()[offset];
      LOG_V << "offset: " << offset << ", name: " << name << ", store: " << ToString(slot);
    }
  }
  CurrentStack().PopBack();
}

// Declare a variable without initialization.
void VM::InstDeclareVar(ssize_t offset) {
  static const bool sTraceLocals = ::lang::log::ShouldLog(::lang::log::Level::Verbose, __FILE__);
  if (sTraceLocals) {
    LOG_V << "offset: " << offset << ", name: " << LocalSyms()[offset];
  }
  // Ensure the slot exists and mark as declared but uninitialized.
  GrowFrameVars(static_cast<size_t>(offset));
  // SlotInvalid marks the variable as declared but uninitialized.
  LocalVars()[offset] = Slot();
}

// Load a value by offset which stored before.
void VM::InstLoadGlobal(ssize_t offset) {
  if (E().frame_->moduleObject != nullptr) {
    // Parallel-safe: the attrs Find/Insert pair must not race a concurrent
    // module-global store from another worker.
    auto globalLock = LockGlobalVars();
    const auto &moduleCode = codes_[E().frame_->moduleObject->classCodeIndex];
    if (offset >= 0 && offset < static_cast<ssize_t>(moduleCode.symbols.size())) {
      const auto &name = moduleCode.symbols[offset];
      uint32_t nameId = SymInternId(E().frame_->moduleObject->classCodeIndex, offset);
      auto *found = E().frame_->moduleObject->attrs.Find(nameId);
      if (found == nullptr) {
        // Check if this name is a registered native class (lazy creation).
        // Entry-module functions previously reached this name through the
        // legacy path (which performs this check); keep parity now that they
        // resolve through the module-attr path.
        auto ncIt = nativeClassIndex_.find(name);
        if (ncIt != nativeClassIndex_.end()) {
          Slot ncSlot;
          ncSlot = Slot::NativeClass(static_cast<int64_t>(ncIt->second));
          E().frame_->moduleObject->attrs.Insert(nameId, ncSlot);
          CurrentStack().EmplaceBack(ncSlot);
          return;
        }
        // Check for incorrect capitalization of known renamed symbols
        if (name == "mkdir") {
          throw AttributeError("'mkdir' is incorrect, use 'mkDir'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "chdir") {
          throw AttributeError("'chdir' is incorrect, use 'chDir'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "findall") {
          throw AttributeError("'findall' is incorrect, use 'findAll'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "fullmatch") {
          throw AttributeError("'fullmatch' is incorrect, use 'fullMatch'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "finditer") {
          throw AttributeError("'finditer' is incorrect, use 'findIter'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "zeros_like") {
          throw AttributeError("'zeros_like' is incorrect, use 'zerosLike'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "ones_like") {
          throw AttributeError("'ones_like' is incorrect, use 'onesLike'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "PI") {
          throw AttributeError("'PI' is incorrect, use 'pi'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "E") {
          throw AttributeError("'E' is incorrect, use 'e'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "udpSendto") {
          throw AttributeError("'udpSendto' is incorrect, use 'udpSendTo'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "udpRecvfrom") {
          throw AttributeError("'udpRecvfrom' is incorrect, use 'udpRecvFrom'", GetCurrentFileName(),
                               GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "cwd") {
          throw AttributeError("'cwd' is incorrect, use 'os.getCwd()'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        }
        if (CoroTraceEnabled()) {
          std::fprintf(stderr,
                       "[COROTRACE] loadglobal-miss module=%p moduleCode=%zu frameCode=%zu offset=%zd name=%.30s "
                       "nameId=%u attrsSize=%zu coro=%p\n",
                       (void *)E().frame_->moduleObject, (size_t)E().frame_->moduleObject->classCodeIndex,
                       (size_t)E().frame_->code, offset, name.c_str(), nameId, E().frame_->moduleObject->attrs.Size(),
                       (void *)E().currentCoro_);
          E().frame_->moduleObject->attrs.ForEach([this](const uint32_t &k, const Slot &) {
            std::fprintf(stderr, "[COROTRACE]   attr-present id=%u name=%.30s\n", k, this->NameFromId(k).c_str());
          });
        }
        const char *hint = GuidingNameHint(name);
        if (hint != nullptr) {
          throw NameError("undefined module symbol '" + name + "' -- " + hint, GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
        }
        throw NameError(al::AppendSuggestion("undefined module symbol '" + name + "'", SuggestLoadedName(name)),
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      LOG_D << "module global load: " << name << " = " << ToString(*found);
      CurrentStack().EmplaceBack(*found);
      return;
    }
  }
  if (offset < 0 || static_cast<size_t>(offset) >= GlobalSyms().size()) {
    throw IndexError("global symbol offset out of bounds: " + std::to_string(offset), GetCurrentFileName(),
                     GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &name = GlobalSyms()[offset];
  LOG_D << "offset: " << offset << "/" << GlobalVars().size() << ", name: " << name;
  if (offset >= static_cast<ssize_t>(GlobalVars().size())) {
    GlobalVars().resize(offset + 1);
  }
  auto *slot = &GlobalVars()[offset];
  LOG_D << "load: " << ToString(*slot);
  if (slot->Type() == SlotInvalid || slot->Type() == SlotEnd) {
    // Check if this name is a registered native class (lazy creation).
    auto ncIt = nativeClassIndex_.find(name);
    if (ncIt != nativeClassIndex_.end()) {
      Slot ncSlot;
      ncSlot = Slot::NativeClass(static_cast<int64_t>(ncIt->second));
      *slot = ncSlot;
      CurrentStack().EmplaceBack(ncSlot);
      return;
    }
    throw NameError("undefined symbol '" + name + "'", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                    GetCurrentColLen());
  }
  CurrentStack().EmplaceBack(*slot);
}

// Store a slot by offset for latish load.
void VM::InstStoreGlobal(ssize_t offset) {
  if (E().frame_->moduleObject != nullptr) {
    const auto &moduleCode = codes_[E().frame_->moduleObject->classCodeIndex];
    if (offset >= 0 && offset < static_cast<ssize_t>(moduleCode.symbols.size())) {
      const auto &name = moduleCode.symbols[offset];
      if (CurrentStack().Empty()) {
        throw RuntimeError("stack is empty.\nfail to store module global.", GetCurrentFileName(), GetCurrentLineno(),
                           GetCurrentColStart(), GetCurrentColLen());
      }
      auto slot = CurrentStack().Back();
      slot = ApplyModuleInitializerOverride(name, slot);
      uint32_t nameId = SymInternId(E().frame_->moduleObject->classCodeIndex, offset);
      if (CoroTraceEnabled() && name == "ticker") {
        std::fprintf(stderr, "[COROTRACE] store-global ticker nameId=%u val=%lld\n", nameId,
                     (long long)(slot.IsInt() ? slot.GetInt() : -1));
      }
      {
        auto globalLock = LockGlobalVars();
        E().frame_->moduleObject->attrs.Insert(nameId, slot);
      }
      // Only module-level frames keep their module variables in LocalVars().
      // For method/function frames (e.g. a class method writing a module
      // global via extern), LocalVars() is the method's own local array and
      // must NOT be written here - the offset is a module-symbol index, not
      // a local slot, and writing would silently clobber a method local
      // (lama input.al: textResult slot 48 overwritten by _draftInput=="").
      if (E().frame_->type == CodeModule && offset < static_cast<ssize_t>(LocalVars().size())) {
        LocalVars()[offset] = slot;
      }
      // When the store targets the coroutine root's own module, also sync the
      // root's global-var array: module-level code of that module reads its
      // globals through the vars array (StoreLocal/LoadLocal), so an
      // extern store from a function frame that only updates the module attrs
      // would leave module-level readers with a stale value
      // (tests/basic/test_extern_nested.al: module `b` stays 100).
      if (!E().frameStack_.empty() && E().frameStack_.front().moduleObject == E().frame_->moduleObject) {
        auto &rootVars = E().frameStack_.front().vars;
        if (offset >= static_cast<ssize_t>(rootVars.size())) {
          rootVars.resize(offset + 1);
        }
        rootVars[offset] = slot;
        E().syncedVarWrites_.push_back(offset);
      }
      // Keep moduleVarsMirror_ fresh for exit handlers (self-guarded to the
      // main module frame).
      MirrorMainModuleVar(offset, slot);
      CurrentStack().PopBack();
      LOG_D << "module global store: " << name << " = " << ToString(slot);
      return;
    }
  }
  if (offset < 0 || static_cast<size_t>(offset) >= GlobalSyms().size()) {
    throw IndexError("global symbol pool index " + std::to_string(offset) +
                       " out of bounds (size=" + std::to_string(GlobalSyms().size()) + ")",
                     GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &name = GlobalSyms()[offset];
  LOG_D << "offset: " << offset << ", name: " << name;
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack is empty.\nfail to store global.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  if (offset >= static_cast<ssize_t>(GlobalVars().size())) {
    GlobalVars().resize(offset + 1);
  }
  GlobalVars()[offset] = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  // Mirror stores that target the main module frame (GlobalVars() of a code-0
  // root) so exit handlers can still read module globals after the main
  // coroutine is cleaned up. Guarded by E().frameStack_[0].code to avoid mirroring
  // imported-module coroutine roots that use different symbol offsets.
  if (!E().frameStack_.empty() && E().frameStack_[0].type == CodeModule && E().frameStack_[0].code == 0) {
    const Slot &mirrorVal = GlobalVars()[offset];
    if (offset + 1 > static_cast<ssize_t>(moduleVarsMirror_.size())) {
      moduleVarsMirror_.resize(offset + 1);
    }
    moduleVarsMirror_[offset] = mirrorVal;
  }
  // For module-level code in sub-frames (eval), sync to local vars too
  if (E().frameDepth_ > 1 && E().frame_->type == CodeModule && offset < static_cast<ssize_t>(LocalVars().size())) {
    LocalVars()[offset] = GlobalVars()[offset];
  }
}

void VM::InstLoadOps(ssize_t offset) {
  const auto &name = ops::ToStr((ops::Op)offset);
  LOG_D << "offset: " << offset << ", name: " << name;
  Slot opsSlot;
  opsSlot = Slot::Ops((ops::Op)offset);
  CurrentStack().EmplaceBack(std::move(opsSlot));
}

// Just pop up the top slot.
void VM::InstPopTop(ssize_t offset) {
  LOG_D << "offset: " << offset
        << ", return value: " << (CurrentStack().Empty() ? "<null>" : ToString(CurrentStack().Back()))
        << ", stack size: " << CurrentStack().Size();
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack is empty.\nfail to pop top.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  CurrentStack().PopBack();
}

// Custom InstBinaryAdd: extends the BINARY_OP macro pattern with list support
void VM::InstEnterBlock(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < codes().size());
  const auto &block = codes()[offset];
  LOG_D << "offset: " << offset << ", block: " << block.name;
}

void VM::InstDupTop(ssize_t offset) {
  if (CurrentStack().Empty()) {
    return;
  }
  CurrentStack().EmplaceBack(CurrentStack().Back());
}

void VM::InstLoadUpvalue(ssize_t offset) {
  // A frame with no bound upvalue array must never reach here: the compiler
  // only emits LoadUpvalue for codes with freeVarNames, and every call path
  // that can run such a code binds the array (CallCode, method dispatch via
  // FindMethodClosureWithUpvalues, generator frames). A null array means a
  // dispatch path dropped the closure binding - fail loudly instead of
  // faulting on a null dereference.
  if (E().frame_->upvalues == nullptr) {
    throw RuntimeError("upvalue read in a frame without bound upvalues (closure binding missing on the call path)",
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  Upvalue *uv = E().frame_->upvalues[offset];
  // Pin-then-branch read: a reader that sees open copies the frame slot
  // under its pin (the close's drain waits for the pin), a reader that sees
  // closing/closed drops the pin first and waits for the publish, then
  // reads the stable heapValue. Copying into the local BEFORE dropping the
  // pin keeps the GC payload retained across the window.
  uv->readers.fetch_add(1, std::memory_order_acq_rel);
  uint8_t st = uv->closeState.load(std::memory_order_acquire);
  bool pinned = st == kUvOpen;
  Slot value;
  if (pinned) {
    value = *uv->stackPtr;
    uv->readers.fetch_sub(1, std::memory_order_acq_rel);
  } else {
    uv->readers.fetch_sub(1, std::memory_order_acq_rel);
    while (uv->closeState.load(std::memory_order_acquire) != kUvClosed) {
    }
    value = uv->heapValue;
  }
  // A forward-captured parent local (late-assignment capture) aliases
  // the parent's frame slot, which stays invalid until the assignment runs.
  // Reading it before that is the same misuse family as LoadLocal/LoadName's
  // "used before initialization" -- diagnose with the captured name instead of
  // letting the invalid slot flow into user data.
  if (value.IsInvalid()) {
    const auto &freeVars = codes_[E().frame_->code].freeVarNames;
    const auto &name = (static_cast<size_t>(offset) < freeVars.size()) ? freeVars[static_cast<size_t>(offset)] : "?";
    throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  LOG_D << "offset: " << offset << ", value: " << ToString(value);
  CurrentStack().EmplaceBack(value);
}

// Push the running closure: the compiler emits LoadSelf for a named nested
// function reading its own name in value position. The frame anchors the
// closure in retainedCallable for its whole lifetime (DoCall's move, the
// generator anchor, the direct-call fallbacks), and the stack copy takes its
// own reference, so the own-name read never captures the enclosing binding -
// the closure holding itself through an upvalue would be an unbreakable
// reference cycle. A nested function's frame always enters through one of
// the anchoring call paths; an empty anchor here means a call path dropped
// the closure identity.
void VM::InstLoadSelf(ssize_t offset) {
  LOG_D << "offset: " << offset;
  const Slot &self = E().frame_->retainedCallable;
  const SlotType st = self.Type();
  if (st != SlotFunction && st != SlotGraph && st != SlotClass) {
    throw RuntimeError(
      "self reference in a frame without a running closure (closure identity missing on the call path)",
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  CurrentStack().EmplaceBack(self);
}

void VM::InstStoreUpvalue(ssize_t offset) {
  auto slot = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  if (E().frame_->upvalues == nullptr) {
    throw RuntimeError("upvalue write in a frame without bound upvalues (closure binding missing on the call path)",
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  Upvalue *uv = E().frame_->upvalues[offset];
  // Same pin-then-branch protocol as the load: the open-branch store runs
  // under the pin (the close's drain waits for it), the closed branch
  // waits for the publish and writes the stable heapValue.
  uv->readers.fetch_add(1, std::memory_order_acq_rel);
  uint8_t st = uv->closeState.load(std::memory_order_acquire);
  Slot *target = nullptr;
  if (st == kUvOpen) {
    target = uv->stackPtr;
  } else {
    uv->readers.fetch_sub(1, std::memory_order_acq_rel);
    while (uv->closeState.load(std::memory_order_acquire) != kUvClosed) {
    }
    target = &uv->heapValue;
  }
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE] store-upvalue val=%lld closed=%d cell=%p frame=%p\n",
                 (long long)(slot.IsInt() ? slot.GetInt() : -1), (int)(st != kUvOpen), (void *)target,
                 (void *)E().frame_);
  }
  *target = slot;
  if (st == kUvOpen) {
    uv->readers.fetch_sub(1, std::memory_order_acq_rel);
  }
  LOG_D << "offset: " << offset << ", stored: " << ToString(slot);
}

}  // namespace vm
}  // namespace lang
