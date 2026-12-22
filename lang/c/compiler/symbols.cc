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

// Symbol resolution: private-access checks, scope-chain lookups,
// closure free-variable propagation and constant-pool interning,
// extracted verbatim from compiler.cc.

#include "compiler/compiler.h"
#include "cache/bytecode_cache.h"  // BytecodeCache implementation
#include "compiler/cache/module_path.h"
#include "compiler/pass/bytecode_passes.h"

#include "common/common.h"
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

bool Compiler::IsPrivateAccess(const std::string &entityName, const std::string &memberName, std::string &errorMsg) {
  if (memberName.empty() || memberName[0] != '_') {
    return false;
  }

  // Check module-level private: entityName is an imported module namespace
  auto nsModuleIter = importedNamespaceToModule_.find(entityName);
  if (nsModuleIter != importedNamespaceToModule_.end()) {
    const auto &targetModuleName = nsModuleIter->second;
    // Allowed if we're inside the same module (currentModuleName_ matches)
    if (targetModuleName != currentModuleName_) {
      errorMsg = "cannot access private member '" + memberName + "' of module '" + entityName + "'";
      return true;
    }
    return false;
  }

  // Check if entityName refers to the current module itself (self-reference)
  if (!currentModuleName_.empty() && entityName == currentModuleName_) {
    // Accessing own module's private member via namespace name - allowed
    return false;
  }

  // Class/object-level private: entityName is NOT this/self
  if (entityName != "this" && entityName != "self") {
    if (ReceiverAllowsPrivateAccess(entityName)) {
      return false;
    }
    errorMsg = "cannot access private member '" + memberName + "'";
    return true;
  }

  // this._attr inside a method - allowed
  return false;
}

bool Compiler::ClassNameChainContains(const std::string &className, const std::string &target, int depth) {
  if (className == target) {
    return true;
  }
  if (depth >= 16) {
    return true;  // A malformed chain is the runtime's concern, not a compile error.
  }
  for (const auto &code : codes_) {
    if (code.type != CodeClass || code.name != className) {
      continue;
    }
    for (const auto &baseName : code.baseClassNames) {
      if (ClassNameChainContains(baseName, target, depth + 1)) {
        return true;
      }
    }
    return false;
  }
  return true;  // Not defined in this compilation unit: the relation is unknown here.
}

bool Compiler::ReceiverAllowsPrivateAccess(const std::string &entityName) {
  const Code &cur = CurrentCode();
  if (cur.parentClassCodeIndex == 0 || cur.parentClassCodeIndex >= codes_.size()) {
    return false;  // Outside a class method nothing but this/self reaches a private member.
  }
  for (size_t i = 0; i < cur.argNames.size() && i < cur.argClassTypes.size(); ++i) {
    if (cur.argNames[i] != entityName) {
      continue;
    }
    if (cur.argClassTypes[i].empty()) {
      return true;  // No class annotation: no static class to check against.
    }
    return ClassNameChainContains(cur.argClassTypes[i], codes_[cur.parentClassCodeIndex].name, 0);
  }
  return true;  // Not an annotated parameter (a local, a call result, ...).
}

ssize_t Compiler::FindSymbolIndex(const std::string &name) {
  auto &indexMap = symbolIndexMap(CurrentCodeIndex());
  auto iter = indexMap.find(name);
  if (iter == indexMap.end()) {
    return -1;
  }
  return iter->second;
}

ssize_t Compiler::FindRealLocalIndex(const std::string &name) {
  ssize_t index = FindSymbolIndex(name);
  if (index != -1 && CurrentCode().localDeclNames.count(name) == 0) {
    return -1;
  }
  return index;
}

ssize_t Compiler::FindGlobalSymbolIndex(const std::string &name) {
  // Authoritative source is the name map (name -> pool index). A pool-vector
  // scan would return the FIRST same-name entry, which is stale once a
  // force-new binding (for-in element shadowing) re-registers the name.
  auto &indexMap = symbolIndexMap(0);
  auto iter = indexMap.find(name);
  if (iter == indexMap.end()) {
    return -1;
  }
  const ssize_t index = iter->second;
  if (index < 0 || static_cast<size_t>(index) >= symbolPool(0).size()) {
    LOG_E << "Not found symbol, index out of range " << index << ", name: " << name;
    throw frontend::FrontendFatal("not found symbol, index out of range");
  }
  return index;
}

ssize_t Compiler::FindSymbolInScopeChain(const std::string &name, size_t &foundCodeIndex, int &depth) {
  // Traverse codeStack_ from current to root
  std::vector<size_t> scopeChain;
  std::stack<size_t> tempStack = codeStack_;

  while (!tempStack.empty()) {
    scopeChain.push_back(tempStack.top());
    tempStack.pop();
  }
  // scopeChain[0] = innermost (current), scopeChain.back() = outermost (root)

  LOG_D << "FindSymbolInScopeChain: searching '" << name << "' in " << scopeChain.size() << " scopes";

  // Search from innermost parent outward (parent functions first, module last).
  // Skip scopeChain[0] (current scope) -- the caller already checked it via
  // FindSymbolIndex.  depth=1 for first parent, 2 for grandparent, etc.
  // Module scope is checked last: depth=0 (callers skip upvalue for depth==0 and
  // fall through to LoadGlobal instead).  This ensures parent-function variables
  // shadow module-level globals (Python LEGB rule).
  depth = 0;
  // scopeChain.back() = outermost = module -- exclude from parent-function loop
  for (size_t i = 1; i + 1 < scopeChain.size(); ++i) {
    size_t codeIndex = scopeChain[i];
    auto &indexMap = symbolIndexMap(codeIndex);
    auto iter = indexMap.find(name);

    depth = static_cast<int>(scopeChain.size() - 1 - i);

    LOG_D << "  scope[" << depth << "] (code " << codeIndex << ", type " << codes_[codeIndex].type << ", name '"
          << codes_[codeIndex].name << "'): symbols=" << symbolPool(codeIndex).size();

    if (iter != indexMap.end()) {
      foundCodeIndex = codeIndex;
      ssize_t index = iter->second;
      LOG_D << "  found '" << name << "' at index " << index << " in scope depth " << depth;
      return index;
    }
  }

  // Not found in any parent function -- check module scope as last resort
  if (!scopeChain.empty()) {
    size_t codeIndex = scopeChain.back();  // outermost = module
    auto &indexMap = symbolIndexMap(codeIndex);
    auto iter = indexMap.find(name);
    if (iter != indexMap.end()) {
      foundCodeIndex = codeIndex;
      ssize_t index = iter->second;
      depth = 0;
      LOG_D << "  found '" << name << "' at index " << index << " in module scope (depth 0)";
      return index;
    }
  }

  LOG_D << "  '" << name << "' not found in scope chain";
  return -1;  // Not found
}

// Find the nearest enclosing scope that has the given symbol.
// Searches from innermost (parent function) to outermost (module).
// This is used by 'extern' declarations to find the closest scope where a variable exists.
// Returns the symbol index in the found scope, or -1 if not found.
// Sets foundCodeIndex to the code index and depth relative to current scope.
// depth=0 means module scope, depth>0 means parent function/class scope.
ssize_t Compiler::FindNearestEnclosingSymbol(const std::string &name, size_t &foundCodeIndex, int &depth) {
  std::vector<size_t> scopeChain;
  std::stack<size_t> tempStack = codeStack_;

  while (!tempStack.empty()) {
    scopeChain.push_back(tempStack.top());
    tempStack.pop();
  }

  LOG_D << "FindNearestEnclosingSymbol: searching '" << name << "' from parent scopes";

  // scopeChain[0] = current, scopeChain[1] = parent, ..., scopeChain.back() = module
  // Search from parent (index 1) to module (back), return first match (nearest enclosing).
  // depth convention: 0 = module, 1 = immediate parent function, 2 = grandparent, etc.
  for (size_t si = 1; si < scopeChain.size(); ++si) {
    size_t codeIndex = scopeChain[si];
    auto &indexMap = symbolIndexMap(codeIndex);
    auto iter = indexMap.find(name);

    LOG_D << "  scope at code " << codeIndex << " (type " << codes_[codeIndex].type << ", name '"
          << codes_[codeIndex].name << "'): symbols=" << symbolPool(codeIndex).size();

    if (iter != indexMap.end()) {
      foundCodeIndex = codeIndex;
      if (si == scopeChain.size() - 1) {
        depth = 0;  // module scope
      } else {
        // Depth must match FindSymbolInScopeChain's unit: the index of the
        // defining scope in outerScopeSymbolVec_ ([0]=module, growing
        // inward). PropagateFreeVar consumes it as a vec index; a raw chain
        // position here made it mark the DEFINING scope itself as a free
        // variable whenever nesting reached 4+ scopes.
        depth = static_cast<int>(scopeChain.size() - 1 - si);
      }
      ssize_t index = iter->second;
      LOG_D << "  found '" << name << "' at index " << index << " at depth " << depth;
      return index;
    }
  }

  LOG_D << "  '" << name << "' not found in any enclosing scope";
  foundCodeIndex = static_cast<size_t>(-1);
  depth = -1;
  return -1;
}

// Propagate a captured name to all intermediate enclosing scopes, recording
// where each scope's capture comes from.
// foundDepth: the defining scope's outerScopeSymbolVec_ index.
//   depth 0 = module scope. Module globals load through the namespace at
//   runtime and are not captured -- unless captureModuleLocal is set: a
//   block-scoped module binding (per-iteration loop element, block-owned
//   name) is captured as a module frame slot instead.
//   depth 1 = first enclosing function/class scope.
// symIndex: the name's slot in the defining scope's pool (-1 = unknown: a
//   forward-local capture; every scope keeps the runtime lookup source).
// definingCodeIndex: the defining scope's code index (the capture log target).
void Compiler::PropagateFreeVar(const std::string &name, int foundDepth, ssize_t symIndex, size_t definingCodeIndex,
                                bool captureModuleLocal) {
  if (foundDepth < 0) {
    return;
  }
  if (foundDepth == 0 && !captureModuleLocal) {
    return;  // Module-level variable, accessed via LoadGlobal -- no closure propagation needed
  }
  // scopeChain[0] is the capturing code (the innermost scope compiling now);
  // the same mapping the forward branch documents: the scope at foundDepth
  // sits at scopeChain[scopeChain.size() - 1 - foundDepth] (depth 0 is the
  // module code).
  std::vector<size_t> scopeChain;
  std::stack<size_t> tempStack = codeStack_;
  while (!tempStack.empty()) {
    scopeChain.push_back(tempStack.top());
    tempStack.pop();
  }
  // The own-name relay. The scope right inside the defining one can be the
  // function the name denotes: a closure defined inside that function reads
  // its enclosing function's own name. That function's closure takes no
  // binding for the name (binding it would make the closure hold itself
  // through the upvalue); the scope inside it binds the running closure of
  // the frame that creates it instead.
  bool ownNameRelay = false;
  if (symIndex >= 0 && scopeChain.size() >= 2) {
    const size_t namedPos = scopeChain.size() - 2 - static_cast<size_t>(foundDepth);
    if (namedPos < scopeChain.size()) {
      const Code &named = codes_[scopeChain[namedPos]];
      ownNameRelay =
        named.type == CodeFunction && named.parentClassCodeIndex == 0 && named.isNestedFunction && named.name == name;
    }
  }
  for (size_t d = static_cast<size_t>(foundDepth) + 1; d < outerScopeSymbolVec_.size(); ++d) {
    if (ownNameRelay && d == static_cast<size_t>(foundDepth) + 1) {
      continue;
    }
    auto &scope = outerScopeSymbolVec_[d];
    auto &indexMap = outerScopeSymbolIndex_[d];
    auto &sources = outerScopeSourceVec_[d];
    if (indexMap.count(name) == 0) {
      ssize_t index = static_cast<ssize_t>(scope.size());
      scope.emplace_back(name);
      indexMap[name] = index;
    }
    const ssize_t index = indexMap[name];
    if (static_cast<size_t>(index) >= sources.size()) {
      sources.resize(static_cast<size_t>(index) + 1);
    }
    if (symIndex < 0) {
      // Forward-local capture: the defining scope creates the binding later,
      // so no slot is known yet. The closure binds by name at creation time.
      sources[static_cast<size_t>(index)] = CaptureSource{};
      // Record the capture by NAME for the defining scope's code: the slot
      // is unknown here, so the slot-based capture log cannot see this
      // capture. Loop-exit keeps and back-edge closes consult the name set
      // so a forward-captured binding stays live per iteration exactly like
      // a slot-logged one.
      // scopeChain[0] is the current (innermost) code; the scope at
      // foundDepth sits at scopeChain[scopeChain.size() - 1 - foundDepth]
      // (the same mapping FindForwardLocalDepth consumes as depth; depth 0
      // is the module code).
      const size_t chainPos = scopeChain.size() - 1 - static_cast<size_t>(foundDepth);
      if (chainPos < scopeChain.size()) {
        captureNamesByCode_[scopeChain[chainPos]].insert(name);
      }
      // The direct descendant scope (foundDepth + 1) holds the RuntimeLookup
      // record the runtime name search would consume. Register it with the
      // defining code: when the later assignment compiles and creates the
      // binding, its registration rewrites this record to a slot-based
      // capture instead of leaving an ambiguous by-name search alive (a
      // re-bound block-scoped name has several same-name pool entries and
      // the search picks an earlier block's dead slot).
      const size_t descendantPos = scopeChain.size() - 2 - static_cast<size_t>(foundDepth);
      const size_t descendantScope = static_cast<size_t>(foundDepth) + 1;
      if (chainPos < scopeChain.size() && descendantPos < scopeChain.size() &&
          descendantScope < outerScopeSymbolIndex_.size()) {
        auto &descendantIndexMap = outerScopeSymbolIndex_[descendantScope];
        auto descIter = descendantIndexMap.find(name);
        if (descIter != descendantIndexMap.end()) {
          // Keyed by the DEFINING code (the code whose later assignment
          // creates the binding); the value points at the descendant
          // closure's record to rewrite.
          pendingForwardCapturesByCode_[scopeChain[chainPos]].push_back(
            {name, scopeChain[descendantPos], static_cast<size_t>(descIter->second)});
        }
      }
      continue;
    }
    CaptureSource src;
    if (ownNameRelay && d == static_cast<size_t>(foundDepth) + 2) {
      // First scope inside the named function: bind the running closure.
      src.kind = CaptureSourceKind::EnclosingSelf;
      src.index = 0;
    } else if (d == static_cast<size_t>(foundDepth) + 1) {
      // The defining scope holds the local slot: this scope's closure binds
      // an open upvalue on that frame slot.
      src.kind = CaptureSourceKind::EnclosingLocal;
      src.index = static_cast<uint32_t>(symIndex);
      captureLogByCode_[definingCodeIndex].push_back(symIndex);
    } else {
      // Deeper scopes share the upvalue of the adjacent inner scope.
      const auto &innerMap = outerScopeSymbolIndex_[d - 1];
      auto innerIter = innerMap.find(name);
      src.kind = CaptureSourceKind::EnclosingUpvalue;
      src.index = innerIter != innerMap.end() ? static_cast<uint32_t>(innerIter->second) : 0;
    }
    sources[static_cast<size_t>(index)] = src;
  }
  if (symIndex >= 0 && !scopeChain.empty()) {
    // Capture-time resolution: record which code's scope held the binding
    // when this capture compiled. The capture-cycle check resolves captured
    // names through these records; a later same-name definition (a shadow
    // compiled after the capturing body) must not redefine the edge.
    captureDefiners_[scopeChain[0]].emplace_back(name, definingCodeIndex);
  }
}

void Compiler::ScanForwardLocalNamesBody(StmtConstPtr *body, size_t len, std::unordered_set<std::string> &locals,
                                         std::unordered_set<std::string> &externs) {
  for (size_t i = 0; i < len; ++i) {
    ScanForwardLocalNamesStmt(body[i], locals, externs);
  }
}

void Compiler::ScanForwardLocalNamesStmt(StmtConstPtr stmt, std::unordered_set<std::string> &locals,
                                         std::unordered_set<std::string> &externs) {
  if (stmt == nullptr) {
    return;
  }
  auto AddTarget = [](std::unordered_set<std::string> &out, ExprConstPtr nameExpr) {
    if (nameExpr != nullptr && nameExpr->type == ExprType_Name && nameExpr->expr.Name.identifier != nullptr) {
      out.insert(*nameExpr->expr.Name.identifier);
    }
  };
  switch (stmt->type) {
    case StmtType_Assign:
      AddTarget(locals, stmt->stmt.Assign.target);
      break;
    case StmtType_AugAssign:
      AddTarget(locals, stmt->stmt.AugAssign.target);
      break;
    case StmtType_MultiAssign:
      for (size_t i = 0; i < stmt->stmt.MultiAssign.targetsLen; ++i) {
        AddTarget(locals, stmt->stmt.MultiAssign.targets[i]);
      }
      break;
    case StmtType_TypeDecl:
      AddTarget(locals, stmt->stmt.TypeDecl.name);
      break;
    case StmtType_Extern:
      for (size_t i = 0; i < stmt->stmt.Extern.len; ++i) {
        AddTarget(externs, stmt->stmt.Extern.names[i]);
      }
      break;
    case StmtType_If:
      ScanForwardLocalNamesBody(stmt->stmt.If.ifBody, stmt->stmt.If.ifLen, locals, externs);
      ScanForwardLocalNamesBody(stmt->stmt.If.elseBody, stmt->stmt.If.elseLen, locals, externs);
      break;
    case StmtType_While:
      ScanForwardLocalNamesBody(stmt->stmt.While.body, stmt->stmt.While.len, locals, externs);
      break;
    case StmtType_For:
      // The element binding is loop-scoped (its pool entry is erased after
      // the loop) -- not a forward local of the enclosing scope.
      ScanForwardLocalNamesBody(stmt->stmt.For.body, stmt->stmt.For.len, locals, externs);
      break;
    case StmtType_Try: {
      ScanForwardLocalNamesBody(stmt->stmt.Try.tryBody, stmt->stmt.Try.tryLen, locals, externs);
      for (size_t c = 0; c < stmt->stmt.Try.catchCount; ++c) {
        // Catch variables are handler-scoped; only the handler body walks.
        ScanForwardLocalNamesBody(stmt->stmt.Try.catchBodies[c], stmt->stmt.Try.catchBodyLens[c], locals, externs);
      }
      ScanForwardLocalNamesBody(stmt->stmt.Try.finallyBody, stmt->stmt.Try.finallyLen, locals, externs);
      break;
    }
    case StmtType_Block:
      ScanForwardLocalNamesBody(stmt->stmt.Block.body, stmt->stmt.Block.len, locals, externs);
      break;
    case StmtType_Function:
      // A named function definition binds its name in this scope exactly like
      // an assignment: the pre-scan collects it so a closure compiled before
      // the definition captures the future binding (per-iteration inside a
      // loop body) instead of falling to a deferred runtime name lookup.
      if (!stmt->stmt.Function.isAnonymous && stmt->stmt.Function.name != nullptr) {
        AddTarget(locals, stmt->stmt.Function.name);
      }
      break;
    default:
      // Function/Class/Graph bodies are their own scopes; the remaining
      // statements bind nothing in this scope.
      break;
  }
}

void Compiler::PushForwardLocalNames(StmtConstPtr *body, size_t len) {
  std::unordered_set<std::string> locals;
  std::unordered_set<std::string> externs;
  ScanForwardLocalNamesBody(body, len, locals, externs);
  // An 'extern x' declaration anywhere in the scope makes every bare store
  // of x write through the outer binding (unless a local was created before
  // the declaration) -- exclude such names to stay conservative.
  for (const auto &n : externs) {
    locals.erase(n);
  }
  // A method-scope assignment whose bare name resolves as a class attribute
  // stores through the implicit this, never into a frame slot --
  // such names are not forward locals (a nested closure keeps resolving them
  // through the captured this). A same-named parameter shadows the attribute
  // and stays a real local, so it is kept.
  const auto &cur = CurrentCode();
  if (cur.type == CodeFunction && cur.parentClassCodeIndex > 0 && cur.parentClassCodeIndex < codes_.size() &&
      codes_[cur.parentClassCodeIndex].type == CodeClass) {
    const auto &attrNames = codes_[cur.parentClassCodeIndex].classAttrNames;
    for (const auto &a : attrNames) {
      bool shadowedByParam = false;
      for (const auto &argName : cur.argNames) {
        if (argName == a) {
          shadowedByParam = true;
          break;
        }
      }
      if (!shadowedByParam) {
        locals.erase(a);
      }
    }
  }
  forwardLocalNamesStack_.emplace_back(std::move(locals));
}

int Compiler::FindForwardLocalDepth(const std::string &name) {
  // Build the scope chain exactly like FindSymbolInScopeChain:
  // [0]=current (innermost), .back()=module (outermost).
  std::vector<size_t> scopeChain;
  std::stack<size_t> tempStack = codeStack_;
  while (!tempStack.empty()) {
    scopeChain.push_back(tempStack.top());
    tempStack.pop();
  }
  // forwardLocalNamesStack_ is parallel to the scope stack (pushed at the
  // same sites as outerScopeSymbolVec_), so scopeChain[i]'s slot is
  // size-1-i -- the same index PropagateFreeVar consumes as depth.
  for (size_t i = 1; i + 1 < scopeChain.size(); ++i) {
    size_t codeIndex = scopeChain[i];
    if (codes_[codeIndex].type != CodeFunction) {
      continue;  // Only function scopes assign locals; class scopes hold attrs.
    }
    size_t stackIdx = scopeChain.size() - 1 - i;
    if (stackIdx >= forwardLocalNamesStack_.size()) {
      continue;
    }
    if (forwardLocalNamesStack_[stackIdx].count(name) > 0) {
      return static_cast<int>(stackIdx);
    }
  }
  return -1;
}

// Return -1 if not found.
ssize_t Compiler::FindConstantIndex(const std::string &str, int kind) {
  auto &currentConstantPool = constantPool(CurrentCodeIndex());
  auto iter =
    std::find_if(currentConstantPool.cbegin(), currentConstantPool.cend(), [&str, kind](const Constant &cons) {
      if (cons.type != kind) {
        return false;
      }
      switch (kind) {
        case ConstType_int: {
          try {
            // Prefix-aware parse: base-0 strtoll stops at the 'b'/'o' radix
            // letter, so 0b/0o literals never matched their pool entry and
            // re-interned on every occurrence (value stayed correct, pool
            // size grew). Strip the prefix and parse with the explicit base,
            // mirroring ParseIntLiteralOrDie's prefix handling.
            int base = 10;
            std::string digits = str;
            if (digits.size() >= 2 && digits[0] == '0') {
              const char radixChar = digits[1];
              if (radixChar == 'x' || radixChar == 'X') {
                base = 16;
                digits = digits.substr(2);
              } else if (radixChar == 'o' || radixChar == 'O') {
                base = 8;
                digits = digits.substr(2);
              } else if (radixChar == 'b' || radixChar == 'B') {
                base = 2;
                digits = digits.substr(2);
              }
            }
            size_t pos;
            ssize_t val = ParseInt64Literal(digits, base, &pos);
            return pos == digits.size() && cons.value.int_ == val;
          } catch (...) {
            return false;
          }
        }
        case ConstType_float: {
          try {
            size_t pos;
            double val = std::stod(str, &pos);
            return pos == str.size() && cons.value.float_ == val;
          } catch (...) {
            return false;
          }
        }
        case ConstType_bool:
          return (str == "true" || str == "false") && cons.value.bool_ == (str == "true");
        case ConstType_void:
          return true;
        case ConstType_str:
        case ConstType_fstr:
          // NUL-safe comparison: strcmp would collapse "a\0b" onto "a"
          // when deduplicating pool entries
          return cons.value.str != nullptr && ConstantString(cons) == str;
        case ConstType_bytes:
          return cons.value.str != nullptr && cons.strLen == str.size() &&
                 memcmp(cons.value.str, str.data(), str.size()) == 0;
        default:
          return cons.value.str != nullptr && strcmp(cons.value.str, str.c_str()) == 0;
      }
    });
  if (iter == currentConstantPool.cend()) {
    return -1;
  }
  ssize_t index = std::distance(currentConstantPool.cbegin(), iter);
  if (index < 0) {
    LOG_E << "Not found constant, index should not be negative " << index << ", str: " << str;
    throw frontend::FrontendFatal("not found constant, index should not be negative");
  }
  return index;
}

bool Compiler::IsCompiling() { return !compilingModules_.empty(); }

bool CompilerIsCompiling() { return Compiler::IsCompiling(); }

// Reject nested function definitions whose closures capture each other in a
// cycle (two siblings referencing each other's names, a deeper chain closing
// back, or a function capturing its own binding through extern): each member
// holds the next through a closed upvalue, so the whole ring can never be
// freed - rc-mode reclamation has no cycle collector. Capture edges come from
// the capture-time records (which code's scope held each captured binding
// when the capture compiled); a name captured before its binding existed
// falls back to the check-time chain resolution. The check builds the edges
// over the just-finished code's subtree plus itself and raises on the first
// back edge with the ring spelled out.
void Compiler::RejectNestedCaptureCycles(size_t selfCodeIndex, int lineno, int colStart) {
  std::vector<size_t> chain;
  std::stack<size_t> temp = codeStack_;
  while (!temp.empty()) {
    chain.push_back(temp.top());
    temp.pop();
  }
  auto resolve = [&](const std::string &name) -> ssize_t {
    for (size_t c : chain) {
      for (const auto &def : codes_[c].nestedFuncDefs) {
        if (def.first == name) {
          return static_cast<ssize_t>(def.second);
        }
      }
    }
    return -1;
  };
  // Subtree nodes: selfCodeIndex plus every function code compiled inside it
  // (their nestedFuncDefs are complete by the time this runs - the body loop
  // finished).
  std::vector<size_t> nodes;
  std::unordered_set<size_t> seen;
  std::function<void(size_t)> collect = [&](size_t c) {
    if (!seen.insert(c).second) {
      return;
    }
    nodes.push_back(c);
    for (const auto &def : codes_[c].nestedFuncDefs) {
      collect(def.second);
    }
  };
  collect(selfCodeIndex);
  std::unordered_set<size_t> inSubtree(nodes.begin(), nodes.end());
  // Edge target of one capture-time record: the defining code's own nested
  // definition of the name (the function the binding held). A record whose
  // binding is not a function definition produces no edge - only closure
  // captures can form an un-freeable ring.
  auto recordTarget = [&](const std::string &name, size_t defCode) -> ssize_t {
    if (defCode >= codes_.size()) {
      return -1;
    }
    for (const auto &def : codes_[defCode].nestedFuncDefs) {
      if (def.first == name) {
        return static_cast<ssize_t>(def.second);
      }
    }
    return -1;
  };
  std::unordered_map<size_t, std::vector<size_t>> edges;
  for (size_t x : nodes) {
    auto defIter = captureDefiners_.find(x);
    std::unordered_set<std::string> recorded;
    if (defIter != captureDefiners_.end()) {
      for (const auto &rec : defIter->second) {
        recorded.insert(rec.first);
        ssize_t y = recordTarget(rec.first, rec.second);
        if (y != -1 && inSubtree.count(static_cast<size_t>(y)) > 0) {
          edges[x].push_back(static_cast<size_t>(y));
        }
      }
    }
    // Names captured before their binding existed have no capture-time
    // record (the binding's slot resolved later or never); resolve them
    // against the check-time chain as before.
    for (const auto &name : codes_[x].freeVarNames) {
      if (recorded.count(name) > 0) {
        continue;
      }
      ssize_t y = resolve(name);
      if (y != -1) {
        edges[x].push_back(static_cast<size_t>(y));
      }
    }
  }
  // Depth-first cycle search with the ring path for the error text. The
  // subtree depth is bounded by the compile nesting limit.
  std::unordered_map<size_t, int> color;  // 1 = in progress, 2 = done
  std::function<bool(size_t, std::vector<std::string> &)> dfs = [&](size_t u, std::vector<std::string> &ring) -> bool {
    color[u] = 1;
    ring.push_back(codes_[u].name);
    for (size_t v : edges[u]) {
      auto cit = color.find(v);
      if (cit != color.end() && cit->second == 1) {
        // Ring: the DFS stack holds the gray path v -> ... -> u; emit it
        // closed. Scanning from the end finds v's current stack position
        // (the deepest occurrence, exact even when names repeat).
        size_t pos = ring.size();
        while (pos > 0 && ring[pos - 1] != codes_[v].name) {
          --pos;
        }
        std::vector<std::string> cycle(ring.begin() + static_cast<ptrdiff_t>(pos - 1), ring.end());
        cycle.push_back(codes_[v].name);
        std::string path;
        for (size_t i = 0; i < cycle.size(); ++i) {
          path += cycle[i];
          if (i + 1 < cycle.size()) {
            path += " -> ";
          }
        }
        // A single-name cycle is a function capturing the binding that
        // holds it (an extern read or write of its own name): the closure
        // then holds itself. Name the mechanism so the message matches the
        // real holding chain.
        std::string mechanism = "; ";
        if (cycle.size() == 2 && cycle[0] == cycle[1]) {
          mechanism = ": the function captures the enclosing binding that holds it, so its closure holds itself; ";
        }
        frontend::RaiseFrontendFatal(parser_->filename(), lineno, colStart, 1,
                                     "nested function closures capture each other (" + path + ")" + mechanism +
                                       "the closures can never be freed. Define them at module scope, or pass "
                                       "one to the other as a parameter.");
      }
      if (cit == color.end()) {
        if (dfs(v, ring)) {
          return true;
        }
      }
    }
    ring.pop_back();
    color[u] = 2;
    return false;
  };
  std::vector<std::string> ring;
  for (size_t n : nodes) {
    if (color.find(n) == color.end()) {
      if (dfs(n, ring)) {
        return;
      }
    }
  }
}

}  // namespace compiler
}  // namespace lang
