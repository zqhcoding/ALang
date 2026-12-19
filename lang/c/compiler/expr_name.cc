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

// Name resolution and literal expression compilation, extracted
// verbatim from compiler.cc.

#include "compiler/compiler.h"
#include "compiler_internal.h"
#include "cache/bytecode_cache.h"  // BytecodeCache implementation
#include "compiler/cache/module_path.h"
#include "compiler/pass/bytecode_passes.h"

#include "common/common.h"
#include "common/corpus_hints.h"
#include "common/diagnostic.h"
#include "common/env_limits.h"
#include "ops/ops_name.h"
#include "native/native_class.h"
#include "native/exception.h"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <filesystem>

#define TO_STR(s) #s
#define INSTRUCTION(I) TO_STR(I),

namespace lang {
namespace compiler {

bool Compiler::CompileBareNameDeclaration(const std::string &name, ExprConstPtr nameExpr) {
  // Known cross-language trap names never become declarations: a bare `go`
  // (or None/async/lambda/...) on its own line is a carried-over construct,
  // and the guiding-error surface (the runtime LoadGlobal miss that names
  // the ALang spelling) is the whole point of recognizing it. Compile the
  // statement as a plain read instead.
  for (const auto &hint : common::kCorpusHints) {
    if (name == hint.name) {
      return false;
    }
  }
  // An existing binding anywhere visible makes the statement a no-op: the
  // bare name neither clears the bound value nor creates a shadow. This
  // covers locals/params of the current code, anything on the enclosing
  // scope chain (module globals included), and builtin-function names.
  if (FindSymbolIndex(name) != -1) {
    return true;
  }
  size_t chainCodeIndex = 0;
  int chainDepth = 0;
  if (FindSymbolInScopeChain(name, chainCodeIndex, chainDepth) != -1) {
    return true;
  }
  const auto globalIdx = FindGlobalSymbolIndex(name);
  if (globalIdx != -1 && globalIdx < static_cast<ssize_t>(intrinsicSize_)) {
    return true;
  }
  // An expired name (its block-scoped binding died) re-creates the binding.
  // The fresh binding lives in the innermost open block (it dies at block
  // exit) or at function/module root level (it persists); AddSymbol binds
  // the name and RegisterBlockOwned handles the block ownership, the
  // expiry bookkeeping and the module-frame namespace skip.
  const ssize_t symIdx = AddSymbol(name);
  RegisterBlockOwned(symIdx);
  CurrentCode().localDeclNames.insert(name);
  NoteModuleFuncRebind(name);
  MarkNameMaybeUnassigned(name);
  LOG_D << "bare-name declaration: " << name << ", index: " << symIdx;
  return true;
}

bool Compiler::CompileName(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Name) {
    return false;
  }
  const auto &name = *expr->expr.Name.identifier;
  const auto lineno = expr->lineStart;
  int nameColLen = expr->columnEnd - expr->columnStart;
  if (nameColLen < 1) {
    nameColLen = 1;
  }

  // void keyword: emit LoadConst with ConstType_void
  if (name == "void") {
    const auto index = FindConstantIndex("void", ConstType_void);
    InstCall load = {.inst = Inst_LoadConst,
                     .offset = index != -1 ? index : static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                     .lineno = lineno,
                     .colStart = expr->columnStart,
                     .colLen = nameColLen};
    if (index == -1) {
      Constant cons = {.type = ConstType_void};
      constantPool(CurrentCodeIndex()).emplace_back(cons);
    }
    AddInstruction(load);
    LOG_D << "void keyword: LoadConst void";
    return true;
  }

  // Check if name was declared with 'extern' -- resolve to nearest enclosing scope
  if (externDeclaredNames_.count(name)) {
    size_t foundCodeIndex;
    int depth;
    auto symIndex = FindNearestEnclosingSymbol(name, foundCodeIndex, depth);

    if (symIndex != -1 && depth > 0) {
      // Found in a parent function scope -> use upvalue
      ssize_t upvalIndex = UpvalueIndexForName(name);
      PropagateFreeVar(name, depth, symIndex, foundCodeIndex, false);
      MarkOuterNameRead(name);

      InstCall load = {.inst = Inst_LoadUpvalue,
                       .offset = upvalIndex,
                       .lineno = lineno,
                       .colStart = expr->columnStart,
                       .colLen = nameColLen};
      LOG_D << "extern load (parent scope): " << name << ", depth: " << depth << ", upval index: " << load.offset;
      AddInstruction(load);
    } else {
      // Found in module scope or not found -- use global
      if (symIndex == -1) {
        NoteExternGlobalCreation(name, lineno, expr->columnStart, nameColLen);
        AddGlobalSymbol(name);
        symIndex = FindGlobalSymbolIndex(name);
      } else {
        symIndex = FindGlobalSymbolIndex(name);
      }
      InstCall load = {.inst = Inst_LoadGlobal,
                       .offset = symIndex,
                       .lineno = lineno,
                       .colStart = expr->columnStart,
                       .colLen = nameColLen};
      LOG_D << "extern load (global): " << name << ", index: " << load.offset;
      AddInstruction(load);
      MarkOuterNameRead(name);
    }
    return true;
  }

  // First try local symbol pool (current scope)
  // But exclude symbols from outer scopes that were added for closure access
  auto localIndex = FindSymbolIndex(name);
  if (localIndex != -1 && !IsOuterScopeSymbol(name)) {
    // A pool entry that is not a declared local may be an attribute-name
    // string interned as a LoadAttr/StoreAttr offset during obj.attr
    // compilation -- e.g. an attribute read of the same name as an imported
    // module namespace. Its frame slot is never written; loading it as a
    // local reads frame garbage. When the name is an imported module
    // namespace binding, fall through to the scope chain / module scope so
    // the namespace object resolves. A real local of this scope (local
    // assignment or function-scope import) still takes the local path.
    bool phantomModuleRef = CurrentCode().type == CodeFunction && CurrentCode().localDeclNames.count(name) == 0 &&
                            importedNamespaceToModule_.count(name) > 0;
    // Check if this name is actually a class attribute, not a local variable.
    // AddSymbol() may have added the name to the symbol pool for LoadAttr offset
    // during this.attr compilation. In that case, the name is a class attribute
    // and should be accessed via this.attr, not LoadLocal.
    // However, method parameters with the same name as a class attribute
    // should still be treated as local variables (parameters take precedence).
    bool isClassAttr = false;
    if (CurrentCode().type == CodeFunction) {
      size_t classIdx = CurrentCode().parentClassCodeIndex;
      if (classIdx > 0 && classIdx < codes_.size() && codes_[classIdx].type == CodeClass) {
        isClassAttr = codes_[classIdx].classAttrNames.count(name) > 0;
        if (isClassAttr) {
          // A real local of this scope shadows the same-name attribute for
          // bare reads: a for-in element binding, a declared
          // local or a parameter wins over the attribute. Interned
          // attribute-name strings (no localDeclNames entry) keep
          // resolving to the attribute.
          if (CurrentCode().localDeclNames.count(name) > 0) {
            isClassAttr = false;
          } else {
            for (const auto &argName : CurrentCode().argNames) {
              if (argName == name) {
                isClassAttr = false;
                break;
              }
            }
          }
        }
      }
    }
    if (!isClassAttr && !phantomModuleRef) {
      // If this name resolves to a known intrinsic (e.g. int/str/bool) at the
      // front of the MODULE symbol pool, emit LoadIntrin so the VM pushes the
      // intrinsic type descriptor. Intrinsics only occupy the front of symbol
      // pool 0, so this only applies when the current scope IS the module
      // scope. In function scopes FindSymbolIndex searches the function's own
      // pool, whose low indices hold params/locals (a param at index 0 must
      // not be mistaken for the bool intrinsic).
      //
      // EXCEPTION: when the user has assigned or imported this name in module
      // scope (e.g. 'sum = sum + n' shadowing the builtin sum(), or 'import
      // x/input' binding the name 'input'), use LoadLocal so the user's bound
      // value is loaded instead of the intrinsic slot.
      if (CurrentCode().type == CodeModule && localIndex >= 0 && localIndex < intrinsicSize_ &&
          moduleScopeShadowedIntrinsics_.find(localIndex) == moduleScopeShadowedIntrinsics_.end()) {
        if (name == "recover" && finallyBodyDepth_ == 0) {
          // recover() consumes (or misses) an in-flight panic -
          // outside a finally block the call is a silent programming error,
          // rejected here instead of returning a misleading void at runtime.
          frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, 1,
                                       "recover() is only allowed inside a finally block");
        }
        InstCall load = {.inst = Inst_LoadIntrin,
                         .offset = localIndex,
                         .lineno = lineno,
                         .colStart = expr->columnStart,
                         .colLen = nameColLen};
        LOG_D << "name: " << name << ", intrinsic via local index: " << load.offset;
        AddInstruction(load);
        return true;
      }
      // A bare-declared name no path has assigned yet cannot be read: the
      // declaration itself assigns nothing, so this read may see an
      // unassigned binding.
      if (NameMaybeUnassignedIn(CurrentCodeIndex(), name)) {
        RejectMaybeUnassignedRead(name, expr->lineStart, expr->columnStart, nameColLen);
      }
      // Use Inst_LoadLocal for normal local variables (fast direct vars access).
      // Forward-referenced variables added by CompileName's fallback also hit
      // this path on subsequent uses -- Inst_LoadLocal falls through to
      // FindLoadedName when vars[offset] == SlotInvalid.
      InstCall load = {.inst = UseDictAccess() ? Inst_LoadName : Inst_LoadLocal,
                       .offset = localIndex,
                       .lineno = lineno,
                       .colStart = expr->columnStart,
                       .colLen = nameColLen};
      LOG_D << "name: " << name << ", local index: " << load.offset << (UseDictAccess() ? " (dict)" : "");
      AddInstruction(load);
      return true;
    }
    // Fall through to class member check below for class attributes
  }

  // A named NESTED function's own name inside its own body denotes the
  // running closure (the named-function-expression rule); an anonymous
  // literal assigned to a simple local takes the holder as its code name, so
  // the holder form follows the same rule. A plain scope-chain read would
  // capture the enclosing binding that holds this closure, and the closure
  // holding itself through its upvalue is a reference cycle nothing can
  // break. The read needs the running frame's closure identity
  // (retainedCallable), which every entry path that can run a nested
  // function's code anchors. Local/parameter shadows and method bodies
  // resolve earlier (a method's own name goes through the class member path
  // below); plain self-calls never reach here (the direct-call fast path
  // already targets the running code without a load).
  //
  // A module-scope function's own name is its module binding instead: it
  // reads through the global tier like any other module-level name, which
  // every call path serves (a direct call to a module-scope function pushes
  // the callee frame without any closure identity to anchor).
  if (CurrentCode().type == CodeFunction && CurrentCode().parentClassCodeIndex == 0 && CurrentCode().isNestedFunction &&
      name == CurrentCode().name) {
    InstCall load = {
      .inst = Inst_LoadSelf, .offset = 0, .lineno = lineno, .colStart = expr->columnStart, .colLen = nameColLen};
    LOG_D << "name: " << name << ", self reference (running closure)";
    AddInstruction(load);
    return true;
  }

  // Check if name is a class member (implicit this.xxx) via O(1) set lookup.
  // Priority: local vars (above) > class members > scope chain > globals.
  if (CurrentCode().type == CodeFunction) {
    size_t classIdx = CurrentCode().parentClassCodeIndex;
    if (classIdx > 0 && classIdx < codes_.size() && codes_[classIdx].type == CodeClass &&
        (codes_[classIdx].classMethodNames.count(name) || codes_[classIdx].classAttrNames.count(name))) {
      ssize_t thisIndex = FindSymbolIndex("this");
      if (thisIndex != -1) {
        // Accessor-body same-name bypass: the property's own getter/setter
        // reads its backing slot directly (no dispatch re-entry).
        if (CompileAccessorSelfAccess(classIdx, name, false, lineno, expr->columnStart, nameColLen)) {
          return true;
        }
        InstCall loadThis = {.inst = Inst_LoadLocal,
                             .offset = thisIndex,
                             .lineno = lineno,
                             .colStart = expr->columnStart,
                             .colLen = nameColLen};
        AddInstruction(loadThis);
        ssize_t attrIndex = AddSymbol(name);
        // Record flat attr index (classIdx already resolved above). Accessor
        // names stay off the flat map outside their own body: the direct
        // form would bypass the accessor dispatch entirely.
        if (FlatAttrRegistrationAllowed(classIdx, name)) {
          auto _flatIter = codes_[classIdx].attrNameToFlatIndex.find(name);
          if (_flatIter != codes_[classIdx].attrNameToFlatIndex.end()) {
            codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                    _flatIter->second);
          }
        }
        MarkClassAttrRef(name);
        InstCall loadAttr = {.inst = Inst_LoadAttr,
                             .offset = attrIndex,
                             .lineno = lineno,
                             .colStart = expr->columnStart,
                             .colLen = nameColLen};
        AddInstruction(loadAttr);
        LOG_D << "name: " << name << ", class member via this." << name;
        return true;
      }
    }
  }

  // Try scope chain (parent scopes for closure/class nesting)
  size_t foundCodeIndex;
  int depth;
  auto scopeIndex = FindSymbolInScopeChain(name, foundCodeIndex, depth);

  // A module-level binding that a still-open block owns (a per-iteration
  // loop element, a block-owned name) is captured like a function-local: the
  // binding is scoped to the block or to the iteration, and a global load
  // would read the namespace copy instead of the current iteration's value.
  const bool captureModuleLocal = scopeIndex != -1 && depth == 0 && foundCodeIndex == 0 &&
                                  CurrentCode().type == CodeFunction && IsLiveBlockBinding(0, scopeIndex);
  if ((scopeIndex != -1 && depth > 0) || captureModuleLocal) {
    // A read captured from the defining scope is a read of that scope's
    // binding: a bare-declared name there may still be unassigned.
    if (NameMaybeUnassignedIn(foundCodeIndex, name)) {
      RejectMaybeUnassignedRead(name, expr->lineStart, expr->columnStart, nameColLen);
    }
    // Class attributes live on the object instance (flatAttrs), not in a call
    // frame slot. A nested function cannot capture them as upvalues from the
    // temporary class init frame; instead it must capture 'this' and load the
    // attribute through the object instance.
    if (codes_[foundCodeIndex].type == CodeClass) {
      size_t thisCodeIndex;
      int thisDepth;
      auto thisScopeIndex = FindSymbolInScopeChain("this", thisCodeIndex, thisDepth);
      if (thisScopeIndex != -1) {
        ssize_t thisUpvalIndex = UpvalueIndexForName("this");
        PropagateFreeVar("this", thisDepth, thisScopeIndex, thisCodeIndex, false);

        InstCall loadThis = {.inst = Inst_LoadUpvalue,
                             .offset = thisUpvalIndex,
                             .lineno = lineno,
                             .colStart = expr->columnStart,
                             .colLen = nameColLen};
        AddInstruction(loadThis);

        ssize_t attrIndex = AddSymbol(name);
        if (FlatAttrRegistrationAllowed(foundCodeIndex, name)) {
          auto _flatIter = codes_[foundCodeIndex].attrNameToFlatIndex.find(name);
          if (_flatIter != codes_[foundCodeIndex].attrNameToFlatIndex.end()) {
            codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                    _flatIter->second);
          }
        }
        MarkClassAttrRef(name);
        InstCall loadAttr = {.inst = Inst_LoadAttr,
                             .offset = attrIndex,
                             .lineno = lineno,
                             .colStart = expr->columnStart,
                             .colLen = nameColLen};
        AddInstruction(loadAttr);
        LOG_D << "name: " << name << ", class attr via this." << name << " (upvalue)";
        return true;
      }
    }

    // A parent-function pool entry is only a valid capture target when the
    // name is a real local of that scope (parameter, assignment, for-in,
    // catch, import, nested declaration). Method pools also hold attribute
    // name strings added as LoadAttr/StoreAttr offsets during this.attr
    // compilation; capturing one of those reads a frame slot nothing ever
    // wrote (observed as LoadUpvalue <invalid> / "expected object slot for
    // LoadAttr"). Bare attribute names resolve through the captured 'this'
    // instead, matching the bare-name read in the method body itself.
    bool foundIsRealLocal = codes_[foundCodeIndex].localDeclNames.count(name) > 0;
    if (!foundIsRealLocal) {
      size_t thisCodeIndex = 0;
      int thisDepth = 0;
      auto thisScopeIndex = FindSymbolInScopeChain("this", thisCodeIndex, thisDepth);
      size_t classIdx = codes_[foundCodeIndex].parentClassCodeIndex;
      bool nameIsClassAttr = classIdx > 0 && classIdx < codes_.size() && codes_[classIdx].type == CodeClass &&
                             codes_[classIdx].classAttrNames.count(name) > 0;
      if (thisScopeIndex != -1 && thisDepth > 0 && nameIsClassAttr) {
        ssize_t thisUpvalIndex = UpvalueIndexForName("this");
        PropagateFreeVar("this", thisDepth, thisScopeIndex, thisCodeIndex, false);

        InstCall loadThis = {.inst = Inst_LoadUpvalue,
                             .offset = thisUpvalIndex,
                             .lineno = lineno,
                             .colStart = expr->columnStart,
                             .colLen = nameColLen};
        AddInstruction(loadThis);

        ssize_t attrIndex = AddSymbol(name);
        if (FlatAttrRegistrationAllowed(classIdx, name)) {
          auto _flatIter = codes_[classIdx].attrNameToFlatIndex.find(name);
          if (_flatIter != codes_[classIdx].attrNameToFlatIndex.end()) {
            codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                    _flatIter->second);
          }
        }
        InstCall loadAttr = {.inst = Inst_LoadAttr,
                             .offset = attrIndex,
                             .lineno = lineno,
                             .colStart = expr->columnStart,
                             .colLen = nameColLen};
        AddInstruction(loadAttr);
        LOG_D << "name: " << name << ", class attr via captured this." << name << " (upvalue)";
        return true;
      }
      // Not a real local and not resolvable as this.attr: the entry was an
      // attribute string of some other object (obj.attr compiled in an outer
      // scope). Fall through to the module-level lookup below -- capturing
      // the placeholder slot would read an unwritten frame variable.
    } else {
      // Found in parent function scope - use Inst_LoadUpvalue
      ssize_t upvalIndex = UpvalueIndexForName(name);
      PropagateFreeVar(name, depth, scopeIndex, foundCodeIndex, captureModuleLocal);
      MarkOuterNameRead(name);

      InstCall load = {.inst = Inst_LoadUpvalue,
                       .offset = upvalIndex,
                       .lineno = lineno,
                       .colStart = expr->columnStart,
                       .colLen = nameColLen};
      LOG_D << "name: " << name << ", scope chain depth: " << depth << ", upval index: " << load.offset;
      AddInstruction(load);
      return true;
    }
  }

  // Forward-local capture: a name an enclosing function assigns
  // later in its body is a parent local regardless of statement order --
  // reads auto-resolve to the parent scope, and the parent local shadows the
  // module binding (the same LEGB rule the chain-hit capture above applies
  // to assignments seen before the closure). The capture aliases the
  // parent's frame slot as an open upvalue: the slot exists by MakeClosure
  // time (frame vars are pre-sized) and is filled when the assignment runs.
  if (CurrentCode().type == CodeFunction) {
    int fwdDepth = FindForwardLocalDepth(name);
    if (fwdDepth > 0) {
      // A forward-captured read still reaches the defining scope's binding:
      // if that binding is a bare declaration no path has assigned yet, the
      // read is rejected. The defining scope's code sits on the compile-time
      // chain at the same mapping FindForwardLocalDepth consumes as depth.
      {
        std::vector<size_t> scopeChain;
        std::stack<size_t> tempStack = codeStack_;
        while (!tempStack.empty()) {
          scopeChain.push_back(tempStack.top());
          tempStack.pop();
        }
        const size_t chainPos = scopeChain.size() - 1 - static_cast<size_t>(fwdDepth);
        if (chainPos < scopeChain.size() && NameMaybeUnassignedIn(scopeChain[chainPos], name)) {
          RejectMaybeUnassignedRead(name, expr->lineStart, expr->columnStart, nameColLen);
        }
      }
      ssize_t upvalIndex = UpvalueIndexForName(name);
      PropagateFreeVar(name, fwdDepth, -1, 0, false);
      MarkOuterNameRead(name);
      InstCall load = {.inst = Inst_LoadUpvalue,
                       .offset = upvalIndex,
                       .lineno = lineno,
                       .colStart = expr->columnStart,
                       .colLen = nameColLen};
      LOG_D << "name: " << name << ", forward-local capture depth: " << fwdDepth << ", upval index: " << load.offset;
      AddInstruction(load);
      return true;
    }
  }

  // Then try global symbol pool (module level). A pool entry whose
  // block-scoped binding ended stays in the pool (earlier instructions
  // carry its index) but the name is not visible here anymore: guide
  // instead of silently loading the slot of the ended binding. Intrinsics
  // recover -- block-scoped shadowing ends with the block, so the builtin
  // becomes reachable again.
  auto globalIndex = FindGlobalSymbolIndex(name);
  if (globalIndex != -1 && NameExpired(0, name)) {
    if (globalIndex >= static_cast<ssize_t>(intrinsicSize_)) {
      frontend::RaiseFrontendFatal(parser_->filename(), expr->lineStart, expr->columnStart, nameColLen,
                                   "'" + name +
                                     "' is not visible here: it was created inside a block and died at "
                                     "block exit (block scoping)");
    }
    globalIndex = -1;
  }
  if (globalIndex != -1) {
    // If this name is a known intrinsic, emit LoadIntrin so bare references
    // like isinstance(42, int) push the intrinsic type descriptor instead of
    // loading an uninitialized global variable.
    //
    // EXCEPTION: when the user has assigned or imported this name in module
    // scope (e.g. 'sum = sum + n' shadowing the builtin sum(), or 'import
    // x/input' binding the name 'input'), use LoadGlobal so the user's bound
    // value is loaded instead of the intrinsic slot.
    if (globalIndex >= 0 && globalIndex < intrinsicSize_ &&
        moduleScopeShadowedIntrinsics_.find(globalIndex) == moduleScopeShadowedIntrinsics_.end()) {
      if (name == "recover" && finallyBodyDepth_ == 0) {
        // recover() consumes (or misses) an in-flight panic -
        // outside a finally block the call is a silent programming error,
        // rejected here instead of returning a misleading void at runtime.
        frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, 1,
                                     "recover() is only allowed inside a finally block");
      }
      InstCall load = {.inst = Inst_LoadIntrin,
                       .offset = globalIndex,
                       .lineno = lineno,
                       .colStart = expr->columnStart,
                       .colLen = nameColLen};
      LOG_D << "name: " << name << ", intrinsic index: " << load.offset;
      AddInstruction(load);
      return true;
    }
    // When UseDictAccess is true (eval/exec), use Inst_LoadName so that
    // the runtime lookup goes through FindLoadedName -- necessary for
    // custom namespace dict support.  The name is present in the eval
    // frame's symbol pool (via ImportSymbols) at the same index, so
    // Inst_LoadName resolves the name string correctly.
    // A LoadGlobal read still reaches the module-level binding: a
    // bare-declared name whose flag is still up is a compile error here
    // too (the read may run from a nested function before any assignment).
    if (NameMaybeUnassignedIn(0, name)) {
      RejectMaybeUnassignedRead(name, expr->lineStart, expr->columnStart, nameColLen);
    }
    Inst loadInst = UseDictAccess() ? Inst_LoadName : Inst_LoadGlobal;
    InstCall load = {
      .inst = loadInst, .offset = globalIndex, .lineno = lineno, .colStart = expr->columnStart, .colLen = nameColLen};
    LOG_D << "name: " << name << ", global index: " << load.offset;
    AddInstruction(load);
    MarkOuterNameRead(name);
    return true;
  }

  // Block-scoped name whose binding ended at block exit. A deferred
  // load would resolve the (still allocated) frame slot through the runtime
  // global scan, silently leaking the block-local value; reject with a
  // guiding error instead (intrinsic names recover, same as the global
  // tier above).
  {
    auto expiredGlobalIdx = FindGlobalSymbolIndex(name);
    const bool expiredIsIntrinsic = expiredGlobalIdx != -1 && expiredGlobalIdx < static_cast<ssize_t>(intrinsicSize_);
    if (NameExpired(CurrentCodeIndex(), name) && !expiredIsIntrinsic) {
      frontend::RaiseFrontendFatal(parser_->filename(), expr->lineStart, expr->columnStart, nameColLen,
                                   "'" + name +
                                     "' is not visible here: it was created inside a block and died at "
                                     "block exit (block scoping)");
    }
  }

  // Not found anywhere - add to symbol pool for deferred resolution.
  // For eval/exec, add to global pool (names sync to GlobalVars).
  // For normal code, add to local scope (resolved via LoadName at runtime).
  ssize_t nameIndex;
  Inst loadInst;
  if (UseDictAccess()) {
    nameIndex = AddGlobalSymbol(name);
    loadInst = Inst_LoadName;
  } else {
    nameIndex = AddSymbol(name);
    loadInst = Inst_LoadName;
  }
  InstCall load = {.inst = loadInst,
                   .offset = static_cast<ssize_t>(nameIndex),
                   .lineno = lineno,
                   .colStart = expr->columnStart,
                   .colLen = nameColLen};
  LOG_D << "name: " << name << ", dynamic index: " << load.offset;
  AddInstruction(load);
  return true;
}

bool Compiler::CompileLiteral(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Literal) {
    return false;
  }
  auto kind = expr->expr.Literal.kind;
  const auto &value = *expr->expr.Literal.value;
  LOG_D << "value: " << value;
  const auto lineno = expr->lineStart;
  int litColLen = expr->columnEnd - expr->columnStart;
  if (litColLen < 1) {
    litColLen = 1;
  }
  const auto index = FindConstantIndex(value, kind);
  InstCall load = {.inst = Inst_LoadConst,
                   .offset = index != -1 ? index : static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                   .lineno = lineno,
                   .colStart = expr->columnStart,
                   .colLen = litColLen};
  if (index == -1) {  // Not used before.
    Constant cons = {.type = static_cast<ConstType>(kind)};

    // Pre-convert at compile time - store native values directly
    switch (kind) {
      case LiteralId_int:
        cons.value.int_ = ParseIntLiteralOrDie(value, parser_->filename(), lineno, expr->columnStart, litColLen);
        break;
      case LiteralId_float:
        cons.value.float_ = ParseFloatLiteralOrDie(value, parser_->filename(), lineno, expr->columnStart, litColLen);
        break;
      case LiteralId_bool:
        cons.value.bool_ = (value == "true");
        break;
      case LiteralId_str:
      case LiteralId_fstr:
        // Strings interned for stable storage; strLen keeps embedded NULs
        // (\xNN escapes) intact through the constant pool
        cons.value.str = InternString(value);
        cons.strLen = value.size();
        break;
      case LiteralId_bytes:
        cons.value.str = InternString(value);
        cons.strLen = value.size();
        break;
      default:
        // list, set, dict, tensor - not literal constants, handled by intrinsics
        cons.value.str = InternString(value);
        break;
    }
    constantPool(CurrentCodeIndex()).emplace_back(cons);
  }
  AddInstruction(load);
  return true;
}

// Return -1 if not found.

}  // namespace compiler
}  // namespace lang
