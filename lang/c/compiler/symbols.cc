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

  // Check class/object-level private: entityName is NOT this/self
  if (entityName != "this" && entityName != "self") {
    errorMsg = "cannot access private member '" + memberName + "'";
    return true;
  }

  // this._attr inside a method - allowed
  return false;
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
  auto &globalSymbolPool = symbolPool(0);
  auto iter = std::find(globalSymbolPool.cbegin(), globalSymbolPool.cend(), name);
  if (iter == globalSymbolPool.cend()) {
    return -1;
  }
  ssize_t index = std::distance(globalSymbolPool.cbegin(), iter);
  if (index < 0) {
    LOG_E << "Not found symbol, index should not be negative " << index << ", name: " << name;
    exit(EXIT_FAILURE);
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

// Propagate a free variable name to all intermediate enclosing scopes.
// When an inner function references a variable from an outer scope at foundDepth > 0,
// all intermediate scopes (between the defining scope and the current scope) must also
// capture that variable so it can be passed down through the closure chain.
// outerScopeSymbolVec_ is indexed like scope depth: [0]=module, [1]=first function, etc.
void Compiler::PropagateFreeVar(const std::string &name, int foundDepth) {
  // foundDepth: the scope depth where the variable was actually defined
  //   depth 0 = module scope (outermost) -- no propagation needed for module vars (LoadGlobal)
  //   depth 1 = first enclosing function/class scope
  // We add this name only to scopes DEEPER than foundDepth (foundDepth+1 to current),
  // NOT to the scope where the variable is defined (it's a local there, not a free var).
  if (foundDepth <= 0) {
    return;  // Module-level variable, accessed via LoadGlobal -- no closure propagation needed
  }
  for (size_t d = static_cast<size_t>(foundDepth) + 1; d < outerScopeSymbolVec_.size(); ++d) {
    auto &scope = outerScopeSymbolVec_[d];
    auto &indexMap = outerScopeSymbolIndex_[d];
    if (indexMap.count(name) == 0) {
      ssize_t index = static_cast<ssize_t>(scope.size());
      scope.emplace_back(name);
      indexMap[name] = index;
    }
  }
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
            size_t pos;
            ssize_t val = ParseInt64Literal(str, 0, &pos);
            return pos == str.size() && cons.value.int_ == val;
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
    exit(EXIT_FAILURE);
  }
  return index;
}

}  // namespace compiler
}  // namespace lang
