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
const char *_insts[]{// Inst strings.
#include "compiler/instruction.list"
#include "compiler/instruction_opt.list"
                     "End"};
#undef INSTRUCTION

namespace lang {
namespace compiler {

using namespace parser;

// Static member definitions for circular import detection
std::set<std::string> Compiler::compilingModules_;
std::vector<std::string> Compiler::compilingModulePath_;

// Static bytecode cache control
bool Compiler::bytecodeCacheEnabled_ = true;

void Compiler::SetBytecodeCacheEnabled(bool enabled) { bytecodeCacheEnabled_ = enabled; }

bool Compiler::IsBytecodeCacheEnabled() { return bytecodeCacheEnabled_; }

// Expression-compile recursion is bounded independently of the parser limit:
// a flat token run ("1+1+...+1") parses iteratively (parser depth stays flat)
// yet builds a left-deep AST, so the compile walk needs its own guard. 1000
// levels are far beyond any human-written expression while leaving the 8MB
// thread stack ample headroom (one CallExprHandler chain is a handful of
// frames per level, an order of magnitude cheaper than the parser's
// ~13-frames-per-level precedence chain).
constexpr int kDefaultMaxExprDepth = 1000;

// Depth-limit diagnostic. Containerized fatal path: with a diagnostic sink
// attached the diagnostic is recorded; otherwise it prints byte-identically
// and FrontendFatal propagates (the CLI top level exits, the eval boundary
// converts the runtime_error subclass into a catchable RuntimeError).
void Compiler::ReportExprDepthExceeded(ExprConstPtr expr) {
  std::stringstream ss;
  ss << "expression nesting too deep to compile (limit " << maxExprDepth_ << ")";
  frontend::RaiseFrontendFatal(parser_->filename(), expr != nullptr ? expr->lineStart : 0,
                               expr != nullptr ? expr->columnStart : 0,
                               expr != nullptr ? std::max(1, expr->columnEnd - expr->columnStart) : 1, ss.str());
}

const char *ToStr(CodeType type) {
  switch (type) {
    case CodeBlock: {
      return "block";
    }
    case CodeFunction: {
      return "function";
    }
    case CodeGraph: {
      return "graph";
    }
    case CodeClass: {
      return "class";
    }
    case CodeModule: {
      return "module";
    }
    default:
      return "<unknown>";
  }
}

const char *GetInstStr(Inst inst) {
  if (inst >= Inst_End) {
    LOG_E << "inst is abnormal, " << inst << ", " << Inst_End;
  }
  return _insts[inst];
}

Compiler::Compiler(const std::string &filename, bool singleFunctionMode, bool forceGraphMode, bool importModule,
                   bool enableBytecodeCache)
    : filename_{filename},
      selfManagedParser_{true},
      singleFunctionMode_{singleFunctionMode},
      forceGraphMode_{forceGraphMode},
      walker_{new CompilerNodeVisitor(this)},
      moduleLoader_{new ModuleLoader()},
      bytecodeCache_{enableBytecodeCache && bytecodeCacheEnabled_ ? new BytecodeCache() : nullptr},
      moduleFilePathToName_(std::make_shared<std::unordered_map<std::string, std::string>>()),
      sharedModuleData_(std::make_shared<SharedModuleData>()) {
  parser_ = new Parser(filename, importModule);
  std::string entryDir = std::filesystem::path(filename_).parent_path().string();
  moduleLoader_->SetEntryDirectory(entryDir);
  rootEntryDirectory_ = moduleLoader_->GetEntryDirectory();
  Init();
}

Compiler::Compiler(Parser *parser, bool singleFunctionMode, bool forceGraphMode, bool importModule,
                   bool enableBytecodeCache)
    : parser_{parser},
      filename_{parser_->filename()},
      selfManagedParser_{false},
      singleFunctionMode_{singleFunctionMode},
      forceGraphMode_{forceGraphMode},
      walker_{new CompilerNodeVisitor(this)},
      moduleLoader_{new ModuleLoader()},
      bytecodeCache_{enableBytecodeCache && bytecodeCacheEnabled_ ? new BytecodeCache() : nullptr},
      moduleFilePathToName_(std::make_shared<std::unordered_map<std::string, std::string>>()),
      sharedModuleData_(std::make_shared<SharedModuleData>()) {
  parser_->SetSkipPoolClear(importModule);
  std::string entryDir = std::filesystem::path(filename_).parent_path().string();
  moduleLoader_->SetEntryDirectory(entryDir);
  rootEntryDirectory_ = moduleLoader_->GetEntryDirectory();
  Init();
}

Compiler::~Compiler() {
  if (selfManagedParser_) {
    delete parser_;
  }
  delete walker_;
  delete moduleLoader_;
  delete bytecodeCache_;
  LOG_D << "Call ~Compiler";
}

void Compiler::Compile() {
  // The parse half classifies as lex/parse ([AL1xxx]); everything after the
  // AST (symbol collection, walker, passes) classifies as compile semantics
  // ([AL2xxx]).
  StmtPtr module;
  {
    frontend::DiagStageGuard parseStage{frontend::DiagStage::LexParse};
    module = parser_->ParseCode();
  }
  if (walker_ == nullptr) {
    LOG_E << "AST walker should not be null.";
    throw frontend::FrontendFatal("AST walker should not be null.");
  }
  frontend::DiagStageGuard compileStage{frontend::DiagStage::Compile};
  CollectModuleTopLevelNames(module);
  walker_->Visit(module);
  ReportExternGlobalWarnings();
  RunDefaultPassPipeline();
}

void Compiler::RunDefaultPassPipeline() {
  pass::PassManager pm;
  BuildDefaultPassPipeline(&pm);
  pass::PassContext context{.filename = filename_, .codes = &codes_};
  pm.Run(&context);
}

void Compiler::BuildDefaultPassPipeline(pass::PassManager *pm) {
  if (pm == nullptr) {
    return;
  }
  // Pass ordering rationale (longest-match-first principle):
  // 1. IncLocalFusionPass     -- 4-inst: LoadLocal+LoadConst+BinaryAdd+StoreLocal
  // 2. ArithAugLocalFusion   -- 4-inst: LoadLocal+LoadConst+Binary{Sub,Mul,Div}+StoreLocal
  //    (must run before BinaryConstFusion which would consume LoadConst+Binary{Sub,Mul,Div})
  // 3. CompareLocalLocalFusion -- 4-inst: LoadLocal+LoadLocal+Compare+JumpFalse
  //    (must run before CompareJumpFusion which would consume Compare+JumpFalse)
  // 4. CompareJumpFusion     -- 4-inst LoadLocal+LoadConst pattern, then 2-inst fallback
  // 5. BinaryConstFusion     -- 2-inst: LoadConst+Binary (fallback for non-local-assignment)
  // 6. ReturnFusion          -- 2-inst: LoadLocal|BinaryAdd + ReturnVal
  // 7. ArithLocalFusion      -- 4-inst: LoadLocal+LoadLocal+Binary+StoreLocal
  // 8. TailCallOptimization  -- 2-inst: CallDirect(self)+ReturnVal
  // 9. StoreLocalFast        -- peephole: StoreLocal -> StoreLocalFast (function bodies)
  // 10. AttrImmFusion        -- peephole: LoadAttr/StoreAttr -> *Imm (flat index)
  // 11. TypeSpecializeBinary -- peephole: Binary{Add,Sub,Mul,Mod} -> *Int (type stack)
  // 12. CallMethodImmFusion  -- backtrack: LoadLocal+[args]+CallMethodImm
  // 13. LoadLocalAttrImmFusion -- 2-inst: LoadLocal+LoadAttrImm
  // 14. LoadLocalStoreAttrImmFusion -- backtrack: LoadLocal+[value]+StoreAttrImm
  // 15. LoadAttrReturnFusion -- 2-inst: LoadAttrImm+ReturnVal
  pm->AddCodePass(std::make_unique<pass::IncLocalFusionPass>());
  pm->AddCodePass(std::make_unique<pass::ArithAugLocalFusionPass>());
  pm->AddCodePass(std::make_unique<pass::CompareLocalLocalFusionPass>());
  pm->AddCodePass(std::make_unique<pass::CompareJumpFusionPass>());
  pm->AddCodePass(std::make_unique<pass::BinaryConstFusionPass>());
  pm->AddCodePass(std::make_unique<pass::ReturnFusionPass>());
  pm->AddCodePass(std::make_unique<pass::ArithLocalFusionPass>());
  pm->AddCodePass(std::make_unique<pass::TailCallOptimizationPass>());
  pm->AddCodePass(std::make_unique<pass::StoreLocalFastPass>());
  pm->AddCodePass(std::make_unique<pass::AttrImmFusionPass>());
  pm->AddCodePass(std::make_unique<pass::TypeSpecializeBinaryPass>());
  pm->AddCodePass(std::make_unique<pass::CallMethodImmFusionPass>());
  pm->AddCodePass(std::make_unique<pass::LoadLocalAttrImmFusionPass>());
  pm->AddCodePass(std::make_unique<pass::LoadLocalStoreAttrImmFusionPass>());
  pm->AddCodePass(std::make_unique<pass::LoadAttrReturnFusionPass>());
}

bool Compiler::CompileModule(StmtConstPtr stmt) {
  LOG_D << ToString(stmt);
  return false;
}

bool Compiler::CompileExpr(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  CHECK_IF_NULL(stmt->stmt.Expr.value);
  LOG_D << ToString(stmt) << "/" << ToString(stmt->stmt.Expr.value);
  // A lone identifier on its own line is a DECLARATION: it creates the
  // binding when none exists (flagged maybe-unassigned until a real
  // assignment clears the flag) and does nothing when the name already
  // binds. No instructions are emitted either way - the statement has no
  // value. Interactive environments keep the legacy value-display behavior:
  // eval/exec frames resolve names through the runtime dict and skip this
  // treatment entirely.
  if (stmt->stmt.Expr.value->type == ExprType_Name) {
    const auto &bareName = *stmt->stmt.Expr.value->expr.Name.identifier;
    if (bareName != "void" && !UseDictAccess() && CompileBareNameDeclaration(bareName, stmt->stmt.Expr.value)) {
      return true;
    }
  }
  CallExprHandler(stmt->stmt.Expr.value);
  const auto lineno = stmt->lineStart;
  int popColLen = stmt->stmt.Expr.value->columnEnd - stmt->stmt.Expr.value->columnStart;
  if (popColLen < 1) {
    popColLen = 1;
  }
  InstCall pop = {.inst = Inst_PopTop,
                  .offset = 0,
                  .lineno = lineno,
                  .colStart = stmt->stmt.Expr.value->columnStart,
                  .colLen = popColLen};
  AddInstruction(pop);
  return true;
}

void Compiler::Init() {
  InitCompileHandlers();
  // AL_COMPILE_DEPTH: expression-compile recursion limit (see
  // kDefaultMaxExprDepth above); shared strict env resolver, typo-tolerant.
  maxExprDepth_ = static_cast<int>(ResolveEnvLimit("AL_COMPILE_DEPTH", kDefaultMaxExprDepth));
  codes_.reserve(256);
  codeStack_.emplace(codes_.size());
  outerScopeSymbolVec_.emplace_back();
  outerScopeSymbolIndex_.emplace_back();
  outerScopeSourceVec_.emplace_back();
  outerNamesReadStack_.emplace_back();
  forwardLocalNamesStack_.emplace_back();  // Module scope: no forward locals.
  classAttrRefs_.emplace_back();
  if (singleFunctionMode_) {
    if (forceGraphMode_) {
      Code singleCode{.type = CodeGraph, .name = "@single/"};
      singleCode.sourceFile = filename_;
      codes_.emplace_back(std::move(singleCode));  // Preset module code.
    } else {
      Code singleCode{.type = CodeFunction, .name = "@single/"};
      singleCode.sourceFile = filename_;
      codes_.emplace_back(std::move(singleCode));  // Preset module code.
    }
  } else {
    Code moduleCode{.type = CodeModule, .name = parser_->filename()};
    moduleCode.sourceFile = filename_;
    codes_.emplace_back(std::move(moduleCode));  // Preset module code.
  }
  InitIntrinsicSymbols();
  InitNativeClasses();
}

void Compiler::InitNativeClasses() {
  // Iterates the registry to set up compiler-side state.
  auto &registry = native::NativeClassRegistry::Instance();
  for (const auto &def : registry.All()) {
    // Register as a global symbol so the compiler can reference it.
    AddGlobalSymbol(def.name);
    // Track as a declared class so CompileCall emits InstNewObject instead of InstCall.
    declaredClasses_.insert(def.name);
    // Store ClassInfo with attribute names for initializer compilation.
    ClassInfo info;
    info.attrNames = def.attrNames;
    info.classCodeIndex = static_cast<size_t>(-1);  // Sentinel: no Code entry for native classes
    classInfos_[def.name] = info;
  }
}

// Intrinsic/global builtin names in IntrinsicType enum order (intrinsic.h:
// literal_type.list entries first, then the print..all additions below).
// Exposed as data so `als --gen-stubs` (intrinsics.json) shares the exact
// list instead of duplicating it.
extern const char *const kCompilerIntrinsicNames[] = {
  "bool",
  "int",
  "float",
  "str",
  "fstr",
  "bytes",
  "list",
  "set",
  "dict",
  "tensor",
  "void",
  "print",
  "assert",
  "eval",
  "exec",
  "readLine",
  "type",
  "len",
  "range",
  "chr",
  "ord",
  "abs",
  "min",
  "max",
  "exit",
  "registerExitHandler",
  "input",
  "feedInput",
  "setRawMode",
  "readRaw",
  "waitGroup",
  "waitAll",
  "waitAny",
  "channel",
  "channelSelect",
  "panic",
  "recover",
  "mutex",
  "atomic",
  "coScope",
  "coroutines",
  "println",
  "eprint",
  "repr",
  "isinstance",
  "hasattr",
  "getattr",
  "setattr",
  "delattr",
  "hash",
  "id",
  "hex",
  "oct",
  "bin",
  "sorted",
  "reversed",
  "enumerate",
  "zip",
  "map",
  "filter",
  "sum",
  "iter",
  "next",
  "callable",
  "dir",
  "vars",
  "open",
  "format",
  "any",
  "all",
  "weakref",
  "WeakKeyDict",
  "WeakValueDict",
  "WeakDict",
  "WeakSet",
  "reload",
  "traceback",
};
extern const size_t kCompilerIntrinsicNameCount = sizeof(kCompilerIntrinsicNames) / sizeof(kCompilerIntrinsicNames[0]);

void Compiler::InitIntrinsicSymbols() {
  // Preset intrinsic symbols in global symbol pool for
  // bool/int/float/str/fstr/tensor, and so on.
  // Must match enum order in intrinsic.h (generated from literal_type.list + print)
  for (size_t i = 0; i < kCompilerIntrinsicNameCount; ++i) {
    AddGlobalSymbol(kCompilerIntrinsicNames[i]);
  }
  // "open" stays in the pool as an index placeholder: InstLoadIntrin
  // switches on the symbol offset with the IntrinsicType enum, so removing
  // it would shift every later builtin. The call dispatch rejects it with
  // a guiding error (file access lives in fs.open).
  intrinsicSize_ = symbolPool(0).size();
}

bool Compiler::CompileTypeAnnotated(ExprConstPtr expr) {
  // TypeAnnotated expressions are handled at the statement level (CompileTypeDecl/CompileAssign)
  // and should not be compiled as regular expressions.
  return false;
}

bool Compiler::CompileWildcard(ExprConstPtr expr) {
  // Wildcard expressions are handled at the statement level in type annotations.
  return false;
}

void Compiler::Dump() {
  // The dump API takes a plain vector; copy from the StableVector (rare
  // path - cache writes only).
  const std::vector<Code> codesSnapshot(codes_.begin(), codes_.end());
  BytecodeCache::Dump(codesSnapshot, filename_);
  // Dump all imported modules (direct + transitive)
  auto allModuleCodes = CollectTransitiveModuleCodes();
  for (const auto &[modName, modCodes] : allModuleCodes) {
    BytecodeCache::Dump(modCodes, modName);
  }
}

std::unordered_map<std::string, std::vector<Code>> Compiler::CollectTransitiveModuleCodes() {
  auto result = sharedModuleData_->codes;
  // BFS walk: load transitive module .alc caches via dependency list
  std::vector<std::string> queue;
  std::unordered_set<std::string> visited;
  for (const auto &[name, _] : result) {
    queue.push_back(name);
    visited.insert(name);
  }
  while (!queue.empty()) {
    std::string modName = queue.back();
    queue.pop_back();
    // Get this module's dependencies from its .alc cache header
    BytecodeCache modCache;
    std::string modSourcePath;
    // Find the .al source file to derive the .alc path.
    // Entry-escaped modules (__alc_parent_dir__ ids) resolve via the entry
    // anchor rather than the name-based search.
    auto modAlPath = moduleLoader_->FindAlModuleFile(modName, filename_);
    if (modAlPath.empty()) {
      modAlPath = ResolveEntryModuleFile(modName, rootEntryDirectory_);
    }
    if (modAlPath.empty()) {
      continue;
    }
    std::string modCachePath = modCache.GetCachePath(modName, modAlPath, rootEntryDirectory_);
    std::vector<Code> modCodes;
    CachedHeader modHeader;
    if (!modCache.IsValid(modCachePath, modAlPath, false, rootEntryDirectory_) ||
        !modCache.Load(modCachePath, modCodes, modHeader)) {
      continue;
    }
    // Add dependencies to the queue for further traversal
    for (const auto &dep : modHeader.dependencies) {
      if (!visited.count(dep)) {
        visited.insert(dep);
        // Load the dependency's codes if not already in result
        if (!result.count(dep)) {
          BytecodeCache depCache;
          auto depAlPath = moduleLoader_->FindAlModuleFile(dep, filename_);
          if (depAlPath.empty()) {
            depAlPath = ResolveEntryModuleFile(dep, rootEntryDirectory_);
          }
          if (!depAlPath.empty()) {
            std::string depCachePath = depCache.GetCachePath(dep, depAlPath, rootEntryDirectory_);
            std::vector<Code> depCodes;
            CachedHeader depHeader;
            if (depCache.IsValid(depCachePath, depAlPath, false, rootEntryDirectory_) &&
                depCache.Load(depCachePath, depCodes, depHeader)) {
              result[dep] = depCodes;
              StabilizeModuleCodes(result[dep]);
            }
          }
        }
      }
    }
  }
  return result;
}

#define STMT(type) stmtHandlers_[StmtType_##type] = &Compiler::Compile##type;
#define EXPR(type) exprHandlers_[ExprType_##type] = &Compiler::Compile##type;
void Compiler::InitCompileHandlers() {
#include "parser/expr.list"
#include "parser/stmt.list"
}
#undef STMT
#undef EXPR
}  // namespace compiler
}  // namespace lang
