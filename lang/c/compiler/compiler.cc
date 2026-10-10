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

// Parse an integer literal for the constant pool, converting parse failures
// (beyond-uint64 values, leading-zero decimals) into a proper compile error
// with source position instead of letting the bare exception escape Compile()
// and abort without any diagnostic.
// Leading-zero decimals ("0123", "09") are rejected BEFORE the base-0 parse:
// strtol would silently apply octal interpretation, but spec §2.1 defines
// source literals as decimal + 0x hex only. (The int() string conversion is
// a different contract — it keeps base-0 octal per SPEC §18.6.)
static int64_t ParseIntLiteralOrDie(const std::string &value, const std::string &filename, int line, int col,
                                    int colLen) {
  size_t digitStart = (!value.empty() && (value[0] == '-' || value[0] == '+')) ? 1 : 0;
  if (value.size() >= digitStart + 2 && value[digitStart] == '0' && value[digitStart + 1] >= '0' &&
      value[digitStart + 1] <= '9') {
    ReportError(filename, line, col, colLen,
                "invalid integer literal '" + value +
                  "': leading zeros are not allowed "
                  "(decimal literals have no octal form; use decimal or 0x hex)");
    exit(EXIT_FAILURE);
  }
  try {
    return ParseInt64Literal(value);
  } catch (const std::out_of_range &ex) {
    ReportError(filename, line, col, colLen, ex.what());
    exit(EXIT_FAILURE);
  } catch (const std::invalid_argument &ex) {
    ReportError(filename, line, col, colLen, ex.what());
    exit(EXIT_FAILURE);
  }
}

// Convert a float literal token to a double with a proper compile-error on
// failure. strtod (unlike std::stod, which throws std::out_of_range for ANY
// ERANGE result) distinguishes the two ERANGE cases: overflow to ±HUGE_VAL
// is a compile error, while underflow to a subnormal or zero is a
// representable — if lossy — value that C/C++/Python all accept (1e-310,
// 5e-324, 1e-400 → 0.0). std::stod used to reject those subnormals at
// compile time.
static double ParseFloatLiteralOrDie(const std::string &value, const std::string &filename, int line, int col,
                                     int colLen) {
  // SPEC §2.1: decimal literals have no octal form — leading zeros are a
  // compile error for ints AND floats ("007e5" must not silently parse as
  // 7e5 just because the token is a float; 0.5/0e5 keep their single zero).
  size_t digitStart = (!value.empty() && (value[0] == '-' || value[0] == '+')) ? 1 : 0;
  if (value.size() >= digitStart + 2 && value[digitStart] == '0' && value[digitStart + 1] >= '0' &&
      value[digitStart + 1] <= '9') {
    ReportError(filename, line, col, colLen,
                "invalid float literal '" + value +
                  "': leading zeros are not allowed "
                  "(decimal literals have no octal form; use decimal or 0x hex)");
    exit(EXIT_FAILURE);
  }
  errno = 0;
  char *end = nullptr;
  double result = strtod(value.c_str(), &end);
  if (end == value.c_str()) {
    ReportError(filename, line, col, colLen, "invalid float literal '" + value + "'");
    exit(EXIT_FAILURE);
  }
  if (errno == ERANGE && (result == HUGE_VAL || result == -HUGE_VAL)) {
    ReportError(filename, line, col, colLen, "invalid float literal '" + value + "': magnitude out of double range");
    exit(EXIT_FAILURE);
  }
  return result;
}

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

// Depth-limit diagnostic. Mirrors the parser's nesting-limit policy: whole-
// program compilation reports and exits (fatal compile diagnostic); an
// eval/exec string reports the same message but throws std::runtime_error so
// the VM's eval boundary converts it into a catchable RuntimeError.
void Compiler::ReportExprDepthExceeded(ExprConstPtr expr) {
  std::stringstream ss;
  ss << "expression nesting too deep to compile (limit " << maxExprDepth_ << ")";
  ReportError(parser_->filename(), expr != nullptr ? expr->lineStart : 0,
              expr != nullptr ? expr->columnStart : 0,
              expr != nullptr ? std::max(1, expr->columnEnd - expr->columnStart) : 1, ss.str());
  if (parser_ != nullptr && !parser_->exitOnParseError()) {
    throw std::runtime_error(ss.str());
  }
  exit(EXIT_FAILURE);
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
  StmtPtr module = parser_->ParseCode();
  if (walker_ == nullptr) {
    LOG_E << "AST walker should not be null.";
    exit(EXIT_FAILURE);
  }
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

namespace {
// The canonical annotation type names (SPEC §3.3/§3.3.5/§18.5). `string` is a
// legal alias of `str`; class names and unknown spellings are rejected with a
// guiding error instead of silently no-op'ing the annotation.
bool IsCanonicalAnnotationName(const std::string &name, std::string &canonical) {
  if (name == "int" || name == "float" || name == "bool" || name == "str" || name == "bytes" || name == "list" ||
      name == "set" || name == "dict" || name == "tensor" || name == "void") {
    canonical = name;
    return true;
  }
  if (name == "string") {
    canonical = "str";
    return true;
  }
  return false;
}

// Case variants of supported names (`Int`, `String`, `TENSOR`, ...) are not
// legal: the out-param `guide` carries the canonical spelling so callers can
// emit `'Int' is incorrect, use 'int'` instead of the generic unsupported
// error (same guiding-error convention as snake_case method names, §18.6).
bool LegalAnnotationName(const std::string &name, std::string &canonical, std::string &guide) {
  guide.clear();
  if (IsCanonicalAnnotationName(name, canonical)) {
    return true;
  }
  std::string lower;
  for (char c : name) {
    lower += static_cast<char>(tolower(static_cast<unsigned char>(c)));
  }
  std::string lowerCanonical;
  if (IsCanonicalAnnotationName(lower, lowerCanonical)) {
    guide = lowerCanonical;
  }
  return false;
}

std::string AnnotationTypeError(const std::string &name) {
  return "'" + name +
         "' is not a supported annotation type (supported: int, float, bool, str, string, bytes, list, "
         "set, dict, tensor, void)";
}

std::string AnnotationNameError(const std::string &name, const std::string &guide) {
  if (!guide.empty()) {
    return "'" + name + "' is incorrect, use '" + guide + "'";
  }
  return AnnotationTypeError(name);
}

// Recursively validates every name in an annotation type expression tree —
// base names and parameter names at any nesting depth (list[list[foo]],
// dict[str, list[Int]]). Offending names fill `badName`/`guide` for the
// guiding error; `*` wildcards and non-name nodes are accepted.
bool ValidateTypeExprNames(ExprConstPtr expr, std::string &badName, std::string &guide) {
  if (expr == nullptr) {
    return true;
  }
  if (expr->type == ExprType_Name) {
    const auto &name = *expr->expr.Name.identifier;
    std::string canonical;
    if (!LegalAnnotationName(name, canonical, guide)) {
      badName = name;
      return false;
    }
    return true;
  }
  if (expr->type == ExprType_Wildcard) {
    return true;
  }
  if (expr->type == ExprType_TypeAnnotated) {
    const auto &annotated = expr->expr.TypeAnnotated;
    if (!ValidateTypeExprNames(annotated.baseType, badName, guide)) {
      return false;
    }
    for (size_t i = 0; i < annotated.paramsLen; ++i) {
      if (!ValidateTypeExprNames(annotated.params[i], badName, guide)) {
        return false;
      }
    }
  }
  return true;
}

// Renders an annotation back to source form ("list[list[str]]", "dict[str,
// int]") for mismatch messages; nested params use their structured annotation
// when present.
std::string AnnotationTypeString(const TypeAnnotation &ann) {
  std::string s = ann.baseType;
  if (!ann.paramTypes.empty()) {
    s += "[";
    for (size_t i = 0; i < ann.paramTypes.size(); ++i) {
      if (i > 0) {
        s += ", ";
      }
      if (i < ann.paramAnnotations.size() && !ann.paramAnnotations[i].baseType.empty()) {
        s += AnnotationTypeString(ann.paramAnnotations[i]);
      } else {
        s += ann.paramTypes[i];
      }
    }
    s += "]";
  }
  return s;
}

// Resolves an annotation type expression (`int`, `str`, `list[str]`, ...) into
// the runtime variable type and the structured annotation. Every name in the
// tree is legality-checked first (ValidateTypeExprNames) — unknown base names
// resolve to End (no runtime constraint) and set baseLegal=false — callers
// report the guiding error (case variants carry the canonical `guide`;
// `badName` names the offending base type or parameter at any depth). Nested
// parameterized params build structured annotations (paramAnnotations) so
// matching enforces inner element types too; only `*` and canonical names are
// accepted.
ConstType ResolveTypeAnnotation(ExprConstPtr typeExpr, TypeAnnotation &ann, bool &baseLegal, std::string &guide,
                                std::string &badName) {
  ConstType varType = End;
  baseLegal = true;
  guide.clear();
  badName.clear();
  if (typeExpr == nullptr) {
    return varType;
  }
  if (!ValidateTypeExprNames(typeExpr, badName, guide)) {
    baseLegal = false;
    return varType;
  }
  if (typeExpr->type == ExprType_Name) {
    const auto &typeStr = *typeExpr->expr.Name.identifier;
    ann.baseType = typeStr;
    if (typeStr == "int") {
      varType = ConstType_int;
    } else if (typeStr == "float") {
      varType = ConstType_float;
    } else if (typeStr == "bool") {
      varType = ConstType_bool;
    } else if (typeStr == "string" || typeStr == "str") {
      varType = ConstType_str;
    } else if (typeStr == "bytes") {
      varType = ConstType_bytes;
    } else if (typeStr == "list") {
      varType = ConstType_list;
    } else if (typeStr == "set") {
      varType = ConstType_set;
    } else if (typeStr == "dict") {
      varType = ConstType_dict;
    } else if (typeStr == "tensor") {
      varType = ConstType_tensor;
    } else if (typeStr == "void") {
      varType = ConstType_void;
    }
  } else if (typeExpr->type == ExprType_TypeAnnotated) {
    const auto &annotated = typeExpr->expr.TypeAnnotated;
    if (annotated.baseType != nullptr && annotated.baseType->type == ExprType_Name) {
      const auto &baseStr = *annotated.baseType->expr.Name.identifier;
      ann.baseType = baseStr;
      if (baseStr == "list") {
        varType = ConstType_list;
      } else if (baseStr == "set") {
        varType = ConstType_set;
      } else if (baseStr == "dict") {
        varType = ConstType_dict;
      }
      for (size_t i = 0; i < annotated.paramsLen; ++i) {
        ExprConstPtr param = annotated.params[i];
        if (param->type == ExprType_Name) {
          ann.paramTypes.push_back(*param->expr.Name.identifier);
          ann.paramAnnotations.push_back(TypeAnnotation{});
        } else if (param->type == ExprType_Wildcard) {
          ann.wildcard = true;
          ann.paramTypes.push_back("*");
          ann.paramAnnotations.push_back(TypeAnnotation{});
        } else if (param->type == ExprType_TypeAnnotated) {
          // Nested parameterized param (list[list[str]]): resolve recursively
          // so matching sees the inner structure. Names were already
          // validated above, so the nested call is guaranteed legal.
          TypeAnnotation nested;
          bool nestedLegal = true;
          std::string nestedGuide, nestedBad;
          ResolveTypeAnnotation(param, nested, nestedLegal, nestedGuide, nestedBad);
          ann.paramTypes.push_back(nested.baseType);
          ann.paramAnnotations.push_back(std::move(nested));
        }
      }
    }
  }
  return varType;
}
}  // namespace

bool Compiler::CompileTypeDecl(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_TypeDecl) {
    return false;
  }
  // Handle target (variable name).
  const auto &name = stmt->stmt.TypeDecl.name;
  const auto lineno = name->lineStart;
  if (name->type != ExprType_Name) {
    ReportError(parser_->filename(), lineno, name->columnStart, "type declaration requires a variable name.");
    exit(EXIT_FAILURE);
  }
  const auto &varName = *name->expr.Name.identifier;
  LOG_D << "type declaration: " << varName;
  // Add to symbol pool (similar to assignment, but no value stored).
  const auto index = FindSymbolIndex(varName);
  if (index != -1) {
    ReportError(parser_->filename(), lineno, name->columnStart, "variable '" + varName + "' already declared.");
    exit(EXIT_FAILURE);
  }
  const auto symIndex = AddSymbol(varName);
  CurrentCode().localDeclNames.insert(varName);
  NoteModuleFuncRebind(varName);
  if (stmt->stmt.TypeDecl.isConst) {
    MarkSymbolConst(CurrentCodeIndex(), symIndex);
  }
  if (CurrentCode().type == CodeFunction && OuterNameWasRead(varName)) {
    ReportError(parser_->filename(), lineno, name->columnStart,
                name->columnEnd > name->columnStart ? name->columnEnd - name->columnStart : 1,
                "type declaration of '" + varName + "' creates a local, but an outer '" + varName +
                  "' was read earlier in this scope; declare 'extern " + varName +
                  "' to write the outer variable (spec 6.7)");
    exit(EXIT_FAILURE);
  }
  LOG_D << "symbol index: " << symIndex;

  // Extract type from annotation and store in varTypes + varAnnotations
  ConstType varType = End;
  TypeAnnotation ann;
  const auto &typeNameExpr = stmt->stmt.TypeDecl.typeName;
  bool baseLegal = true;
  std::string guide, badName;
  varType = ResolveTypeAnnotation(typeNameExpr, ann, baseLegal, guide, badName);
  if (!baseLegal) {
    ReportError(parser_->filename(), typeNameExpr->lineStart, typeNameExpr->columnStart,
                AnnotationNameError(badName, guide));
    exit(EXIT_FAILURE);
  }
  auto &cd = CurrentCode();
  if (static_cast<size_t>(symIndex) >= cd.varTypes.size()) {
    cd.varTypes.resize(symIndex + 1, End);
  }
  cd.varTypes[symIndex] = varType;
  if (static_cast<size_t>(symIndex) >= cd.varAnnotations.size()) {
    cd.varAnnotations.resize(symIndex + 1);
  }
  cd.varAnnotations[symIndex] = ann;

  // Generate instruction to mark variable as declared but uninitialized.
  int declColLen = name->columnEnd - name->columnStart;
  if (declColLen < 1) {
    declColLen = 1;
  }
  InstCall call = {.inst = Inst_DeclareVar,
                   .offset = static_cast<ssize_t>(symIndex),
                   .lineno = lineno,
                   .colStart = name->columnStart,
                   .colLen = declColLen};
  AddInstruction(call);
  return true;
}

bool InferredType::matches(const TypeAnnotation &annotation) const {
  if (annotation.wildcard) {
    return true;
  }
  if (annotation.baseType.empty()) {
    return true;
  }
  if (kind == Unknown) {
    return true;
  }
  if (kind == Wildcard) {
    return true;
  }

  Kind expectedKind = Unknown;
  if (annotation.baseType == "int") {
    expectedKind = Int;
  } else if (annotation.baseType == "float") {
    expectedKind = Float;
  } else if (annotation.baseType == "bool") {
    expectedKind = Bool;
  } else if (annotation.baseType == "string" || annotation.baseType == "str") {
    expectedKind = String;
  } else if (annotation.baseType == "bytes") {
    expectedKind = Bytes;
  } else if (annotation.baseType == "list") {
    expectedKind = List;
  } else if (annotation.baseType == "set") {
    expectedKind = Set;
  } else if (annotation.baseType == "dict") {
    expectedKind = Dict;
  } else if (annotation.baseType == "void") {
    expectedKind = Void;
  } else if (annotation.baseType == "tensor") {
    expectedKind = Tensor;
  } else {
    return true;
  }

  if (expectedKind == Void) {
    return true;
  }  // void annotation accepts any type
  if (kind != expectedKind) {
    return false;
  }

  // For container types, check parameter consistency
  if ((kind == List || kind == Set || kind == Dict) && !annotation.paramTypes.empty()) {
    if (params.empty()) {
      return true;
    }  // Empty inferred literal matches any parametric annotation
    // The multi-param POSITIONAL form (list[int, str]) types every element;
    // a longer literal has an element no parameter covers.
    if (kind != Dict && annotation.paramTypes.size() > 1 && params.size() > annotation.paramTypes.size()) {
      return false;
    }
    // List/Set single-param annotations apply the param to EVERY element;
    // multi-param positional and dict key/value params match per index.
    size_t n = (kind == Dict || annotation.paramTypes.size() > 1)
                 ? (params.size() < annotation.paramTypes.size() ? params.size() : annotation.paramTypes.size())
                 : params.size();
    bool allMatch = true;
    for (size_t i = 0; i < n && i < params.size(); ++i) {
      // Single-param list/set annotations reuse param[0] for every element.
      size_t ai = i < annotation.paramTypes.size() ? i : 0;
      TypeAnnotation paramAnn;
      if (ai < annotation.paramAnnotations.size() && !annotation.paramAnnotations[ai].baseType.empty()) {
        paramAnn = annotation.paramAnnotations[ai];
      } else {
        paramAnn.baseType = annotation.paramTypes[ai];
        paramAnn.wildcard = (paramAnn.baseType == "*");
      }
      // A wildcard INFERENCE (mixed-element literal) only matches a '*'
      // ANNOTATION — a concrete element type demands concrete elements.
      if (params[i].kind == InferredType::Wildcard && !paramAnn.wildcard) {
        return false;
      }
      if (!params[i].matches(paramAnn)) {
        allMatch = false;
        break;
      }
    }
    return allMatch;
  }

  return true;
}

InferredType Compiler::InferTypeFromExpr(ExprConstPtr expr) {
  InferredType result;
  if (expr == nullptr) {
    return result;
  }

  switch (expr->type) {
    case ExprType_Literal: {
      switch (expr->expr.Literal.kind) {
        case LiteralId_int:
          result.kind = InferredType::Int;
          break;
        case LiteralId_float:
          result.kind = InferredType::Float;
          break;
        case LiteralId_bool:
          result.kind = InferredType::Bool;
          break;
        case LiteralId_str:
        case LiteralId_fstr:
          result.kind = InferredType::String;
          break;
        case LiteralId_bytes:
          result.kind = InferredType::Bytes;
          break;
        default:
          break;
      }
      break;
    }
    case ExprType_Name: {
      // Look up declared variable type
      const auto &varName = *expr->expr.Name.identifier;
      auto symIndex = FindSymbolIndex(varName);
      if (symIndex != -1) {
        auto &cd = CurrentCode();
        if (static_cast<size_t>(symIndex) < cd.varAnnotations.size()) {
          const auto &ann = cd.varAnnotations[symIndex];
          if (ann.baseType == "int") {
            result.kind = InferredType::Int;
          } else if (ann.baseType == "float") {
            result.kind = InferredType::Float;
          } else if (ann.baseType == "bool") {
            result.kind = InferredType::Bool;
          } else if (ann.baseType == "string" || ann.baseType == "str") {
            result.kind = InferredType::String;
          } else if (ann.baseType == "bytes") {
            result.kind = InferredType::Bytes;
          } else if (ann.baseType == "list") {
            result.kind = InferredType::List;
          } else if (ann.baseType == "set") {
            result.kind = InferredType::Set;
          } else if (ann.baseType == "dict") {
            result.kind = InferredType::Dict;
          } else if (ann.baseType == "void") {
            result.kind = InferredType::Void;
          }
        }
      }
      break;
    }
    case ExprType_List: {
      result.kind = InferredType::List;
      // Per-element params — the annotation match checks each element
      // against its positional/sole annotation parameter.
      for (size_t i = 0; i < expr->expr.List.len; ++i) {
        result.params.push_back(InferTypeFromExpr(expr->expr.List.values[i]));
      }
      break;
    }
    case ExprType_Dict: {
      result.kind = InferredType::Dict;
      // params[0] = key type, params[1] = value type — each concrete when
      // all entries agree, wildcard when mixed (mirrors the List logic).
      if (expr->expr.Dict.len > 0) {
        InferredType keyType, valType;
        bool first = true, keySame = true, valSame = true;
        for (size_t i = 0; i < expr->expr.Dict.len; ++i) {
          auto k = InferTypeFromExpr(expr->expr.Dict.keys[i]);
          auto v = InferTypeFromExpr(expr->expr.Dict.values[i]);
          if (first) {
            keyType = k;
            valType = v;
            first = false;
            continue;
          }
          if (k.kind != keyType.kind || k.kind == InferredType::Unknown) {
            keySame = false;
          }
          if (v.kind != valType.kind || v.kind == InferredType::Unknown) {
            valSame = false;
          }
        }
        if (!keySame) {
          keyType = InferredType();
          keyType.kind = InferredType::Wildcard;
        }
        if (!valSame) {
          valType = InferredType();
          valType.kind = InferredType::Wildcard;
        }
        result.params.push_back(keyType);
        result.params.push_back(valType);
      }
      break;
    }
    case ExprType_Set: {
      result.kind = InferredType::Set;
      for (size_t i = 0; i < expr->expr.Set.len; ++i) {
        result.params.push_back(InferTypeFromExpr(expr->expr.Set.values[i]));
      }
      break;
    }
    case ExprType_Binary: {
      // A string on either side of `+` makes the whole expression a string
      // (f-strings are lexed into "text" + fstr(expr) + ... concatenations).
      // Non-string `+` (numeric add, list concat) stays Unknown.
      if (expr->expr.Binary.op == OpId_Add) {
        auto l = InferTypeFromExpr(expr->expr.Binary.left);
        auto r = InferTypeFromExpr(expr->expr.Binary.right);
        if (l.kind == InferredType::String || r.kind == InferredType::String) {
          result.kind = InferredType::String;
        }
      }
      break;
    }
    case ExprType_Call: {
      // The fstr() intrinsic (f-string interpolation) always yields str.
      if (expr->expr.Call.function != nullptr && expr->expr.Call.function->type == ExprType_Name &&
          expr->expr.Call.function->expr.Name.identifier != nullptr &&
          *expr->expr.Call.function->expr.Name.identifier == "fstr") {
        result.kind = InferredType::String;
      }
      break;
    }
    default:
      break;
  }
  return result;
}

namespace {
// "[int, str, *]" — parameter kind list for parametric mismatch messages.
// Container kinds recurse so nested literals render fully
// (list[list[int, str]] instead of list[unknown]).
std::string ParamKindsString(const std::vector<InferredType> &params) {
  std::string s = "[";
  for (size_t i = 0; i < params.size(); ++i) {
    if (i > 0) {
      s += ", ";
    }
    switch (params[i].kind) {
      case InferredType::Int:
        s += "int";
        break;
      case InferredType::Float:
        s += "float";
        break;
      case InferredType::Bool:
        s += "bool";
        break;
      case InferredType::String:
        s += "str";
        break;
      case InferredType::Bytes:
        s += "bytes";
        break;
      case InferredType::List:
        s += "list";
        if (!params[i].params.empty()) {
          s += ParamKindsString(params[i].params);
        }
        break;
      case InferredType::Set:
        s += "set";
        if (!params[i].params.empty()) {
          s += ParamKindsString(params[i].params);
        }
        break;
      case InferredType::Dict:
        s += "dict";
        if (!params[i].params.empty()) {
          s += ParamKindsString(params[i].params);
        }
        break;
      case InferredType::Void:
        s += "void";
        break;
      case InferredType::Tensor:
        s += "tensor";
        break;
      case InferredType::Wildcard:
        s += "*";
        break;
      default:
        s += "unknown";
        break;
    }
  }
  s += "]";
  return s;
}
}  // namespace

void Compiler::ValidateTypeAnnotation(const std::string &varName, size_t symIndex, ExprConstPtr valueExpr,
                                      const TypeAnnotation &annotation) {
  if (valueExpr == nullptr) {
    return;
  }
  auto inferred = InferTypeFromExpr(valueExpr);
  if (inferred.kind == InferredType::Unknown) {
    return;
  }

  if (!inferred.matches(annotation)) {
    std::string annStr = AnnotationTypeString(annotation);
    // Build inferred type string
    std::string inferredStr;
    switch (inferred.kind) {
      case InferredType::Int:
        inferredStr = "int";
        break;
      case InferredType::Float:
        inferredStr = "float";
        break;
      case InferredType::Bool:
        inferredStr = "bool";
        break;
      case InferredType::String:
        inferredStr = "str";
        break;
      case InferredType::Bytes:
        inferredStr = "bytes";
        break;
      case InferredType::List: {
        inferredStr = "list";
        if (!inferred.params.empty()) {
          inferredStr += ParamKindsString(inferred.params);
        }
        break;
      }
      case InferredType::Set:
        inferredStr = "set";
        if (!inferred.params.empty()) {
          inferredStr += ParamKindsString(inferred.params);
        }
        break;
      case InferredType::Dict:
        inferredStr = "dict";
        if (!inferred.params.empty()) {
          inferredStr += ParamKindsString(inferred.params);
        }
        break;
      default:
        inferredStr = "unknown";
        break;
    }

    ReportError(
      parser_->filename(), valueExpr->lineStart, valueExpr->columnStart,
      "type mismatch for variable '" + varName + "': expected '" + annStr + "' but inferred '" + inferredStr + "'.");
    exit(EXIT_FAILURE);
  }
}

namespace {
// True when the expression node itself is a bare-name read of `name`.
bool ExprNodeIsNameRead(ExprConstPtr e, const std::string &name) {
  return e != nullptr && e->type == ExprType_Name && e->expr.Name.identifier != nullptr &&
         *e->expr.Name.identifier == name;
}

// Walk an expression tree and report a bare-name read of `name` in the
// ENCLOSING scope. Nested function bodies (AnonFunc) are separate scopes:
// their reads resolve through upvalues/captures and are deliberately NOT
// reported, so a self-referencing closure RHS does not look like a direct
// read. Attribute names (obj.total) are labels, not variable reads - only
// the entity is descended into; the same applies to kw-pair labels and
// type annotations.
bool ExprDirectlyReadsName(ExprConstPtr e, const std::string &name) {
  if (e == nullptr) {
    return false;
  }
  switch (e->type) {
    case ExprType_Name:
      return ExprNodeIsNameRead(e, name);
    case ExprType_Binary:
      return ExprDirectlyReadsName(e->expr.Binary.left, name) || ExprDirectlyReadsName(e->expr.Binary.right, name);
    case ExprType_Unary:
      return ExprDirectlyReadsName(e->expr.Unary.operand, name);
    case ExprType_Attribute:
      return ExprDirectlyReadsName(e->expr.Attribute.entity, name);
    case ExprType_Subscript:
      return ExprDirectlyReadsName(e->expr.Subscript.entity, name) ||
             ExprDirectlyReadsName(e->expr.Subscript.index, name);
    case ExprType_Slice:
      return ExprDirectlyReadsName(e->expr.Slice.entity, name) || ExprDirectlyReadsName(e->expr.Slice.start, name) ||
             ExprDirectlyReadsName(e->expr.Slice.end, name) || ExprDirectlyReadsName(e->expr.Slice.step, name);
    case ExprType_List:
    case ExprType_Set: {
      for (size_t i = 0; i < e->expr.List.len; ++i) {
        if (ExprDirectlyReadsName(e->expr.List.values[i], name)) {
          return true;
        }
      }
      return false;
    }
    case ExprType_Dict: {
      for (size_t i = 0; i < e->expr.Dict.len; ++i) {
        if (ExprDirectlyReadsName(e->expr.Dict.keys[i], name) || ExprDirectlyReadsName(e->expr.Dict.values[i], name)) {
          return true;
        }
      }
      return false;
    }
    case ExprType_Call: {
      if (ExprDirectlyReadsName(e->expr.Call.function, name)) {
        return true;
      }
      if (e->expr.Call.list != nullptr && e->expr.Call.list->type == ExprType_List) {
        const auto &args = e->expr.Call.list->expr.List;
        for (size_t i = 0; i < args.len; ++i) {
          if (ExprDirectlyReadsName(args.values[i], name)) {
            return true;
          }
        }
      }
      return false;
    }
    case ExprType_KwPair:
      return ExprDirectlyReadsName(e->expr.KwPair.value, name);
    case ExprType_Co:
      return ExprDirectlyReadsName(e->expr.Co.call, name);
    case ExprType_TypeAnnotated: {
      for (size_t i = 0; i < e->expr.TypeAnnotated.paramsLen; ++i) {
        if (ExprDirectlyReadsName(e->expr.TypeAnnotated.params[i], name)) {
          return true;
        }
      }
      return false;
    }
    case ExprType_AnonFunc:
      return false;  // nested scope: its reads resolve independently
    default:
      return false;
  }
}

}  // namespace

bool Compiler::CompileAssign(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Assign) {
    return false;
  }
  if (std::getenv("AL_UV_DEBUG") != nullptr && stmt->stmt.Assign.target->type == ExprType_Name) {
    std::fprintf(stderr, "[UVDBG] assign-target %s in code=%s\n",
                 stmt->stmt.Assign.target->expr.Name.identifier->c_str(), CurrentCode().name.c_str());
  }
  // Handle target.
  const auto &target = stmt->stmt.Assign.target;
  const auto lineno = target->lineStart;
  int targetColLen = target->columnEnd - target->columnStart;
  if (targetColLen < 1) {
    targetColLen = 1;
  }

  // Pre-mark a module-scope intrinsic-named target as user-assigned BEFORE
  // compiling the RHS so a forward-referenced RHS lookup (e.g. `sum = sum + n`)
  // picks LoadLocal instead of LoadIntrin (which would push the builtin sum()
  // intrinsic slot and break the binary op).
  if (target->type == ExprType_Name && CurrentCode().type == CodeModule) {
    const auto &tname = *target->expr.Name.identifier;
    auto tindex = FindSymbolIndex(tname);
    if (tindex >= 0 && tindex < intrinsicSize_) {
      moduleScopeShadowedIntrinsics_.insert(tindex);
    }
  } else if (target->type == ExprType_Name && CurrentCode().type != CodeModule) {
    const auto &tname = *target->expr.Name.identifier;
    auto gidx = FindGlobalSymbolIndex(tname);
    if (gidx != -1 && gidx < intrinsicSize_) {
      functionShadowedIntrinsics_.insert(tname);
    }
  }

  // Pre-bind the assignment target as a local BEFORE compiling the RHS when
  // this statement creates the local (spec 6.7: assignment creates a local;
  // locals are function-scoped per 3.4). A self-referencing RHS - e.g.
  // `mk = function() { ... mk() ... }` - must resolve the target to the new
  // local slot, both for direct recursion and for closures created inside
  // the RHS; without the pre-bind those references fall through to module
  // scope (silent wrong binding when a module symbol of the same name
  // exists, NameError otherwise). Skipped when the name was already read
  // from an outer scope (the read-then-write compile error below must
  // stay) and for const declarations (their create path marks the const
  // flag).
  if (target->type == ExprType_Name && !stmt->stmt.Assign.isConst && CurrentCode().type == CodeFunction &&
      !UseDictAccess() && !externDeclaredNames_.count(*target->expr.Name.identifier)) {
    const auto &preName = *target->expr.Name.identifier;
    if (std::getenv("AL_UV_DEBUG") != nullptr && preName == "total") {
      std::fprintf(stderr, "[UVDBG] prebind-block reached code=%s parentClass=%zu\n", CurrentCode().name.c_str(),
                   CurrentCode().parentClassCodeIndex);
    }
    // A method-scope name that resolves as a class attribute is stored
    // through the implicit this (CompileAssign's class-attr branch and
    // CompileName's implicit-this read) - pre-binding it as a local would
    // hijack both the RHS read and the store away from the instance.
    bool isClassAttrTarget = false;
    if (CurrentCode().parentClassCodeIndex > 0) {
      size_t classIdx = CurrentCode().parentClassCodeIndex;
      if (classIdx < codes_.size() && codes_[classIdx].type == CodeClass &&
          codes_[classIdx].classAttrNames.count(preName) > 0) {
        bool shadowedByParam = false;
        for (const auto &argName : CurrentCode().argNames) {
          if (argName == preName) {
            shadowedByParam = true;
            break;
          }
        }
        isClassAttrTarget = !shadowedByParam;
      }
    }
    if (std::getenv("AL_UV_DEBUG") != nullptr && preName == "total") {
      std::fprintf(stderr, "[UVDBG] prebind-check %s code=%s parentClass=%zu isAttr=%d local=%zd outer=%d wasRead=%d\n",
                   preName.c_str(), CurrentCode().name.c_str(), CurrentCode().parentClassCodeIndex,
                   (int)isClassAttrTarget, FindSymbolIndex(preName), (int)IsOuterScopeSymbol(preName),
                   (int)OuterNameWasRead(preName));
    }
    // Pre-bind only when NOTHING in the enclosing scope chain binds the
    // name (closure/function scopes, class scopes, module scope): a chain
    // hit means the assignment stores through that binding - upvalue
    // (class-attr via this / parent local) or module (with the read-then-
    // write guard) - and must keep its legacy resolution, while a full miss
    // is a truly new local whose slot must exist before the RHS compiles
    // (self-referencing closures resolve through it).
    size_t preChainCodeIndex = 0;
    int preChainDepth = 0;
    ssize_t preChainIdx = FindSymbolInScopeChain(preName, preChainCodeIndex, preChainDepth);
    // A DIRECT RHS read of the target (in this scope, not inside a nested
    // function body) keeps the legacy flow: the read must resolve through
    // the scope chain and mark the read-then-write guard, which a pre-bound
    // local would hijack. A module-scope hit does not block by itself: the
    // local shadows the module binding (spec 6.7) and the closure's reads
    // capture the local, which is exactly the self-referencing-closure
    // contract; only a direct read mixes the two scopes and needs the old
    // resolution + compile error.
    bool rhsDirectRead = ExprDirectlyReadsName(stmt->stmt.Assign.value, preName);
    if (!isClassAttrTarget && !rhsDirectRead && (preChainIdx == -1 || preChainDepth == 0) &&
        FindSymbolIndex(preName) == -1 && !IsOuterScopeSymbol(preName) && !OuterNameWasRead(preName)) {
      AddSymbol(preName);
      CurrentCode().localDeclNames.insert(preName);
      preBoundAssignTargets_[preName] += 1;
    }
  }

  // Handle value first (push to stack)
  CallExprHandler(stmt->stmt.Assign.value);

  // Track class aliases: if target is a name and value is a class name (NameExpr referencing declared class)
  if (target->type == ExprType_Name && stmt->stmt.Assign.value != nullptr &&
      stmt->stmt.Assign.value->type == ExprType_Name) {
    const auto &targetName = *target->expr.Name.identifier;
    const auto &valueName = *stmt->stmt.Assign.value->expr.Name.identifier;
    // Check if value is a declared class name
    if (declaredClasses_.count(valueName) > 0) {
      aliasToClass_[targetName] = valueName;
      LOG_D << "Track class alias: " << targetName << " -> " << valueName;
    }
  }

  // Handle target based on type
  if (target->type == ExprType_Name) {
    // Regular variable assignment: name = value
    const auto &targetName = *target->expr.Name.identifier;

    // A `const` declaration must create its own binding: redeclaring an
    // existing name as const would silently keep it mutable (spec 3.4).
    if (stmt->stmt.Assign.isConst && FindSymbolIndex(targetName) != -1 && !IsOuterScopeSymbol(targetName)) {
      ReportError(parser_->filename(), lineno, target->columnStart, targetColLen,
                  "const declaration of '" + targetName + "' conflicts with an existing variable");
      exit(EXIT_FAILURE);
    }

    // But exclude symbols from outer scopes that were added for closure access
    auto localIndex = FindSymbolIndex(targetName);
    // A class-attribute name interned by an earlier member READ (LoadAttr/
    // StoreAttr offsets share the pool but own no frame slot) is not a local:
    // the bare write must keep storing through the implicit this (spec 7.5.7),
    // not hijack the interned entry as a StoreLocal target. A real local
    // (parameter, assignment, for-in element, pre-bind) keeps its slot.
    if (localIndex != -1 && CurrentCode().localDeclNames.count(targetName) == 0) {
      size_t attrClassIdx = CurrentCode().parentClassCodeIndex;
      if (attrClassIdx > 0 && attrClassIdx < codes_.size() && codes_[attrClassIdx].type == CodeClass &&
          codes_[attrClassIdx].classAttrNames.count(targetName) > 0) {
        bool shadowedByParam = false;
        for (const auto &argName : CurrentCode().argNames) {
          if (argName == targetName) {
            shadowedByParam = true;
            break;
          }
        }
        if (!shadowedByParam) {
          localIndex = -1;
        }
      }
    }
    if (localIndex != -1 && !IsOuterScopeSymbol(targetName)) {
      // A const binding rejects every later store (spec 3.4).
      if (IsSymbolConst(CurrentCodeIndex(), localIndex)) {
        ReportError(parser_->filename(), lineno, target->columnStart, targetColLen,
                    "cannot assign to constant '" + targetName + "'");
        exit(EXIT_FAILURE);
      }
      // A variable's annotation constrains EVERY assignment, not just the
      // initializer — a plain reassign must satisfy the stored annotation.
      {
        auto &cd = CurrentCode();
        if (static_cast<size_t>(localIndex) < cd.varAnnotations.size() &&
            !cd.varAnnotations[localIndex].baseType.empty()) {
          ValidateTypeAnnotation(targetName, static_cast<size_t>(localIndex), stmt->stmt.Assign.value,
                                 cd.varAnnotations[localIndex]);
        }
      }
      // Postfix annotation on an EXISTING variable (`a = "s" : int`)
      // re-annotates it: the value must satisfy the new annotation first.
      if (stmt->stmt.Assign.typeName != nullptr) {
        const auto symIdx = static_cast<size_t>(localIndex);
        TypeAnnotation ann;
        bool baseLegal = true;
        std::string guide, badName;
        ConstType vt = ResolveTypeAnnotation(stmt->stmt.Assign.typeName, ann, baseLegal, guide, badName);
        if (!baseLegal) {
          ReportError(parser_->filename(), stmt->stmt.Assign.typeName->lineStart,
                      stmt->stmt.Assign.typeName->columnStart, AnnotationNameError(badName, guide));
          exit(EXIT_FAILURE);
        }
        auto &cd = CurrentCode();
        if (symIdx >= cd.varTypes.size()) {
          cd.varTypes.resize(symIdx + 1, End);
        }
        cd.varTypes[symIdx] = vt;
        if (symIdx >= cd.varAnnotations.size()) {
          cd.varAnnotations.resize(symIdx + 1);
        }
        cd.varAnnotations[symIdx] = ann;
        if (vt != End) {
          ValidateTypeAnnotation(targetName, symIdx, stmt->stmt.Assign.value, ann);
        }
      }
      InstCall call = {.inst = UseDictAccess() ? Inst_StoreName : Inst_StoreLocal,
                       .offset = localIndex,
                       .lineno = lineno,
                       .colStart = target->columnStart,
                       .colLen = targetColLen};
      LOG_D << "name: " << targetName << ", local store index: " << call.offset << (UseDictAccess() ? " (dict)" : "");
      CurrentCode().localDeclNames.insert(targetName);
      NoteModuleFuncRebind(targetName);
      AddInstruction(call);
      auto preIt = preBoundAssignTargets_.find(targetName);
      if (preIt != preBoundAssignTargets_.end()) {
        preIt->second -= 1;
        if (preIt->second <= 0) {
          preBoundAssignTargets_.erase(preIt);
        }
      }
      return true;
    }

    // Check if this is a closure variable (defined in parent scope)
    size_t foundCodeIndex;
    int depth;
    auto scopeIndex = FindSymbolInScopeChain(targetName, foundCodeIndex, depth);

    if (scopeIndex != -1 && depth > 0) {
      // Check if the found scope is a class -- class attributes are on the object instance,
      // accessible via this.attr, not as upvalues (init frame is temporary and destroyed).
      if (codes_[foundCodeIndex].type == CodeClass) {
        ssize_t thisIndex = FindSymbolIndex("this");
        InstType thisLoadInst;
        ssize_t thisLoadOffset;
        if (thisIndex != -1) {
          thisLoadInst = Inst_LoadLocal;
          thisLoadOffset = thisIndex;
        } else {
          // Nested function: 'this' is not a local symbol, capture it as an upvalue.
          size_t thisCodeIndex;
          int thisDepth;
          auto thisScopeIndex = FindSymbolInScopeChain("this", thisCodeIndex, thisDepth);
          if (thisScopeIndex != -1) {
            thisLoadInst = Inst_LoadUpvalue;
            thisLoadOffset = UpvalueIndexForName("this");
            PropagateFreeVar("this", thisDepth);
          } else {
            thisLoadInst = Inst_End;
            thisLoadOffset = -1;
          }
        }
        if (thisLoadInst != Inst_End) {
          // Value is already on stack from CallExprHandler above.
          // Stack: [..., value]
          // Load 'this' object
          InstCall loadThis = {.inst = thisLoadInst,
                               .offset = thisLoadOffset,
                               .lineno = lineno,
                               .colStart = target->columnStart,
                               .colLen = targetColLen};
          AddInstruction(loadThis);
          // Store attribute: this.attr = value
          ssize_t attrIndex = AddSymbol(targetName);
          // Record flat attr index (foundCodeIndex is the class code index)
          {
            auto _flatIter = codes_[foundCodeIndex].attrNameToFlatIndex.find(targetName);
            if (_flatIter != codes_[foundCodeIndex].attrNameToFlatIndex.end()) {
              codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                      _flatIter->second);
            } else {
              ssize_t _flatPoolIdx = FindStringPoolIndex(symbolPool(foundCodeIndex), targetName);
              if (_flatPoolIdx != -1) {
                codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                        static_cast<size_t>(_flatPoolIdx));
              }
            }
          }
          MarkClassAttrRef(targetName);
          InstCall storeAttr = {.inst = Inst_StoreAttr,
                                .offset = attrIndex,
                                .lineno = lineno,
                                .colStart = target->columnStart,
                                .colLen = targetColLen};
          AddInstruction(storeAttr);
          LOG_D << "class attr assign via this." << targetName << " (depth " << depth << ")";
          return true;
        }
      }
    }

    // Check if name was declared with 'extern' -- store to nearest enclosing scope
    if (externDeclaredNames_.count(targetName)) {
      EmitExternStore(targetName, lineno, target->columnStart, targetColLen);
      return true;
    }

    // Assignment to an outer-scope name without `extern` creates a new local
    // (spec 6.7): reads auto-resolve through the scope chain, writes never
    // propagate implicitly. Only an `extern` declaration turns the store into
    // StoreUpvalue/StoreGlobal.

    // New variable assignment (not yet in symbol pool)
    {
      Inst instType = UseDictAccess() ? Inst_StoreName : Inst_StoreLocal;
      const auto newOffset =
        (localIndex == -1 ? static_cast<ssize_t>(symbolPool(CurrentCodeIndex()).size()) : localIndex);
      InstCall call = {.inst = instType,
                       .offset = newOffset,
                       .lineno = lineno,
                       .colStart = target->columnStart,
                       .colLen = targetColLen};
      if (localIndex == -1) {  // Not used before.
        if (CurrentCode().type == CodeFunction && OuterNameWasRead(targetName)) {
          ReportError(parser_->filename(), lineno, target->columnStart, targetColLen,
                      "assignment to '" + targetName + "' creates a local, but an outer '" + targetName +
                        "' was read earlier in this scope; declare 'extern " + targetName +
                        "' to write the outer variable (spec 6.7)");
          exit(EXIT_FAILURE);
        }
        localIndex = AddSymbol(targetName);
        if (stmt->stmt.Assign.isConst) {
          MarkSymbolConst(CurrentCodeIndex(), localIndex);
        }
        // If a prior CompileName read (e.g. in RHS expr like `i = i + 1`) marked
        // this name as an outer scope symbol via PropagateFreeVar, clear that flag
        // so subsequent reads find the newly-created local instead.
        {
          auto &idxMap = outerScopeSymbolIndex_.back();
          if (idxMap.count(targetName) > 0) {
            idxMap.erase(targetName);
          }
        }
      }
      // Store type annotation from `a : int = value` or `a : list[str] = value`.
      // A postfix annotation on an EXISTING variable re-annotates it: the value
      // must satisfy the new annotation before the constraint flips.
      if (stmt->stmt.Assign.typeName != nullptr) {
        const auto symIdx = static_cast<size_t>(localIndex);
        TypeAnnotation ann;
        bool baseLegal = true;
        std::string guide, badName;
        ConstType vt = ResolveTypeAnnotation(stmt->stmt.Assign.typeName, ann, baseLegal, guide, badName);
        if (!baseLegal) {
          ReportError(parser_->filename(), stmt->stmt.Assign.typeName->lineStart,
                      stmt->stmt.Assign.typeName->columnStart, AnnotationNameError(badName, guide));
          exit(EXIT_FAILURE);
        }
        auto &cd = CurrentCode();
        if (symIdx >= cd.varTypes.size()) {
          cd.varTypes.resize(symIdx + 1, End);
        }
        cd.varTypes[symIdx] = vt;
        if (symIdx >= cd.varAnnotations.size()) {
          cd.varAnnotations.resize(symIdx + 1);
        }
        cd.varAnnotations[symIdx] = ann;
        // Compile-time type annotation validation
        if (vt != End) {
          ValidateTypeAnnotation(targetName, symIdx, stmt->stmt.Assign.value, ann);
        }
      }
      LOG_D << "name: " << targetName << ", index: " << call.offset;
      CurrentCode().localDeclNames.insert(targetName);
      NoteModuleFuncRebind(targetName);
      AddInstruction(call);
    }
    return true;
  } else if (target->type == ExprType_Subscript) {
    // Subscript assignment: arr[index] = value
    // Stack order for InstStoreSubscript: [value, array, index] with index on top
    const auto &entity = target->expr.Subscript.entity;
    const auto &index = target->expr.Subscript.index;

    // Value is already on stack
    // Push array object
    CallExprHandler(entity);
    // Push index
    CallExprHandler(index);
    // Store subscript
    InstCall storeSubscript = {.inst = Inst_StoreSubscript,
                               .offset = 0,
                               .lineno = lineno,
                               .colStart = target->columnStart,
                               .colLen = targetColLen};
    AddInstruction(storeSubscript);
    LOG_D << "Store subscript: arr[index] = value";
    return true;
  } else if (target->type == ExprType_Attribute) {
    // Attribute assignment: obj.attr = value or this.attr = value
    // Stack order for InstStoreAttr: [value, object] with object on top
    const auto &entity = target->expr.Attribute.entity;
    const auto &attr = target->expr.Attribute.attribute;

    if (entity->type == ExprType_Name) {
      const auto &entityName = *entity->expr.Name.identifier;

      // Private access check: block assignment to _-prefix members from outside
      if (attr->type == ExprType_Name) {
        const auto &attrName = *attr->expr.Name.identifier;
        std::string privErrorMsg;
        if (IsPrivateAccess(entityName, attrName, privErrorMsg)) {
          ReportError(parser_->filename(), lineno, target->columnStart, privErrorMsg);
          exit(EXIT_FAILURE);
        }
      }

      // Value is already on stack from CallExprHandler(stmt->stmt.Assign.value) above
      // Stack: [..., value]

      // Three-tier entity resolution (mirrors CompileAttribute for cross-module access)
      bool entityLoaded = false;

      // 1. Try local symbol pool. Only a declared local owns a frame slot;
      // attribute-name strings interned for LoadAttr/StoreAttr offsets share
      // the pool but are not locals.
      ssize_t localIndex = FindRealLocalIndex(entityName);
      if (localIndex != -1) {
        InstCall loadEntity = {.inst = Inst_LoadLocal,
                               .offset = localIndex,
                               .lineno = lineno,
                               .colStart = target->columnStart,
                               .colLen = targetColLen};
        AddInstruction(loadEntity);
        entityLoaded = true;
      }

      // 2. Try global symbol pool (for module namespace objects stored as globals).
      // Attribute-first for bare member writes too (spec 7.5.7): a class
      // member of the enclosing class skips this tier -- an intrinsic head
      // slot of the same name (attr `input` vs builtin input()) must not
      // turn the store receiver into a bogus LoadGlobal.
      if (!entityLoaded && !IsEnclosingClassMember(entityName)) {
        ssize_t globalIndex = FindGlobalSymbolIndex(entityName);
        if (globalIndex != -1) {
          InstCall loadEntity = {.inst = Inst_LoadGlobal,
                                 .offset = globalIndex,
                                 .lineno = lineno,
                                 .colStart = target->columnStart,
                                 .colLen = targetColLen};
          AddInstruction(loadEntity);
          entityLoaded = true;
        }
      }

      // 3. Try scope chain (for namespace objects from enclosing scopes / upvalues / class attrs)
      if (!entityLoaded) {
        size_t foundCodeIndex;
        int depth;
        auto scopeChainIndex = FindSymbolInScopeChain(entityName, foundCodeIndex, depth);
        if (scopeChainIndex != -1 && depth > 0) {
          // Check if the found scope is a class -- class attributes are on the object instance,
          // accessible via this.attr, not as upvalues (init frame is temporary and destroyed).
          if (codes_[foundCodeIndex].type == CodeClass) {
            ssize_t thisIndex = FindSymbolIndex("this");
            if (thisIndex != -1) {
              InstCall loadThis = {.inst = Inst_LoadLocal,
                                   .offset = thisIndex,
                                   .lineno = lineno,
                                   .colStart = target->columnStart,
                                   .colLen = targetColLen};
              AddInstruction(loadThis);
              ssize_t attrIndex = AddSymbol(entityName);
              MarkClassAttrRef(entityName);
              InstCall loadAttr = {.inst = Inst_LoadAttr,
                                   .offset = attrIndex,
                                   .lineno = lineno,
                                   .colStart = target->columnStart,
                                   .colLen = targetColLen};
              AddInstruction(loadAttr);
              entityLoaded = true;
            }
          }
          if (!entityLoaded) {
            ssize_t upvalIndex = UpvalueIndexForName(entityName);
            PropagateFreeVar(entityName, depth);
            InstCall loadEntity = {.inst = Inst_LoadUpvalue,
                                   .offset = upvalIndex,
                                   .lineno = lineno,
                                   .colStart = target->columnStart,
                                   .colLen = targetColLen};
            AddInstruction(loadEntity);
            entityLoaded = true;
          }
        }
      }

      if (!entityLoaded) {
        ReportError(parser_->filename(), lineno, target->columnStart, "'" + entityName + "' not defined");
        exit(EXIT_FAILURE);
      }

      // Now stack: [..., value, object]

      // Store attribute
      if (attr->type == ExprType_Name) {
        const auto &attrName = *attr->expr.Name.identifier;
        ssize_t attrIndex = AddSymbol(attrName);
        if (entity->type == ExprType_Name && *entity->expr.Name.identifier == "this") {
          size_t _classIdx = CurrentCode().parentClassCodeIndex;
          if (_classIdx > 0 && _classIdx < codes_.size() && codes_[_classIdx].type == CodeClass) {
            auto _flatIter = codes_[_classIdx].attrNameToFlatIndex.find(attrName);
            if (_flatIter != codes_[_classIdx].attrNameToFlatIndex.end()) {
              codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                      _flatIter->second);
            } else {
              ssize_t _flatPoolIdx = FindStringPoolIndex(symbolPool(_classIdx), attrName);
              if (_flatPoolIdx != -1) {
                codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                        static_cast<size_t>(_flatPoolIdx));
              }
            }
          }
        }
        MarkClassAttrRef(attrName);
        InstCall storeAttr = {.inst = Inst_StoreAttr,
                              .offset = attrIndex,
                              .lineno = lineno,
                              .colStart = target->columnStart,
                              .colLen = targetColLen};
        AddInstruction(storeAttr);
        LOG_D << "Store " << entityName << "." << attrName;
        return true;
      }
    } else {
      // Entity is not a simple Name - could be attribute chain, subscript result, etc.
      // Handle nested attribute like obj.attr1.attr2 = value
      // Value is already on stack
      CallExprHandler(entity);  // Load the object
      // Stack: [..., value, object]
      if (attr->type == ExprType_Name) {
        const auto &attrName = *attr->expr.Name.identifier;
        ssize_t attrIndex = AddSymbol(attrName);
        if (entity->type == ExprType_Name && *entity->expr.Name.identifier == "this") {
          {
            size_t _classIdx = CurrentCode().parentClassCodeIndex;
            if (_classIdx > 0 && _classIdx < codes_.size() && codes_[_classIdx].type == CodeClass) {
              auto _flatIter = codes_[_classIdx].attrNameToFlatIndex.find(attrName);
              if (_flatIter != codes_[_classIdx].attrNameToFlatIndex.end()) {
                codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                        _flatIter->second);
              } else {
                ssize_t _flatPoolIdx = FindStringPoolIndex(symbolPool(_classIdx), attrName);
                if (_flatPoolIdx != -1) {
                  codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                          static_cast<size_t>(_flatPoolIdx));
                }
              }
            }
          }
          MarkClassAttrRef(attrName);
        }
        InstCall storeAttr = {.inst = Inst_StoreAttr,
                              .offset = attrIndex,
                              .lineno = lineno,
                              .colStart = target->columnStart,
                              .colLen = targetColLen};
        AddInstruction(storeAttr);
        LOG_D << "Store nested attribute: " << attrName;
        return true;
      }
    }
  }

  ReportError(parser_->filename(), lineno, target->columnStart, targetColLen,
              "unsupported assignment target " + ToString(target) + ": slice assignment is not supported (SPEC 9.7)");
  exit(EXIT_FAILURE);
}

bool Compiler::CompileMultiAssign(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_MultiAssign) {
    return false;
  }

  auto &multi = stmt->stmt.MultiAssign;
  const auto lineno = stmt->lineStart;
  int stmtColLen = stmt->columnEnd - stmt->columnStart;
  if (stmtColLen < 1) {
    stmtColLen = 1;
  }

  // 1. Compile RHS (pushes list onto stack)
  CallExprHandler(multi.value);

  // 2. Store to temp variable
  std::string tempName = "__tmp_multi_assign";
  ssize_t tempIndex = FindSymbolIndex(tempName);
  if (tempIndex == -1) {
    tempIndex = AddSymbol(tempName);
  }

  Inst instType = UseDictAccess() ? Inst_StoreName : Inst_StoreLocal;
  Inst loadInstType = UseDictAccess() ? Inst_LoadName : Inst_LoadLocal;

  {
    InstCall store = {
      .inst = instType, .offset = tempIndex, .lineno = lineno, .colStart = stmt->columnStart, .colLen = stmtColLen};
    AddInstruction(store);
  }

  // 3. For each target, load temp[i] and store to target
  for (size_t i = 0; i < multi.targetsLen; ++i) {
    // Load temp list
    InstCall load = {
      .inst = loadInstType, .offset = tempIndex, .lineno = lineno, .colStart = stmt->columnStart, .colLen = stmtColLen};
    AddInstruction(load);

    // Push index i as constant
    std::string idxStr = std::to_string(i);
    ssize_t constIdx = FindConstantIndex(idxStr, ConstType_int);
    if (constIdx == -1) {
      constIdx = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size());
      Constant idxConst;
      idxConst.type = ConstType_int;
      idxConst.value.int_ = static_cast<int64_t>(i);
      constantPool(CurrentCodeIndex()).emplace_back(idxConst);
    }
    InstCall loadIdx = {.inst = Inst_LoadConst,
                        .offset = constIdx,
                        .lineno = lineno,
                        .colStart = stmt->columnStart,
                        .colLen = stmtColLen};
    AddInstruction(loadIdx);

    // Load subscript: list[i]
    InstCall loadSub = {
      .inst = Inst_LoadSubscript, .offset = 0, .lineno = lineno, .colStart = stmt->columnStart, .colLen = stmtColLen};
    AddInstruction(loadSub);

    // Store to target
    ExprConstPtr target = multi.targets[i];
    if (target->type == ExprType_Name) {
      const auto &name = *target->expr.Name.identifier;
      ssize_t symIdx = FindSymbolIndex(name);
      bool hasAnn = false;
      if (symIdx == -1) {
        if (CurrentCode().type == CodeFunction && OuterNameWasRead(name)) {
          ReportError(parser_->filename(), lineno, target->columnStart, target->columnEnd - target->columnStart,
                      "multiple assignment to '" + name + "' creates a local, but an outer '" + name +
                        "' was read earlier in this scope; declare 'extern " + name +
                        "' to write the outer variable (spec 6.7)");
          exit(EXIT_FAILURE);
        }
        symIdx = AddSymbol(name);
        CurrentCode().localDeclNames.insert(name);
        NoteModuleFuncRebind(name);
        if (multi.isConst) {
          MarkSymbolConst(CurrentCodeIndex(), symIdx);
        }
        // Handle type annotation for new variables — same resolution and
        // legality rules as every other annotation site (ResolveTypeAnnotation
        // validates all names in the tree and builds nested paramAnnotations).
        ExprConstPtr typeAnn =
          (multi.typeAnnotations != nullptr && i < multi.targetsLen) ? multi.typeAnnotations[i] : nullptr;
        if (typeAnn != nullptr) {
          ConstType vt = End;
          TypeAnnotation ann;
          bool baseLegal = true;
          std::string guide, badName;
          vt = ResolveTypeAnnotation(typeAnn, ann, baseLegal, guide, badName);
          if (!baseLegal) {
            ReportError(parser_->filename(), typeAnn->lineStart, typeAnn->columnStart,
                        AnnotationNameError(badName, guide));
            exit(EXIT_FAILURE);
          }
          auto &cd = CurrentCode();
          if (static_cast<size_t>(symIdx) >= cd.varTypes.size()) {
            cd.varTypes.resize(symIdx + 1, End);
          }
          cd.varTypes[symIdx] = vt;
          if (static_cast<size_t>(symIdx) >= cd.varAnnotations.size()) {
            cd.varAnnotations.resize(symIdx + 1);
          }
          cd.varAnnotations[symIdx] = ann;
          hasAnn = true;
        }
      } else if (!IsOuterScopeSymbol(name)) {
        // A const binding rejects every later store, multi-assign included.
        if (IsSymbolConst(CurrentCodeIndex(), symIdx)) {
          ReportError(parser_->filename(), lineno, target->columnStart, target->columnEnd - target->columnStart,
                      "cannot assign to constant '" + name + "'");
          exit(EXIT_FAILURE);
        }
        // A stored annotation constrains every assignment, element stores
        // included — same rule as the plain name-store path in CompileAssign.
        auto &cd = CurrentCode();
        if (static_cast<size_t>(symIdx) < cd.varAnnotations.size() && !cd.varAnnotations[symIdx].baseType.empty()) {
          hasAnn = true;
        }
      }
      // Compile-time element check: with a list-literal RHS, element i is the
      // same expression a plain `name = element` assignment would get, so run
      // the same annotation validation on it (per-element caret points at the
      // offending element). Elements whose type cannot be inferred — calls,
      // subscripts, un-annotated names — are skipped, exactly like the plain
      // assign path; there is no runtime re-check there either.
      if (hasAnn && multi.value != nullptr && multi.value->type == ExprType_List && i < multi.value->expr.List.len) {
        ValidateTypeAnnotation(name, static_cast<size_t>(symIdx), multi.value->expr.List.values[i],
                               CurrentCode().varAnnotations[symIdx]);
      }
      InstCall store = {
        .inst = instType, .offset = symIdx, .lineno = lineno, .colStart = stmt->columnStart, .colLen = stmtColLen};
      NoteModuleFuncRebind(name);
      AddInstruction(store);
      lastInst_ = store;
    } else if (target->type == ExprType_Subscript) {
      // arr[index] = list[i]
      CallExprHandler(target->expr.Subscript.entity);
      CallExprHandler(target->expr.Subscript.index);
      InstCall storeSub = {.inst = Inst_StoreSubscript,
                           .offset = 0,
                           .lineno = lineno,
                           .colStart = stmt->columnStart,
                           .colLen = stmtColLen};
      AddInstruction(storeSub);
      lastInst_ = storeSub;
    } else if (target->type == ExprType_Attribute) {
      // obj.attr = list[i]
      const auto &maEntity = target->expr.Attribute.entity;
      CallExprHandler(maEntity);
      if (target->expr.Attribute.attribute->type == ExprType_Name) {
        const auto &attrName = *target->expr.Attribute.attribute->expr.Name.identifier;
        ssize_t attrIndex = AddSymbol(attrName);
        if (maEntity->type == ExprType_Name && *maEntity->expr.Name.identifier == "this") {
          {
            size_t _classIdx = CurrentCode().parentClassCodeIndex;
            if (_classIdx > 0 && _classIdx < codes_.size() && codes_[_classIdx].type == CodeClass) {
              auto _flatIter = codes_[_classIdx].attrNameToFlatIndex.find(attrName);
              if (_flatIter != codes_[_classIdx].attrNameToFlatIndex.end()) {
                codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                        _flatIter->second);
              } else {
                // attrNameToFlatIndex not yet populated (filled after all
                // methods at line 2591-2592). Use symbol pool index instead.
                ssize_t _flatPoolIdx = FindStringPoolIndex(symbolPool(_classIdx), attrName);
                if (_flatPoolIdx != -1) {
                  codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                          static_cast<size_t>(_flatPoolIdx));
                }
              }
            }
          }
          MarkClassAttrRef(attrName);
        }
        InstCall storeAttr = {.inst = Inst_StoreAttr,
                              .offset = attrIndex,
                              .lineno = lineno,
                              .colStart = stmt->columnStart,
                              .colLen = stmtColLen};
        AddInstruction(storeAttr);
        lastInst_ = storeAttr;
      } else {
        LOG_E << "Attribute name must be a Name expression in multi-assign";
        exit(EXIT_FAILURE);
      }
    } else {
      LOG_E << "Invalid target type in multi-assign: " << ToString(target);
      exit(EXIT_FAILURE);
    }
  }

  return true;
}

bool Compiler::CompileAugAssign(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_AugAssign) {
    return false;
  }

  const auto &target = stmt->stmt.AugAssign.target;
  const auto op = stmt->stmt.AugAssign.op;
  const auto &value = stmt->stmt.AugAssign.value;
  const auto lineno = stmt->lineStart;
  int targetColLen = target->columnEnd - target->columnStart;
  if (targetColLen < 1) {
    targetColLen = 1;
  }

  // Load current value of target
  CallExprHandler(target);

  // Load RHS value
  CallExprHandler(value);

  // Apply binary operation
  switch (op) {
    case OpId_Add: {
      InstCall call = {
        .inst = Inst_BinaryAdd, .offset = 0, .lineno = lineno, .colStart = target->columnStart, .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_Sub: {
      InstCall call = {
        .inst = Inst_BinarySub, .offset = 0, .lineno = lineno, .colStart = target->columnStart, .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_Mul: {
      InstCall call = {
        .inst = Inst_BinaryMul, .offset = 0, .lineno = lineno, .colStart = target->columnStart, .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_Div: {
      InstCall call = {
        .inst = Inst_BinaryDiv, .offset = 0, .lineno = lineno, .colStart = target->columnStart, .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_Mod: {
      InstCall call = {
        .inst = Inst_BinaryMod, .offset = 0, .lineno = lineno, .colStart = target->columnStart, .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_BitwiseAnd: {
      InstCall call = {.inst = Inst_BinaryBitwiseAnd,
                       .offset = 0,
                       .lineno = lineno,
                       .colStart = target->columnStart,
                       .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_BitwiseOr: {
      InstCall call = {.inst = Inst_BinaryBitwiseOr,
                       .offset = 0,
                       .lineno = lineno,
                       .colStart = target->columnStart,
                       .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_BitwiseXor: {
      InstCall call = {.inst = Inst_BinaryBitwiseXor,
                       .offset = 0,
                       .lineno = lineno,
                       .colStart = target->columnStart,
                       .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_ShiftLeft: {
      InstCall call = {.inst = Inst_BinaryShiftLeft,
                       .offset = 0,
                       .lineno = lineno,
                       .colStart = target->columnStart,
                       .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_ShiftRight: {
      InstCall call = {.inst = Inst_BinaryShiftRight,
                       .offset = 0,
                       .lineno = lineno,
                       .colStart = target->columnStart,
                       .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    default: {
      LOG_E << "Unsupported augmented assignment operator: " << op;
      return false;
    }
  }

  // Store result back to target
  if (target->type == ExprType_Name) {
    const auto &name = *target->expr.Name.identifier;

    // Handle 'extern'-declared names -- store to nearest enclosing scope
    if (externDeclaredNames_.count(name)) {
      EmitExternStore(name, lineno, target->columnStart, targetColLen);
    } else {
      // Assignment to an outer-scope name without `extern` creates a new
      // local (spec 6.7) -- augmented assignment behaves like plain assign.
      // A real local (e.g. a for-in element shadowing the attribute, spec
      // 5.2.2) keeps the augmented assignment on the local slot even when
      // an earlier member read registered the name in classAttrRefs_.
      if (!classAttrRefs_.empty() && classAttrRefs_.back().count(name) > 0 &&
          CurrentCode().localDeclNames.count(name) == 0) {
        // Class attribute augmented assignment: this.attr op= val
        // The read path (CallExprHandler) already resolved via CompileName
        // scope chain -> LoadLocal(this) + LoadAttr(name). Write back via StoreAttr.
        ssize_t thisIndex = FindSymbolIndex("this");
        if (thisIndex != -1) {
          InstCall loadThis = {.inst = Inst_LoadLocal,
                               .offset = thisIndex,
                               .lineno = lineno,
                               .colStart = target->columnStart,
                               .colLen = targetColLen};
          AddInstruction(loadThis);
          ssize_t attrIndex = AddSymbol(name);
          {
            size_t _classIdx = CurrentCode().parentClassCodeIndex;
            if (_classIdx > 0 && _classIdx < codes_.size() && codes_[_classIdx].type == CodeClass) {
              auto _flatIter = codes_[_classIdx].attrNameToFlatIndex.find(name);
              if (_flatIter != codes_[_classIdx].attrNameToFlatIndex.end()) {
                codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                        _flatIter->second);
              }
            }
          }
          InstCall storeAttr = {.inst = Inst_StoreAttr,
                                .offset = attrIndex,
                                .lineno = lineno,
                                .colStart = target->columnStart,
                                .colLen = targetColLen};
          AddInstruction(storeAttr);
          LOG_D << "class attr augassign via this." << name;
        } else {
          // Fallback: no 'this' available -- treat as local
          auto index = FindSymbolIndex(name);
          if (index == -1) {
            index = AddSymbol(name);
            CurrentCode().localDeclNames.insert(name);
            NoteModuleFuncRebind(name);
          }
          InstCall storeLocal = {.inst = UseDictAccess() ? Inst_StoreName : Inst_StoreLocal,
                                 .offset = index,
                                 .lineno = lineno,
                                 .colStart = target->columnStart,
                                 .colLen = targetColLen};
          AddInstruction(storeLocal);
        }
      } else {
        // Simple variable: StoreName (dict) or StoreLocal
        auto index = FindSymbolIndex(name);
        if (index == -1) {
          // Create new local variable
          if (CurrentCode().type == CodeFunction && OuterNameWasRead(name)) {
            ReportError(parser_->filename(), lineno, target->columnStart, targetColLen,
                        "augmented assignment to '" + name + "' creates a local, but an outer '" + name +
                          "' was read; declare 'extern " + name + "' to write the outer variable (spec 6.7)");
            exit(EXIT_FAILURE);
          }
          index = AddSymbol(name);
          CurrentCode().localDeclNames.insert(name);
          NoteModuleFuncRebind(name);
          // If a prior CompileName read (for the augassign load path) marked
          // this name as an outer scope symbol via PropagateFreeVar, clear that
          // flag so subsequent reads find the newly-created local instead.
          auto &idxMap = outerScopeSymbolIndex_.back();
          if (idxMap.count(name) > 0) {
            idxMap.erase(name);
          }
          InstCall storeLocal = {.inst = UseDictAccess() ? Inst_StoreName : Inst_StoreLocal,
                                 .offset = index,
                                 .lineno = lineno,
                                 .colStart = target->columnStart,
                                 .colLen = targetColLen};
          LOG_D << "augassign store (new local): " << name << ", index: " << storeLocal.offset
                << (UseDictAccess() ? " (dict)" : "");
          AddInstruction(storeLocal);
        } else {
          // A const binding rejects augmented assignment too (spec 3.4).
          if (IsSymbolConst(CurrentCodeIndex(), index)) {
            ReportError(parser_->filename(), lineno, target->columnStart, targetColLen,
                        "cannot assign to constant '" + name + "'");
            exit(EXIT_FAILURE);
          }
          InstCall storeLocal = {.inst = UseDictAccess() ? Inst_StoreName : Inst_StoreLocal,
                                 .offset = index,
                                 .lineno = lineno,
                                 .colStart = target->columnStart,
                                 .colLen = targetColLen};
          LOG_D << "augassign store: " << name << ", index: " << storeLocal.offset
                << (UseDictAccess() ? " (dict)" : "");
          NoteModuleFuncRebind(name);
          AddInstruction(storeLocal);
        }
      }
    }
  } else if (target->type == ExprType_Attribute) {
    // Attribute: StoreAttr (need object on stack)
    const auto &obj = target->expr.Attribute.entity;
    const auto &attr = target->expr.Attribute.attribute;
    // Object should be loaded again for StoreAttr
    CallExprHandler(obj);
    if (attr->type == ExprType_Name) {
      const auto &attrName = *attr->expr.Name.identifier;
      ssize_t attrIndex = AddSymbol(attrName);
      if (obj->type == ExprType_Name && *obj->expr.Name.identifier == "this") {
        {
          size_t _classIdx = CurrentCode().parentClassCodeIndex;
          if (_classIdx > 0 && _classIdx < codes_.size() && codes_[_classIdx].type == CodeClass) {
            auto _flatIter = codes_[_classIdx].attrNameToFlatIndex.find(attrName);
            if (_flatIter != codes_[_classIdx].attrNameToFlatIndex.end()) {
              codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                      _flatIter->second);
            }
          }
        }
        MarkClassAttrRef(attrName);
      }
      InstCall storeAttr = {.inst = Inst_StoreAttr,
                            .offset = attrIndex,
                            .lineno = lineno,
                            .colStart = target->columnStart,
                            .colLen = targetColLen};
      AddInstruction(storeAttr);
    } else {
      LOG_E << "Attribute name must be a Name expression";
      return false;
    }
  } else if (target->type == ExprType_Subscript) {
    // Subscript target: arr[i] op= v expands to arr[i] = arr[i] op v
    // (spec 4.6.2/16.6; element store per spec 8.4/10.2). The binary result
    // is on the stack; re-load the entity and index (same evaluation shape
    // as the Attribute branch above, which re-loads its object) and store.
    // Stack order for InstStoreSubscript: [value, entity, index].
    const auto &entity = target->expr.Subscript.entity;
    const auto &index = target->expr.Subscript.index;
    CallExprHandler(entity);
    CallExprHandler(index);
    InstCall storeSubscript = {.inst = Inst_StoreSubscript,
                               .offset = 0,
                               .lineno = lineno,
                               .colStart = target->columnStart,
                               .colLen = targetColLen};
    AddInstruction(storeSubscript);
    LOG_D << "augassign store subscript";
  } else {
    // Target whitelist (Name/Attribute/Subscript, spec 4.6.2) exhausted: a
    // literal ("1 += 2") or call result ("f() += 1") is not a store
    // destination. The load+binary-op instructions for this statement were
    // already emitted above, so silently returning true would run the
    // target's side effects and drop the computed result. Reject at compile
    // time instead, aligned with plain assignment's invalid-target check.
    ReportError(parser_->filename(), lineno, target->columnStart, targetColLen,
                "invalid augmented-assignment target");
    exit(EXIT_FAILURE);
  }

  return true;
}

bool Compiler::CompileReturn(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Return) {
    return false;
  }
  // Handle return value. The expression is evaluated WHILE the enclosing try
  // handlers are still active so that exceptions thrown by a yielding native
  // call (e.g. `return socket.dnsResolve(bad_host)` whose resume throws
  // DnsError) are caught by the surrounding try/catch. Popping handlers before
  // the expression would leave the throw unhandled (regression surfaced when
  // tryDepth_ was widened to handlerCount in commit ecc1c650).
  const auto &returnVal = stmt->stmt.Return.value;
  const auto lineno = stmt->lineStart;
  // Evaluate the return expression WHILE the enclosing try handlers are still
  // active so that exceptions thrown by a yielding native call (e.g.
  // `return socket.dnsResolve(bad_host)` whose resume throws DnsError) are
  // caught by the surrounding try/catch. Popping handlers before the
  // expression would leave the throw unhandled (regression surfaced when
  // tryDepth_ was widened to handlerCount in commit ecc1c650).
  const size_t exprStartIndex = CurrentCode().insts.size();
  if (returnVal != nullptr) {
    CallExprHandler(returnVal);
  }
  // If the expression compiled to exactly one LoadLocal, defer that load to
  // after the finally copies below: a finally body may mutate the local, and
  // the function must return the mutated value (finally runs last).
  // Computed expressions stay fixed on the stack -- re-evaluating them after
  // finally could double their side effects. Only deferred when some
  // enclosing try actually has a finally to run.
  auto &insts = CurrentCode().insts;
  bool anyFinallyToRun = false;
  for (auto it = enclosingTries_.rbegin(); it != enclosingTries_.rend(); ++it) {
    if (it->hasFinally && it->activeHandlers > 0) {
      anyFinallyToRun = true;
      break;
    }
  }
  ssize_t deferredLocalIndex = -1;
  if (returnVal != nullptr && anyFinallyToRun && insts.size() == exprStartIndex + 1 &&
      insts[exprStartIndex].inst == Inst_LoadLocal) {
    deferredLocalIndex = insts[exprStartIndex].offset;
    insts.pop_back();
  }
  // Leave every enclosing try, innermost first: pop the handlers that are
  // still live for that try, then inline its finally body so the finally
  // runs on this exit path too. activeHandlers is restored after the copy:
  // later statements of the try body stay lexically reachable (e.g.
  // `if (c) { return ... }` followed by more statements) and their own exits
  // need the full count again. Inside the copy the count is zero, so a
  // return there neither re-inlines this try's finally nor pops its handlers
  // again (a return inside finally overrides the pending one).
  for (auto it = enclosingTries_.rbegin(); it != enclosingTries_.rend(); ++it) {
    const size_t liveHandlers = it->activeHandlers;
    for (size_t i = 0; i < liveHandlers; ++i) {
      AddInstruction(
        {.inst = Inst_TryExit, .offset = 0, .lineno = stmt->lineStart, .colStart = stmt->columnStart, .colLen = 0});
    }
    if (it->hasFinally && liveHandlers > 0) {
      it->activeHandlers = 0;
      const auto &tryStmt = it->tryStmt->stmt.Try;
      for (size_t i = 0; i < tryStmt.finallyLen; ++i) {
        ++finallyBodyDepth_;
        CallStmtHandler(tryStmt.finallyBody[i]);
        --finallyBodyDepth_;
      }
      it->activeHandlers = liveHandlers;
    }
  }
  if (deferredLocalIndex != -1) {
    AddInstruction({.inst = Inst_LoadLocal,
                    .offset = deferredLocalIndex,
                    .lineno = returnVal->lineStart,
                    .colStart = returnVal->columnStart,
                    .colLen = returnVal->columnEnd - returnVal->columnStart});
  }
  // Make return.
  int stmtColLen = stmt->columnEnd - stmt->columnStart;
  if (stmtColLen < 1) {
    stmtColLen = 1;
  }
  InstCall ret = {.inst = Inst_ReturnVal,
                  .offset = (returnVal != nullptr ? 0 : -1),  // offset is 0, means return value.
                                                              // offset is not 0, means return void.
                  .lineno = lineno,
                  .colStart = stmt->columnStart,
                  .colLen = stmtColLen};
  AddInstruction(ret);
  return true;
}

bool Compiler::CompileGraph(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Graph) {
    return false;
  }
  const auto &graphStmt = stmt->stmt.Graph;
  // Graph name.
  ExprConstPtr name = graphStmt.name;
  CHECK_IF_NULL(name);
  CHECK_IF_NULL(name->expr.Name.identifier);
  const auto graphName = *(name->expr.Name.identifier);
  const auto lineno = name->lineStart;
  // Insert graph name into the symbol table.
  auto graphSymIndex = FindGlobalSymbolIndex(graphName);
  if (graphSymIndex == -1) {  // Not used before.
    graphSymIndex = AddGlobalSymbol(graphName);
  }
  LOG_D << "graph name: " << graphName << ", index: " << graphSymIndex;

  int nameColLen = name->columnEnd - name->columnStart;
  if (nameColLen < 1) {
    nameColLen = 1;
  }
  InstCall defineGraph = {.inst = Inst_DefineGraph,
                          .offset = static_cast<ssize_t>(codes().size()),
                          .lineno = lineno,
                          .colStart = name->columnStart,
                          .colLen = nameColLen};
  AddInstruction(defineGraph);
  Code code{.type = CodeGraph, .name = graphName};
  code.sourceFile = filename_;
  // Push the graph.
  codeStack_.emplace(codes_.size());
  codes_.emplace_back(std::move(code));
  Code *graphCode = &codes_.back();
  // Graph parameters.
  LOG_D << "graph args len: " << graphStmt.argsLen;
  for (size_t i = 0; i < graphStmt.argsLen; ++i) {
    const auto &argStmt = graphStmt.args[i];
    LOG_D << "graph args[" << i << "]: " << ToString(argStmt);
    std::string argName;
    if (argStmt->type == StmtType_Expr && argStmt->stmt.Expr.value->type == ExprType_Name) {
      argName = *argStmt->stmt.Expr.value->expr.Name.identifier;
      LOG_D << "param: " << argName;
      graphCode->argNames.emplace_back(argName);
      graphCode->argDefaults.emplace_back(Constant());
    } else if (argStmt->type == StmtType_Assign && argStmt->stmt.Assign.target->type == ExprType_Name &&
               argStmt->stmt.Assign.value->type == ExprType_Literal) {
      argName = *argStmt->stmt.Assign.target->expr.Name.identifier;
      const auto &literal = argStmt->stmt.Assign.value->expr.Literal;
      const auto &defaultParam = *literal.value;
      LOG_D << "default param: " << argName << ": " << defaultParam;
      graphCode->argNames.emplace_back(argName);
      graphCode->argDefaults.emplace_back(Constant());
    } else {
      ReportError(parser_->filename(), lineno, name->columnStart, "invalid graph parameters.");
      exit(EXIT_FAILURE);
    }
    // Add graph arguments name at the front of symbol pool.
    auto index = FindSymbolIndex(argName);
    if (index == -1) {  // Not used before.
      LOG_D << "arg name: " << argName << ", offset: " << graphCode->symbols.size();
      index = AddSymbol(argName);
      graphCode->localDeclNames.insert(argName);
    } else {
      ReportError(parser_->filename(), lineno, name->columnStart,
                  "invalid graph parameter[" + std::to_string(i) + "]: " + argName + ", already defined before.");
      exit(EXIT_FAILURE);
    }
    graphCode->argIndexes.emplace_back(index);
  }

  // Graph body.
  LOG_D << "graph body len: " << graphStmt.len;
  lastInst_ = {.inst = Inst_End, .offset = 0, .lineno = 0, .colStart = 0, .colLen = 0};
  // Top-level-statement-based check (see CompileFunction): a return buried in
  // an if/while body is not a graph-wide exit.
  bool graphEndsWithReturn = false;
  for (size_t i = 0; i < graphStmt.len; ++i) {
    const auto &stmt = graphStmt.body[i];
    graphEndsWithReturn = (stmt->type == StmtType_Return);
    CallStmtHandler(stmt);
    LOG_D << "graph body[" << i << "]: " << ToString(stmt);
  }
  // Make extra return if no explicit return.
  if (!graphEndsWithReturn) {
    InstCall ret = {.inst = Inst_ReturnVal,
                    .offset = -1,  // offset is not 0, means return void.
                    .lineno = lineno,
                    .colStart = name->columnStart,
                    .colLen = nameColLen};
    AddInstruction(ret);
  }
  codeStack_.pop();

  // Store the graph with name.
  InstCall storeGraph = {.inst = Inst_StoreGlobal,
                         .offset = graphSymIndex,
                         .lineno = lineno,
                         .colStart = name->columnStart,
                         .colLen = nameColLen};
  AddInstruction(storeGraph);
  return true;
}

void Compiler::CompileJitCallFunction(const std::string &funcName, ssize_t funcSymIndex, int lineno) {
  InstCall loadFunc = {.inst = Inst_LoadGlobal, .offset = funcSymIndex, .lineno = lineno};
  LOG_D << "function name: " << funcName << ", index: " << loadFunc.offset;
  AddInstruction(loadFunc);

  // Add JIT arguments here.
  const auto argsLen = 0;
  InstCall call = {.inst = Inst_DoCall,
                   .offset = static_cast<ssize_t>(argsLen),  // Set arguments size as offset.
                   .lineno = lineno};
  AddInstruction(call);
}

bool Compiler::CompileFunction(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Function) {
    return false;
  }
  lastInst_ = {};
  const auto &funcStmt = stmt->stmt.Function;
  // Function name. Anonymous function literals (`function(x) {...}`) have a
  // null name and are assigned a synthetic internal name; no symbol is
  // registered and no Store is emitted for them. isAnonymous is the single
  // source of truth (name == nullptr is an invariant of anonymous parsing).
  ExprConstPtr name = funcStmt.name;
  const bool isAnonymous = funcStmt.isAnonymous;
  std::string funcName;
  ssize_t funcSymIndex = -1;
  ssize_t lineno = 0;
  int funcColStart = 0;
  int funcColEnd = 0;
  if (!isAnonymous) {
    CHECK_IF_NULL(name);
    CHECK_IF_NULL(name->expr.Name.identifier);
    funcName = *(name->expr.Name.identifier);
    lineno = name->lineStart;
    funcColStart = name->columnStart;
    funcColEnd = name->columnEnd;
  } else {
    // Synthetic name: codes_.size() is monotonically increasing during
    // compilation, so the name is unique across the module.
    funcName = "__anon_" + std::to_string(codes_.size());
    lineno = stmt->lineStart;
    funcColStart = stmt->columnStart;
    funcColEnd = stmt->columnEnd;
  }

  // Determine if this is a nested function (inside another function/class)
  bool isNestedFunction =
    !singleFunctionMode_ && (CurrentCode().type == CodeFunction || CurrentCode().type == CodeClass);

  if (!singleFunctionMode_) {
    // Insert function name into the symbol table (named functions only).
    if (!isAnonymous) {
      if (isNestedFunction) {
        // Nested function: register in current scope's symbol pool
        funcSymIndex = FindSymbolIndex(funcName);
        if (funcSymIndex == -1) {
          funcSymIndex = AddSymbol(funcName);
          CurrentCode().localDeclNames.insert(funcName);
        }
      } else {
        // Top-level function: register in global symbol table
        funcSymIndex = FindGlobalSymbolIndex(funcName);
        if (funcSymIndex == -1) {  // Not used before.
          funcSymIndex = AddGlobalSymbol(funcName);
        }
      }
      LOG_D << "funcName: " << funcName << ", index: " << funcSymIndex << ", nested: " << isNestedFunction;
    } else {
      LOG_D << "funcName: " << funcName << " (anonymous literal), nested: " << isNestedFunction;
    }

    int nameColLen = funcColEnd - funcColStart;
    if (nameColLen < 1) {
      nameColLen = 1;
    }
    InstCall defineFunc = {.inst = Inst_DefineFunc,
                           .offset = static_cast<ssize_t>(codes().size()),
                           .lineno = lineno,
                           .colStart = funcColStart,
                           .colLen = nameColLen};
    AddInstruction(defineFunc);

    Code code{.type = CodeFunction, .name = funcName};
    code.sourceFile = filename_;
    // Push the function.
    codeStack_.emplace(codes_.size());
    outerScopeSymbolVec_.emplace_back();
    outerScopeSymbolIndex_.emplace_back();
    outerNamesReadStack_.emplace_back();
    classAttrRefs_.emplace_back();
    codes_.emplace_back(std::move(code));
    functionShadowedIntrinsics_.clear();
    if (!isNestedFunction && !isAnonymous) {
      funcNameToCodeIndex_[funcName] = codes_.size() - 1;
    }
  }

  Code *funcCode = &codes_.back();
  if (singleFunctionMode_) {
    funcCode->name.append(funcName);
  }
  // Function parameters.
  LOG_D << "func args len: " << funcStmt.argsLen;
  for (size_t i = 0; i < funcStmt.argsLen; ++i) {
    const auto &argStmt = funcStmt.args[i];
    LOG_D << "func args[" << i << "]: " << ToString(argStmt);
    std::string argName;
    if (argStmt->type == StmtType_Expr && argStmt->stmt.Expr.value->type == ExprType_Name) {
      argName = *argStmt->stmt.Expr.value->expr.Name.identifier;
      LOG_D << "param: " << argName;
      funcCode->argNames.emplace_back(argName);
      funcCode->argDefaults.emplace_back(Constant());
    } else if (argStmt->type == StmtType_Assign && argStmt->stmt.Assign.target->type == ExprType_Name &&
               argStmt->stmt.Assign.value->type == ExprType_Literal) {
      argName = *argStmt->stmt.Assign.target->expr.Name.identifier;
      const auto &literal = argStmt->stmt.Assign.value->expr.Literal;
      const auto &defaultParam = *literal.value;
      LOG_D << "default param: " << argName << ": " << defaultParam;
      Constant defaultValue = {.type = static_cast<ConstType>(literal.kind)};
      // Pre-convert default value at compile time
      switch (literal.kind) {
        case LiteralId_int:
          defaultValue.value.int_ = ParseIntLiteralOrDie(defaultParam, parser_->filename(), argStmt->lineStart,
                                                         argStmt->stmt.Assign.value->columnStart, 1);
          break;
        case LiteralId_float:
          defaultValue.value.float_ = ParseFloatLiteralOrDie(defaultParam, parser_->filename(), argStmt->lineStart,
                                                             argStmt->stmt.Assign.value->columnStart, 1);
          break;
        case LiteralId_bool:
          defaultValue.value.bool_ = (defaultParam == "true");
          break;
        case LiteralId_str:
        case LiteralId_fstr:
          defaultValue.value.str = InternString(defaultParam);
          defaultValue.strLen = defaultParam.size();
          break;
        default:
          defaultValue.value.str = InternString(defaultParam);
          defaultValue.strLen = defaultParam.size();
          break;
      }
      funcCode->argNames.emplace_back(argName);
      funcCode->argDefaults.emplace_back(defaultValue);
    } else {
      ReportError(parser_->filename(), lineno, funcColStart, "invalid function parameters.");
      exit(EXIT_FAILURE);
    }
    // Add function arguments name at the front of symbol pool.
    auto index = FindSymbolIndex(argName);
    if (index == -1) {  // Not used before.
      LOG_D << "arg name: " << argName << ", offset: " << funcCode->symbols.size();
      index = AddSymbol(argName);
      funcCode->localDeclNames.insert(argName);
    } else {
      ReportError(parser_->filename(), lineno, funcColStart,
                  "invalid function parameter[" + std::to_string(i) + "]: " + argName + ", already defined before.");
      exit(EXIT_FAILURE);
    }
    funcCode->argIndexes.emplace_back(index);
  }

  // Return type annotation.
  if (funcStmt.returnType != nullptr) {
    if (funcStmt.returnType->type == ExprType_Name && funcStmt.returnType->expr.Name.identifier != nullptr) {
      funcCode->returnType = *funcStmt.returnType->expr.Name.identifier;
      std::string canonical, guide;
      if (!LegalAnnotationName(funcCode->returnType, canonical, guide)) {
        ReportError(parser_->filename(), funcStmt.returnType->lineStart, funcStmt.returnType->columnStart,
                    AnnotationNameError(funcCode->returnType, guide));
        exit(EXIT_FAILURE);
      }
      LOG_D << "return type: " << funcCode->returnType;
    } else if (funcStmt.returnType->type == ExprType_TypeAnnotated &&
               funcStmt.returnType->expr.TypeAnnotated.baseType != nullptr &&
               funcStmt.returnType->expr.TypeAnnotated.baseType->type == ExprType_Name) {
      funcCode->returnType = *funcStmt.returnType->expr.TypeAnnotated.baseType->expr.Name.identifier;
      std::string canonical, guide;
      if (!LegalAnnotationName(funcCode->returnType, canonical, guide)) {
        ReportError(parser_->filename(), funcStmt.returnType->lineStart, funcStmt.returnType->columnStart,
                    AnnotationNameError(funcCode->returnType, guide));
        exit(EXIT_FAILURE);
      }
      LOG_D << "return type (parameterized): " << funcCode->returnType;
    } else {
      ReportError(parser_->filename(), lineno, funcColStart, "invalid return type annotation.");
      exit(EXIT_FAILURE);
    }
  }

  // Pre-declare all nested function names before compiling body
  // This enables forward references between sibling nested functions
  for (size_t i = 0; i < funcStmt.len; ++i) {
    if (funcStmt.body[i]->type == StmtType_Function) {
      const auto &nestedFunc = funcStmt.body[i]->stmt.Function;
      if (nestedFunc.name != nullptr && nestedFunc.name->expr.Name.identifier != nullptr) {
        const std::string &nestedName = *nestedFunc.name->expr.Name.identifier;
        ssize_t index = FindSymbolIndex(nestedName);
        if (index == -1) {
          index = AddSymbol(nestedName);
          CurrentCode().localDeclNames.insert(nestedName);
          LOG_D << "Pre-declared nested function: " << nestedName << ", index: " << index;
        }
      }
    }
  }

  // Function body -- save and reset extern-declared names for this function scope
  std::unordered_set<std::string> savedExternDeclared = std::move(externDeclaredNames_);
  externDeclaredNames_.clear();
  // Function boundary for exception-handler bookkeeping: tryDepth_ counts
  // handlers pushed by try blocks in the CURRENT frame. A nested/anonymous
  // function compiled inside a try body must not inherit that count, or its
  // `return` would emit TryExit instructions that pop the OUTER frame's
  // handlers at runtime (silently disabling the surrounding try/catch after
  // the first call, e.g. via map()/filter() or a native callback).
  size_t savedTryDepth = tryDepth_;
  tryDepth_ = 0;
  // Same boundary for the enclosing-try stack: a nested/anonymous function's
  // return/break/continue belong to its own frame and must never inline or
  // pop the outer frame's finally bodies/handlers.
  std::vector<EnclosingTry> savedEnclosingTries = std::move(enclosingTries_);
  enclosingTries_.clear();
  LOG_D << "func body len: " << funcStmt.len;
  lastInst_ = {.inst = Inst_End, .offset = 0, .lineno = 0, .colStart = 0, .colLen = 0};
  // Track whether the TOP-LEVEL statement sequence ends with a return
  // statement. A return instruction buried inside an if/while/for/try body is
  // not a function-wide exit: the fall-through path still runs past the last
  // instruction, so the implicit void return must be appended (SPEC 5.4.6:
  // fall-through yields void). Peeking at the instruction stream instead of
  // the statement structure skipped the append in exactly those cases and the
  // caller hit "stack is empty" on the fall-through path.
  bool bodyEndsWithReturn = false;
  for (size_t i = 0; i < funcStmt.len; ++i) {
    const auto &stmt = funcStmt.body[i];
    bodyEndsWithReturn = (stmt->type == StmtType_Return);
    CallStmtHandler(stmt);
    LOG_D << "func body[" << i << "]: " << ToString(stmt);
  }
  // Restore outer scope's extern declarations and try depth
  externDeclaredNames_ = std::move(savedExternDeclared);
  tryDepth_ = savedTryDepth;
  enclosingTries_ = std::move(savedEnclosingTries);
  // Make extra return if no explicit return at the top level.
  if (!bodyEndsWithReturn) {
    int funcRetColLen = funcColEnd - funcColStart;
    if (funcRetColLen < 1) {
      funcRetColLen = 1;
    }
    InstCall ret = {.inst = Inst_ReturnVal,
                    .offset = -1,  // offset is not 0, means return void.
                    .lineno = lineno,
                    .colStart = funcColStart,
                    .colLen = funcRetColLen};
    AddInstruction(ret);
  }

  if (!singleFunctionMode_) {
    // Snapshot free variables for this function
    codes_[codeStack_.top()].freeVarNames = std::move(CurrentOuterScopeSymbols());
    outerScopeSymbolVec_.pop_back();
    outerScopeSymbolIndex_.pop_back();
    outerNamesReadStack_.pop_back();
    classAttrRefs_.pop_back();
    codeStack_.pop();

    // Pattern: "return function Name(){}" -- the parser splits it into
    // Return(null) + Function(Name) siblings; CallStmtHandler authorizes the
    // reorder via returnSplitPair_ (AST adjacency). A blind instruction-
    // stream check here also matched a void return buried inside an if body
    // followed by an unrelated function definition, swapping the stream
    // under that guard's jump target and turning the guard's false branch
    // into the return itself (silent module exit).
    auto &insts = CurrentCode().insts;
    bool isReturnValue = returnSplitPair_ && insts.size() >= 2 &&
                         insts[insts.size() - 2].inst == Inst_ReturnVal && insts[insts.size() - 2].offset != 0;
    if (isReturnValue) {
      // Swap: DefineFunc (inst[-1]) must come BEFORE ReturnVal (inst[-2])
      auto defineInst = insts.back();             // DefineFunc
      auto returnInst = insts[insts.size() - 2];  // ReturnVal -1
      returnInst.offset = 0;                      // Patch: void return -> value return
      insts[insts.size() - 2] = defineInst;       // DefineFunc moves to inst[-2]
      insts.back() = returnInst;                  // ReturnVal(0) moves to inst[-1]
      // No Store needed -- the function value stays on stack for ReturnVal.
      // Remap jumps that target the two swapped slots so enclosing guards
      // keep their meaning: a target on the void return (now the last
      // instruction) means "execute the return"; a target on DefineFunc
      // (CompileIf's "skip the return" patch) must now skip the value
      // return and land past it.
      const size_t rvIndex = insts.size() - 2;
      const size_t dfIndex = insts.size() - 1;
      for (auto &jmp : insts) {
        if (jmp.inst == Inst_Jump || jmp.inst == Inst_JumpTrue || jmp.inst == Inst_JumpFalse) {
          if (static_cast<size_t>(jmp.offset) == dfIndex) {
            jmp.offset = static_cast<ssize_t>(insts.size());
          } else if (static_cast<size_t>(jmp.offset) == rvIndex) {
            jmp.offset = static_cast<ssize_t>(dfIndex);
          }
        }
      }
    } else if (isAnonymous) {
      // Anonymous function literal: the function value is a normal expression
      // result and must stay on the stack (assignment, call, argument passing).
      // No symbol was registered and no Store is emitted.
    } else {
      // Store the function with name.
      // For nested functions: StoreLocal (to parent scope)
      // For top-level functions: StoreGlobal (to module scope)
      int funcStoreColLen = funcColEnd - funcColStart;
      if (funcStoreColLen < 1) {
        funcStoreColLen = 1;
      }
      InstCall storeFunc = {.inst = isNestedFunction ? Inst_StoreLocal : Inst_StoreGlobal,
                            .offset = funcSymIndex,
                            .lineno = lineno,
                            .colStart = funcColStart,
                            .colLen = funcStoreColLen};
      AddInstruction(storeFunc);
    }
  }
  return true;
}

bool Compiler::CompileAnonFunc(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_AnonFunc) {
    return false;
  }
  StmtConstPtr funcStmt = expr->expr.AnonFunc.func;
  CHECK_IF_NULL(funcStmt);
  // Delegate to the function compiler; isAnonymous=true means the resulting
  // function slot is left on the stack with no symbol registration / Store.
  return CompileFunction(funcStmt);
}

bool Compiler::CompileClass(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Class) {
    return false;
  }
  const auto &classStmt = stmt->stmt.Class;

  // Class name
  ExprConstPtr name = classStmt.name;
  CHECK_IF_NULL(name);
  CHECK_IF_NULL(name->expr.Name.identifier);
  const auto className = *(name->expr.Name.identifier);
  const auto lineno = name->lineStart;

  // Determine if this is a nested class (inside another class code)
  bool isNestedClass = (CurrentCode().type == CodeClass);

  // Insert class name into symbol table
  // For nested classes: use parent class's symbol pool (lexical scope)
  // For top-level classes: use global symbol pool (module level)
  ssize_t classSymIndex = -1;
  if (isNestedClass) {
    // Nested class: register in parent class's symbol pool
    classSymIndex = FindSymbolIndex(className);
    if (classSymIndex == -1) {
      classSymIndex = AddSymbol(className);
    }
  } else {
    // Top-level class: register in global symbol table
    classSymIndex = FindGlobalSymbolIndex(className);
    if (classSymIndex == -1) {
      classSymIndex = AddGlobalSymbol(className);
    }
  }
  declaredClasses_.insert(className);  // Track class definition
  LOG_D << "className: " << className << ", index: " << classSymIndex << ", nested: " << isNestedClass;

  // Create class code entry (stores method definitions)
  int nameColLen = name->columnEnd - name->columnStart;
  if (nameColLen < 1) {
    nameColLen = 1;
  }
  InstCall defineClass = {.inst = Inst_DefineClass,
                          .offset = static_cast<ssize_t>(codes().size()),
                          .lineno = lineno,
                          .colStart = name->columnStart,
                          .colLen = nameColLen};
  AddInstruction(defineClass);

  // Immediately store the class slot before processing methods
  // For nested classes: StoreLocal (to parent class scope)
  // For top-level classes: StoreGlobal (to module scope)
  if (isNestedClass) {
    InstCall storeClassEarly = {.inst = Inst_StoreLocal,
                                .offset = classSymIndex,
                                .lineno = lineno,
                                .colStart = name->columnStart,
                                .colLen = nameColLen};
    AddInstruction(storeClassEarly);
  } else {
    InstCall storeClassEarly = {.inst = Inst_StoreGlobal,
                                .offset = classSymIndex,
                                .lineno = lineno,
                                .colStart = name->columnStart,
                                .colLen = nameColLen};
    AddInstruction(storeClassEarly);
  }

  size_t classCodeIndex = codes_.size();  // Save the index before pushing
  Code classCode{.type = CodeClass, .name = className};
  classCode.sourceFile = filename_;

  // Handle inheritance: check base classes
  ExprConstPtr bases = classStmt.bases;

  // Store all base class names for multiple inheritance
  if (bases != nullptr && bases->type == ExprType_List && bases->expr.List.len > 0) {
    const auto &baseList = bases->expr.List;
    for (size_t i = 0; i < baseList.len; ++i) {
      ExprConstPtr baseExpr = baseList.values[i];
      if (baseExpr != nullptr && baseExpr->type == ExprType_Name) {
        classCode.baseClassNames.emplace_back(*baseExpr->expr.Name.identifier);
        LOG_D << "Child class '" << className << "' inherits from '" << *baseExpr->expr.Name.identifier << "'";
      }
    }
  }

  codeStack_.emplace(codes_.size());
  outerScopeSymbolVec_.emplace_back();
  outerScopeSymbolIndex_.emplace_back();
  outerNamesReadStack_.emplace_back();
  classAttrRefs_.emplace_back();
  codes_.emplace_back(std::move(classCode));

  // Process class body - methods and attributes
  LOG_D << "class body len: " << classStmt.len;

  // Collect class attributes (assignment statements like x = 0)
  std::vector<std::pair<std::string, ExprConstPtr>> classAttrs;

  // Collect nested class names for later processing
  std::vector<std::string> nestedClassNames;

  // Handle inheritance: copy base class attributes and nested classes first
  // sameModuleAttrSource: attrName -> (parent class code index in codes_,
  // parent symbol index). Recorded for same-module inherited attributes whose
  // default is nullptr -- i.e. the parent itself inherited them cross-module
  // and their initializer lives as an instruction segment in the parent's
  // class bytecode (see the segment copy in the init-instruction emission).
  std::unordered_map<std::string, std::pair<size_t, size_t>> sameModuleAttrSource;
  if (bases != nullptr && bases->type == ExprType_List) {
    const auto &baseList = bases->expr.List;
    for (size_t i = 0; i < baseList.len; ++i) {
      ExprConstPtr baseExpr = baseList.values[i];
      if (baseExpr != nullptr && baseExpr->type == ExprType_Name) {
        const auto &baseName = *baseExpr->expr.Name.identifier;
        LOG_D << "Inheritance from: " << baseName;

        // Check if base class was already compiled
        auto baseInfoIt = classInfos_.find(baseName);
        if (baseInfoIt != classInfos_.end()) {
          const auto &baseInfo = baseInfoIt->second;

          // Native classes carry no compiler Code entry (classCodeIndex sentinel);
          // their ClassInfo has attrNames without attrDefaults, so the copy loops
          // below would index an empty vector. Inheritance from native classes is
          // unsupported (SPEC sec.7.11) -- reject with a guiding compile error.
          if (baseInfo.classCodeIndex == static_cast<size_t>(-1)) {
            ReportError(parser_->filename(), lineno, name->columnStart, nameColLen,
                        "class '" + className + "' cannot inherit native class '" + baseName + "' (not supported yet)");
            exit(EXIT_FAILURE);
          }

          // Copy base class attributes and defaults (symbol order preserved)
          for (size_t j = 0; j < baseInfo.attrNames.size(); ++j) {
            const auto &attrName = baseInfo.attrNames[j];
            const auto &attrDefault = baseInfo.attrDefaults[j];
            AddSymbolTo(classCodeIndex, attrName);
            classAttrs.emplace_back(attrName, attrDefault);
            // A nullptr default here means the parent itself inherited the
            // attribute cross-module: its non-literal initializer lives as an
            // instruction segment in the parent's class bytecode (copied there
            // when the parent compiled). Record the source so the segment copy
            // below can carry it into this class too -- otherwise a same-module
            // grandchild of a cross-module base drops void/list defaults.
            if (attrDefault == nullptr) {
              auto parentSymIt = codes_[baseInfo.classCodeIndex].symbolIndex.find(attrName);
              if (parentSymIt != codes_[baseInfo.classCodeIndex].symbolIndex.end()) {
                sameModuleAttrSource[attrName] = {baseInfo.classCodeIndex, static_cast<size_t>(parentSymIt->second)};
              }
            }
            LOG_D << "Inherited attribute: " << attrName << " (with default: " << (attrDefault ? "yes" : "no") << ")";
          }

          // Copy base class nested class names to derived class symbol pool
          // This allows inherited methods to find nested classes via symbol lookup
          for (const auto &nestedName : baseInfo.nestedClassNames) {
            ssize_t existingIndex = FindStringPoolIndex(symbolPool(classCodeIndex), nestedName);
            if (existingIndex == -1) {
              AddSymbolTo(classCodeIndex, nestedName);
              declaredClasses_.insert(nestedName);        // Track nested class as known
              nestedClassNames.emplace_back(nestedName);  // Add to nested class list for ClassInfo
              LOG_D << "Inherited nested class: " << nestedName << " from " << baseName;
            }
          }

          // Propagate inherited method and attribute names from parent's code entry
          // so they are available during method body compilation (forward ref support).
          size_t parentCodeIdx = baseInfo.classCodeIndex;
          if (parentCodeIdx < codes_.size() && codes_[parentCodeIdx].type == CodeClass) {
            for (const auto &mn : codes_[parentCodeIdx].classMethodNames) {
              codes_[classCodeIndex].classMethodNames.insert(mn);
            }
            for (const auto &an : codes_[parentCodeIdx].classAttrNames) {
              codes_[classCodeIndex].classAttrNames.insert(an);
            }
          }
        }
      }
    }
  }

  // Handle cross-module base classes (defined in imported modules)
  std::vector<std::pair<std::string, size_t>> crossModuleBases;  // (moduleName, classCodeIndex)
  if (!codes_[classCodeIndex].baseClassNames.empty()) {
    for (const auto &baseName : codes_[classCodeIndex].baseClassNames) {
      if (classInfos_.count(baseName) > 0) {
        continue;
      }  // Already handled in same-module block above
      // The inheritance site names the base by its local binding, which may
      // be an import alias (import lib.Renamed as Base). Translate to the
      // defining class name before searching module class-name sets.
      std::string lookupName = baseName;
      auto aliasIter = aliasToClass_.find(baseName);
      if (aliasIter != aliasToClass_.end()) {
        lookupName = aliasIter->second;
      }
      for (auto &[modName, modCodes] : sharedModuleData_->codes) {
        auto modInfoIter = sharedModuleData_->infos.find(modName);
        if (modInfoIter == sharedModuleData_->infos.end()) {
          continue;
        }
        if (modInfoIter->second.classNames.count(lookupName) == 0) {
          continue;
        }
        for (size_t ci = 0; ci < modCodes.size(); ++ci) {
          if (modCodes[ci].type == CodeClass && modCodes[ci].name == lookupName) {
            crossModuleBases.emplace_back(modName, ci);
            codes_[classCodeIndex].crossModuleBaseClasses.emplace_back(modName, ci);
            LOG_D << "Cross-module inheritance: '" << className << "' inherits from '" << lookupName << "' in module '"
                  << modName << "' (code index " << ci << ")";
            break;
          }
        }
      }
    }
  }

  // Import attribute names from cross-module parents into child's symbol pool
  // crossModuleAttrSource: attrName -> (index into crossModuleBases, parent symbol index).
  // Recorded on first introduction so attribute initializers can be copied from
  // the parent's class code later (see the non-literal default emission below).
  std::unordered_map<std::string, std::pair<size_t, size_t>> crossModuleAttrSource;
  for (size_t cmbIdx = 0; cmbIdx < crossModuleBases.size(); ++cmbIdx) {
    const auto &cmb = crossModuleBases[cmbIdx];
    const auto &modCodes = sharedModuleData_->codes[cmb.first];
    const auto &parentCode = modCodes[cmb.second];
    const auto &parentClassName = parentCode.name;
    for (size_t si = 0; si < parentCode.symbols.size(); ++si) {
      const auto &sym = parentCode.symbols[si];
      if (parentCode.classMethodNames.count(sym) > 0) {
        continue;
      }  // Skip methods
      // Skip if already in child's symbol pool
      if (FindStringPoolIndex(symbolPool(classCodeIndex), sym) != -1) {
        continue;
      }
      AddSymbolTo(classCodeIndex, sym);
      classAttrs.emplace_back(sym, nullptr);
      codes_[classCodeIndex].classAttrNames.insert(sym);
      crossModuleAttrSource[sym] = {cmbIdx, si};
      LOG_D << "Cross-module inherited attribute: " << sym << " from " << cmb.first << "." << parentClassName;
    }
  }

  // First pass: identify nested classes (don't compile yet)
  for (size_t i = 0; i < classStmt.len; ++i) {
    StmtConstPtr child = classStmt.body[i];
    if (child != nullptr && child->type == StmtType_Class) {
      const auto &nestedStmt = child->stmt.Class;
      nestedClassNames.emplace_back(*(nestedStmt.name->expr.Name.identifier));
    }
  }

  // Second pass: add attributes to symbols first (so initializer args match attribute order).
  // This runs BEFORE nested classes and methods compile so that the class's attribute
  // table (classAttrs) is complete when member methods -- including nested-class
  // methods constructing the enclosing class -- resolve Class(...) initializers.
  for (size_t i = 0; i < classStmt.len; ++i) {
    StmtConstPtr child = classStmt.body[i];
    if (child == nullptr) {
      continue;
    }
    LOG_D << "class body[" << i << "]: " << ToString(child);

    // Skip nested classes (compiled in the third pass below)
    if (child->type == StmtType_Class) {
      continue;
    }

    // Attributes are Assignment statements (x = 0) or ExprStmt (x for no default)
    // Class attributes: collect into symbols and constants, no execution instructions
    // Important: constants[i] must correspond to symbols[i] (use empty placeholder for no default)
    // IMPORTANT: Use classCodeIndex directly to ensure symbols are added to class code, not module code
    if (child->type == StmtType_Assign) {
      const auto &assignStmt = child->stmt.Assign;
      if (assignStmt.target->type == ExprType_Name) {
        const auto &attrName = *assignStmt.target->expr.Name.identifier;

        // Add attribute name to symbols (use classCodeIndex directly)
        AddSymbolTo(classCodeIndex, attrName);

        // Add to classAttrs for tracking
        classAttrs.emplace_back(attrName, assignStmt.value);
        codes_[classCodeIndex].classAttrNames.insert(attrName);

        // Add constant placeholder (empty if no default, actual value if has default)
        if (assignStmt.value != nullptr) {
          // Compile default value to constant later
          LOG_D << "Class attribute: " << attrName << " with default value";
        } else {
          LOG_D << "Class attribute: " << attrName << " (no default, assign stmt)";
        }
      }
    } else if (child->type == StmtType_Expr) {
      // Attribute without default value: just a name (e.g., "email")
      const auto &exprStmt = child->stmt.Expr;
      if (exprStmt.value != nullptr && exprStmt.value->type == ExprType_Name) {
        const auto &attrName = *exprStmt.value->expr.Name.identifier;

        // Add attribute name to symbols (use classCodeIndex directly)
        AddSymbolTo(classCodeIndex, attrName);

        // No default value
        classAttrs.emplace_back(attrName, nullptr);
        codes_[classCodeIndex].classAttrNames.insert(attrName);
        LOG_D << "Class attribute: " << attrName << " (no default, expr stmt)";
      }
    }

    // (Methods are handled in separate passes below)
  }

  // Register a preliminary ClassInfo before nested classes and method bodies
  // compile. CompileCall's initializer paths read classInfos_ for the attribute
  // table; without this entry the in-flight class resolves to an empty ClassInfo
  // and self-construction (spec 7.5.7 priority #2, 7.2.3) fails with misleading
  // "too many arguments ... (max: 0)" / "symbol ... not found" errors. Attribute
  // defaults reference AST literals, and the sequential-initializer path falls
  // back to compiling them when class constants are not built yet. The full
  // registration at the end of this function overwrites this entry with the
  // same data.
  ClassInfo preliminaryInfo;
  // Fill the attribute table in declaration order. An attribute re-declared in
  // the same class body (typically an override of an inherited one) keeps its
  // first binding position but takes the latest declared initializer, so
  // duplicate entries never shift positional binding or keyword-argument
  // mapping (attrNames also backs Code::argNames for the runtime kw-arg path).
  std::unordered_map<std::string, size_t> infoAttrIndex;
  auto fillInfoAttrs = [&classAttrs, &infoAttrIndex](ClassInfo &dst) {
    dst.attrNames.clear();
    dst.attrDefaults.clear();
    dst.attrPrivate.clear();
    infoAttrIndex.clear();
    for (const auto &attr : classAttrs) {
      auto iter = infoAttrIndex.find(attr.first);
      if (iter != infoAttrIndex.end()) {
        dst.attrDefaults[iter->second] = attr.second;
        dst.attrPrivate[iter->second] = !attr.first.empty() && attr.first[0] == '_';
        continue;
      }
      infoAttrIndex[attr.first] = dst.attrNames.size();
      dst.attrNames.emplace_back(attr.first);
      dst.attrDefaults.emplace_back(attr.second);
      dst.attrPrivate.emplace_back(!attr.first.empty() && attr.first[0] == '_');
    }
  };
  fillInfoAttrs(preliminaryInfo);
  preliminaryInfo.baseClassNames = codes_[classCodeIndex].baseClassNames;
  preliminaryInfo.nestedClassNames = nestedClassNames;
  preliminaryInfo.classCodeIndex = classCodeIndex;
  classInfos_[className] = preliminaryInfo;

  // Pre-register nested class names to parent class symbol pool
  // This allows methods to find nested classes in scope chain
  for (const auto &nestedName : nestedClassNames) {
    ssize_t nestedSymIndex = FindStringPoolIndex(symbolPool(classCodeIndex), nestedName);
    if (nestedSymIndex == -1) {
      AddSymbolTo(classCodeIndex, nestedName);
      declaredClasses_.insert(nestedName);  // Track nested class definition
      LOG_D << "Pre-register nested class: " << nestedName << " in parent class symbols";
    }
  }

  // Third pass: compile nested classes BEFORE methods
  // This ensures nested class slots are stored before method closure is captured
  for (size_t i = 0; i < classStmt.len; ++i) {
    StmtConstPtr child = classStmt.body[i];
    if (child != nullptr && child->type == StmtType_Class) {
      // Compile nested class within parent class code (lexical scope)
      // This generates Inst_DefineClass + Inst_StoreLocal
      CompileClass(child);
    }
  }

  // Pre-create method CodeFunction entries for forward reference support.
  // This ensures all method code entries exist in codes_ before any method
  // body is compiled, so forward references (A1 -> A2 where A2 is defined later) work.
  std::unordered_map<std::string, size_t> methodCodeMap;
  for (size_t i = 0; i < classStmt.len; ++i) {
    StmtConstPtr child = classStmt.body[i];
    if (child != nullptr && child->type == StmtType_Function) {
      const auto &methodStmt = child->stmt.Function;
      ExprConstPtr methodName = methodStmt.name;
      if (methodName != nullptr && methodName->type == ExprType_Name) {
        const auto mName = *methodName->expr.Name.identifier;

        int methodColLen = methodName->columnEnd - methodName->columnStart;
        if (methodColLen < 1) {
          methodColLen = 1;
        }

        // Objects are constructed through attribute initializers and the
        // initializer call (SPEC 7.2); no method runs during construction.
        // A method sharing its class's name reads like a constructor, so
        // reject the definition outright.
        if (mName == className) {
          ReportError(parser_->filename(), methodName->lineStart, methodName->columnStart, methodColLen,
                      "method '" + mName +
                        "' cannot share its class's name: objects are constructed through "
                        "attribute initializers, no method is invoked at construction (SPEC 7.2)");
          exit(EXIT_FAILURE);
        }

        InstCall defineMethod = {.inst = Inst_DefineFunc,
                                 .offset = static_cast<ssize_t>(codes_.size()),
                                 .lineno = methodName->lineStart,
                                 .colStart = methodName->columnStart,
                                 .colLen = methodColLen};
        AddInstruction(defineMethod);

        bool isAttrName = codes_[classCodeIndex].classAttrNames.count(mName) > 0;
        if (isAttrName) {
          // Name collides with an attribute -- skip symbol pool addition
          // Method stays accessible through methodTable only, attr keeps its value
        } else {
          ssize_t methodSymIndex = AddSymbolTo(classCodeIndex, mName);
          if (methodSymIndex >= 0) {
            InstCall storeMethod = {.inst = Inst_StoreLocal,
                                    .offset = methodSymIndex,
                                    .lineno = methodName->lineStart,
                                    .colStart = methodName->columnStart,
                                    .colLen = methodColLen};
            AddInstruction(storeMethod);
          }
        }

        Code methodCode{.type = CodeFunction, .name = className + "::" + mName};
        methodCode.parentClassCodeIndex = classCodeIndex;
        methodCode.sourceFile = filename_;
        size_t methodCodeIdx = codes_.size();
        codes_.emplace_back(std::move(methodCode));
        methodCodeMap[mName] = methodCodeIdx;
        codes_[classCodeIndex].classMethodNames.insert(mName);
      }
    }
  }

  // Cross-module inherited methods are NOT cloned into this module anymore.
  // Cloned bodies kept parent-module-local LoadGlobal / CallDirect / DefineFunc
  // operands that resolve against the wrong module at runtime (e.g. a
  // module-qualified call hitting an unrelated child-module binding). Instead,
  // the VM resolves inherited methods through the base-class chain at call
  // time (VM::ResolveInheritedMethod) and runs the parent's real code with the
  // parent's defining module context. Only the method NAMES are imported here
  // so method bodies of this class still see them (implicit this resolution,
  // forward references) and the construction-site symbol walk can skip them.
  for (const auto &cmb : crossModuleBases) {
    const auto &modCodes = sharedModuleData_->codes[cmb.first];
    const auto &parentCode = modCodes[cmb.second];
    for (const auto &methodName : parentCode.classMethodNames) {
      // Skip if child already has this method (override) or if already imported
      if (methodCodeMap.count(methodName) > 0) {
        continue;
      }
      if (codes_[classCodeIndex].classMethodNames.count(methodName) > 0) {
        continue;
      }
      bool isAttrName = codes_[classCodeIndex].classAttrNames.count(methodName) > 0;
      if (isAttrName) {
        continue;
      }  // Name collides with attribute -- skip
      codes_[classCodeIndex].classMethodNames.insert(methodName);
      LOG_D << "Cross-module inherited method (runtime-resolved): " << methodName << " from " << cmb.first
            << "::" << parentCode.name;
    }
  }

  // Compile method bodies using pre-created CodeFunction entries.
  // Method bodies are compiled after all entries exist in codes_, allowing
  // forward references to resolve correctly during CompileCall.
  for (size_t i = 0; i < classStmt.len; ++i) {
    StmtConstPtr child = classStmt.body[i];
    if (child != nullptr && child->type == StmtType_Function) {
      const auto &methodStmt = child->stmt.Function;
      ExprConstPtr methodName = methodStmt.name;
      if (methodName != nullptr && methodName->type == ExprType_Name) {
        const auto mName = *methodName->expr.Name.identifier;

        auto mapIt = methodCodeMap.find(mName);
        if (mapIt == methodCodeMap.end()) {
          continue;
        }
        size_t methodCodeIdx = mapIt->second;

        int methodColLen = methodName->columnEnd - methodName->columnStart;
        if (methodColLen < 1) {
          methodColLen = 1;
        }

        codeStack_.emplace(methodCodeIdx);
        outerScopeSymbolVec_.emplace_back();
        outerScopeSymbolIndex_.emplace_back();
        outerNamesReadStack_.emplace_back();
        classAttrRefs_.emplace_back();

        // Per-function state boundaries (same as CompileFunction): a method
        // body must not inherit the enclosing frame's in-flight try depth or
        // enclosing-try stack (its return would emit TryExit pops for the
        // OUTER frame's handlers), and its extern declarations must not leak
        // into the enclosing scope's remaining statements (an `extern x`
        // inside a method silently redirected the defining function's later
        // reads of x to the module namespace).
        std::unordered_set<std::string> savedMethodExternDeclared = std::move(externDeclaredNames_);
        externDeclaredNames_.clear();
        size_t savedMethodTryDepth = tryDepth_;
        tryDepth_ = 0;
        std::vector<EnclosingTry> savedMethodEnclosingTries = std::move(enclosingTries_);
        enclosingTries_.clear();

        Code *mCode = &codes_[methodCodeIdx];

        // Add 'this' as first parameter
        mCode->argNames.emplace_back("this");
        mCode->argDefaults.emplace_back(Constant());
        ssize_t thisIndex = AddSymbol("this");
        mCode->argIndexes.emplace_back(thisIndex);
        mCode->localDeclNames.insert("this");

        // Process method parameters
        LOG_D << "method args len: " << methodStmt.argsLen;
        for (size_t j = 0; j < methodStmt.argsLen; ++j) {
          const auto &argStmt = methodStmt.args[j];
          std::string argName;
          Constant defaultVal;
          if (argStmt->type == StmtType_Expr && argStmt->stmt.Expr.value->type == ExprType_Name) {
            argName = *argStmt->stmt.Expr.value->expr.Name.identifier;
          } else if (argStmt->type == StmtType_Assign && argStmt->stmt.Assign.target->type == ExprType_Name) {
            argName = *argStmt->stmt.Assign.target->expr.Name.identifier;
            if (argStmt->stmt.Assign.value->type != ExprType_Literal) {
              // SPEC sec.6.2.1: parameter defaults must be literals. Methods
              // previously accepted the declaration (the End placeholder made
              // the parameter required) and failed calls at runtime with
              // "missing required argument" -- reject at compile time the
              // same way module-level functions are.
              ReportError(parser_->filename(), argStmt->lineStart, argStmt->stmt.Assign.value->columnStart, 1,
                          "method parameter default must be a literal (SPEC sec.6.2.1)");
              exit(EXIT_FAILURE);
            }
            if (argStmt->stmt.Assign.value->type == ExprType_Literal) {
              const auto &literal = argStmt->stmt.Assign.value->expr.Literal;
              const auto &defaultParam = *literal.value;
              defaultVal.type = static_cast<ConstType>(literal.kind);
              switch (literal.kind) {
                case LiteralId_int:
                  defaultVal.value.int_ = ParseIntLiteralOrDie(defaultParam, parser_->filename(), argStmt->lineStart,
                                                               argStmt->stmt.Assign.value->columnStart, 1);
                  break;
                case LiteralId_float:
                  defaultVal.value.float_ = ParseFloatLiteralOrDie(defaultParam, parser_->filename(),
                                                                   argStmt->lineStart, argStmt->columnStart, 1);
                  break;
                case LiteralId_bool:
                  defaultVal.value.bool_ = (defaultParam == "true");
                  break;
                case LiteralId_str:
                case LiteralId_fstr:
                  defaultVal.value.str = InternString(defaultParam);
                  defaultVal.strLen = defaultParam.size();
                  break;
                default:
                  defaultVal.value.str = InternString(defaultParam);
                  defaultVal.strLen = defaultParam.size();
                  break;
              }
            }
          }
          if (!argName.empty()) {
            mCode->argNames.emplace_back(argName);
            mCode->argDefaults.emplace_back(defaultVal);
            ssize_t argIndex = AddSymbol(argName);
            mCode->argIndexes.emplace_back(argIndex);
            mCode->localDeclNames.insert(argName);
          }
        }

        // Process method body
        lastInst_ = {.inst = Inst_End, .offset = 0, .lineno = 0, .colStart = 0, .colLen = 0};
        // Top-level-statement-based check (see CompileFunction): a return
        // buried in an if/while body is not a method-wide exit, so the
        // implicit void return must be appended for the fall-through path.
        bool methodEndsWithReturn = false;
        for (size_t j = 0; j < methodStmt.len; ++j) {
          const auto &methodBodyStmt = methodStmt.body[j];
          methodEndsWithReturn = (methodBodyStmt->type == StmtType_Return);
          CallStmtHandler(methodBodyStmt);
        }

        // Methods never act as constructors (rejected at registration above);
        // append the implicit void return for the fall-through path.
        if (!methodEndsWithReturn) {
          InstCall ret = {.inst = Inst_ReturnVal,
                          .offset = -1,
                          .lineno = methodName->lineStart,
                          .colStart = methodName->columnStart,
                          .colLen = methodColLen};
          AddInstruction(ret);
        }

        // Snapshot free variables for this method
        codes_[methodCodeIdx].freeVarNames = std::move(CurrentOuterScopeSymbols());
        outerScopeSymbolVec_.pop_back();
        outerScopeSymbolIndex_.pop_back();
        outerNamesReadStack_.pop_back();
        classAttrRefs_.pop_back();
        codeStack_.pop();

        // Restore the enclosing frame's per-function state (mirrors the
        // method-entry save above).
        externDeclaredNames_ = std::move(savedMethodExternDeclared);
        tryDepth_ = savedMethodTryDepth;
        enclosingTries_ = std::move(savedMethodEnclosingTries);
      }
    }
  }

  codeStack_.pop();

  // Step 1: propagate inherited method names into the derived class's symbol pool.
  // This ensures inherited methods get function slot entries in obj->attrs so the
  // VM's fast path (which correctly uses ext.funcExt_.module_) handles them.
  std::vector<std::pair<std::string, ssize_t>> inheritedMethods;
  if (!codes_[classCodeIndex].baseClassNames.empty()) {
    for (const auto &baseName : codes_[classCodeIndex].baseClassNames) {
      for (size_t j = codes_.size(); j > 0; --j) {
        if (codes_[j - 1].type == CodeClass && codes_[j - 1].name == baseName) {
          for (const auto &mn : codes_[j - 1].classMethodNames) {
            // Skip if this method name is already in the class's symbol pool.
            // This handles:
            //   1. Derived class defines its own version (override).
            //   2. Already inherited from an earlier parent in MRO.
            //   3. Method name collides with a class attribute.
            if (codes_[classCodeIndex].symbolIndex.find(mn) != codes_[classCodeIndex].symbolIndex.end()) {
              continue;
            }
            ssize_t symIdx = AddSymbolTo(classCodeIndex, mn);
            if (symIdx >= 0) {
              inheritedMethods.emplace_back(mn, symIdx);
            }
          }
          break;
        }
      }
    }
  }

  // Class bytecode contains initialization instructions for attributes
  // NewObject will execute these instructions to initialize attributes

  // Add constants for each symbol (in order, matching symbols)
  // Nested classes and methods have empty placeholders, attributes have their default values
  // Note: Use index-based access to avoid reference invalidation during nested class compilation
  const auto &classSymbols = codes_[classCodeIndex].symbols;

  // Build a map of attribute name -> default value for quick lookup
  std::unordered_map<std::string, ExprConstPtr> attrDefaults;
  for (const auto &attr : classAttrs) {
    attrDefaults[attr.first] = attr.second;
  }

  // Add constants in symbols order (MUST maintain index alignment: constants[i] corresponds to symbols[i])
  // Nested classes and methods have empty placeholders, attributes have their default values
  // Use per-Code stringPool for stable string storage
  static const std::string emptyStr = "";

  for (const auto &sym : classSymbols) {
    // Check if this symbol is a nested class
    bool isNestedClass = declaredClasses_.count(sym) > 0 &&
                         std::find(nestedClassNames.begin(), nestedClassNames.end(), sym) != nestedClassNames.end();
    if (isNestedClass) {
      // Nested class: add placeholder constant to maintain index alignment
      Constant placeholder;
      placeholder.type = End;
      placeholder.value.str = emptyStr.c_str();  // Valid pointer to stable empty string
      codes_[classCodeIndex].constants.emplace_back(placeholder);
      continue;
    }

    // Check if this symbol is an attribute (has a default value)
    auto iter = attrDefaults.find(sym);
    if (iter != attrDefaults.end() && iter->second != nullptr) {
      // Attribute with default value
      if (iter->second->type == ExprType_Literal) {
        // Literal: add to constants (pre-converted)
        Constant cons;
        cons.type = static_cast<ConstType>(iter->second->expr.Literal.kind);
        const auto &value = *iter->second->expr.Literal.value;
        switch (iter->second->expr.Literal.kind) {
          case LiteralId_int:
            cons.value.int_ =
              ParseIntLiteralOrDie(value, parser_->filename(), iter->second->lineStart, iter->second->columnStart, 1);
            break;
          case LiteralId_float:
            cons.value.float_ =
              ParseFloatLiteralOrDie(value, parser_->filename(), iter->second->lineStart, iter->second->columnStart, 1);
            break;
          case LiteralId_bool:
            cons.value.bool_ = (value == "true");
            break;
          case LiteralId_str:
          case LiteralId_fstr:
            cons.value.str = InternString(value);
            cons.strLen = value.size();
            break;
          default:
            cons.value.str = InternString(value);
            break;
        }
        codes_[classCodeIndex].constants.emplace_back(cons);
      } else {
        // Non-literal: compile as instruction (will be executed by NewObject)
        Constant placeholder;
        placeholder.type = End;
        placeholder.value.str = emptyStr.c_str();
        codes_[classCodeIndex].constants.emplace_back(placeholder);
      }
    } else {
      // Attribute without default or non-literal: placeholder with valid type
      Constant placeholder;
      placeholder.type = End;
      placeholder.value.str = emptyStr.c_str();
      codes_[classCodeIndex].constants.emplace_back(placeholder);
    }
  }

  // Patch constants for cross-module inherited attributes with their parent's values
  for (const auto &cmb : crossModuleBases) {
    const auto &modCodes = sharedModuleData_->codes[cmb.first];
    const auto &parentCode = modCodes[cmb.second];
    for (size_t si = 0; si < parentCode.symbols.size(); ++si) {
      const auto &sym = parentCode.symbols[si];
      if (parentCode.classMethodNames.count(sym) > 0) {
        continue;
      }
      // Find this symbol in child's symbol pool
      auto symIdxIt = codes_[classCodeIndex].symbolIndex.find(sym);
      if (symIdxIt == codes_[classCodeIndex].symbolIndex.end()) {
        continue;
      }
      size_t childSymIdx = static_cast<size_t>(symIdxIt->second);
      // Update constant if parent has one (not End type)
      if (si < parentCode.constants.size() && parentCode.constants[si].type != End &&
          childSymIdx < codes_[classCodeIndex].constants.size() &&
          codes_[classCodeIndex].constants[childSymIdx].type == End) {
        codes_[classCodeIndex].constants[childSymIdx] = parentCode.constants[si];
        auto &cons = codes_[classCodeIndex].constants[childSymIdx];
        if (cons.type == ConstType_str || cons.type == ConstType_fstr) {
          if (cons.value.str != nullptr) {
            cons.value.str = InternString(ConstantString(cons));
          }
        }
      }
    }
  }

  // Patch constants from same-module base classes (these may themselves have cross-module parents,
  // so our cross-module patching above wouldn't reach them).
  for (const auto &baseName : codes_[classCodeIndex].baseClassNames) {
    auto baseInfoIt = classInfos_.find(baseName);
    if (baseInfoIt == classInfos_.end()) {
      continue;
    }
    size_t baseCodeIdx = baseInfoIt->second.classCodeIndex;
    if (baseCodeIdx >= codes_.size() || codes_[baseCodeIdx].type != CodeClass) {
      continue;
    }
    auto &baseCode = codes_[baseCodeIdx];
    for (size_t j = 0; j < baseInfoIt->second.attrNames.size(); ++j) {
      const auto &attrName = baseInfoIt->second.attrNames[j];
      auto baseSymIt = baseCode.symbolIndex.find(attrName);
      if (baseSymIt == baseCode.symbolIndex.end()) {
        continue;
      }
      size_t baseSymIdx = static_cast<size_t>(baseSymIt->second);
      if (baseSymIdx >= baseCode.constants.size() || baseCode.constants[baseSymIdx].type == End) {
        continue;
      }
      auto childSymIt = codes_[classCodeIndex].symbolIndex.find(attrName);
      if (childSymIt == codes_[classCodeIndex].symbolIndex.end()) {
        continue;
      }
      size_t childSymIdx = static_cast<size_t>(childSymIt->second);
      if (childSymIdx >= codes_[classCodeIndex].constants.size()) {
        continue;
      }
      if (codes_[classCodeIndex].constants[childSymIdx].type != End) {
        continue;
      }
      codes_[classCodeIndex].constants[childSymIdx] = baseCode.constants[baseSymIdx];
      auto &cons = codes_[classCodeIndex].constants[childSymIdx];
      if (cons.type == ConstType_str || cons.type == ConstType_fstr) {
        if (cons.value.str != nullptr) {
          cons.value.str = InternString(ConstantString(cons));
        }
      }
    }
  }

  // Generate initialization instructions for non-literal attribute defaults
  // These instructions will be executed by NewObject after creating the object
  // IMPORTANT: Use symbol index, not attribute index (nested classes also occupy symbols)
  // NOTE: We're already in class code context (codeStack_.top() == classCodeIndex), no need to push again
  bool alreadyInClassContext = (codeStack_.top() == classCodeIndex);

  // Only the last declaration of an attribute emits initialization
  // instructions. A re-declared attribute (typically an override of an
  // inherited one) must not run the earlier declaration's initializer: the
  // parent's default would be constructed on every instantiation only to be
  // discarded, and a literal override of a non-literal parent initializer
  // would be clobbered by the stale parent segment.
  std::unordered_map<std::string, size_t> lastAttrDecl;
  for (size_t ai = 0; ai < classAttrs.size(); ++ai) {
    lastAttrDecl[classAttrs[ai].first] = ai;
  }

  for (size_t ai = 0; ai < classAttrs.size(); ++ai) {
    const auto &attr = classAttrs[ai];
    if (lastAttrDecl[attr.first] != ai) {
      continue;  // Superseded by a later declaration of the same attribute
    }
    if (attr.second != nullptr && attr.second->type != ExprType_Literal) {
      // Compile the expression and store to attribute
      if (!alreadyInClassContext) {
        codeStack_.emplace(classCodeIndex);  // Switch to class code
      }

      // Find the symbol index for this attribute (account for nested classes in symbols)
      ssize_t symIndex = FindSymbolIndex(attr.first);
      if (symIndex == -1) {
        int attrSpanLen = attr.second->columnEnd - attr.second->columnStart;
        if (attrSpanLen < 1) {
          attrSpanLen = 1;
        }
        ReportError(parser_->filename(), lineno, attr.second->columnStart, attrSpanLen,
                    "attribute '" + attr.first + "' symbol not found in class");
        exit(EXIT_FAILURE);
      }

      // Compile the default value expression in the class context
      // (nested classes are visible in class scope)
      CallExprHandler(attr.second);

      // StoreLocal to the symbol index (vars[symIndex] in VM)
      int classAttrColLen = attr.second->columnEnd - attr.second->columnStart;
      if (classAttrColLen < 1) {
        classAttrColLen = 1;
      }
      InstCall storeAttr = {.inst = Inst_StoreLocal,
                            .offset = symIndex,
                            .lineno = 0,
                            .colStart = attr.second->columnStart,
                            .colLen = classAttrColLen};
      AddInstruction(storeAttr);

      if (!alreadyInClassContext) {
        codeStack_.pop();  // Restore original code
      }
    } else if (attr.second == nullptr && attrDefaults[attr.first] == nullptr &&
               (crossModuleAttrSource.count(attr.first) > 0 || sameModuleAttrSource.count(attr.first) > 0)) {
      // Inherited attribute whose parent initializer is non-literal (void /
      // list / dict / set literals, runtime expressions). The constants patch
      // above only carries literal parent constants; non-literal initializers
      // live in the parent's class bytecode, so copy the parent's init segment
      // (the instruction span ending at StoreLocal to the attribute's symbol)
      // and remap it into this class's bytecode. The parent may be cross-module
      // (segment came from the defining module) or same-module (the parent
      // itself inherited the attribute cross-module and its class bytecode
      // already carries a copied segment).
      if (!alreadyInClassContext) {
        codeStack_.emplace(classCodeIndex);  // Switch to class code
      }
      const Code *parentCode = nullptr;
      size_t parentSymIdx = 0;
      auto crossIter = crossModuleAttrSource.find(attr.first);
      auto sameIter = sameModuleAttrSource.find(attr.first);
      if (crossIter != crossModuleAttrSource.end()) {
        const auto &cmb = crossModuleBases[crossIter->second.first];
        parentCode = &sharedModuleData_->codes[cmb.first][cmb.second];
        parentSymIdx = crossIter->second.second;
      } else {
        // Index freshly: codes_ may have grown while earlier attributes
        // compiled, invalidating any reference captured before the loop.
        parentCode = &codes_[sameIter->second.first];
        parentSymIdx = sameIter->second.second;
      }

      // Scan the parent's class bytecode in StoreLocal-delimited groups; each
      // attribute initializer forms one group ending with its StoreLocal.
      ssize_t segStart = -1;
      ssize_t segEnd = -1;
      size_t groupStart = 0;
      for (size_t ii = 0; ii < parentCode->insts.size(); ++ii) {
        const auto &parentInst = parentCode->insts[ii];
        if (parentInst.inst == Inst_StoreLocal || parentInst.inst == Inst_StoreLocalFast) {
          if (static_cast<size_t>(parentInst.offset) == parentSymIdx) {
            segStart = static_cast<ssize_t>(groupStart);
            segEnd = static_cast<ssize_t>(ii);
          }
          groupStart = ii + 1;
        }
      }
      if (segStart == -1) {
        if (!alreadyInClassContext) {
          codeStack_.pop();  // Restore original code
        }
        continue;  // Parent has no init instructions for it (e.g. bare attribute)
      }

      // Snapshot the segment (and the parent symbol names for the remap):
      // same-module parents alias entries of this compiler's codes_ vector,
      // which can still grow while other attributes compile.
      std::vector<InstCall> segment(parentCode->insts.begin() + segStart, parentCode->insts.begin() + segEnd + 1);
      std::vector<std::string> parentSymbols = parentCode->symbols;

      for (const auto &inst : segment) {
        InstCall copiedInst = inst;
        switch (copiedInst.inst) {
          case Inst_LoadConst: {
            if (copiedInst.offset >= 0) {
              if (static_cast<size_t>(copiedInst.offset) >= parentCode->constants.size()) {
                ReportError(parser_->filename(), lineno, name->columnStart, nameColLen,
                            "attribute '" + attr.first + "' initializer references an out-of-range constant");
                exit(EXIT_FAILURE);
              }
              const auto &srcConst = parentCode->constants[static_cast<size_t>(copiedInst.offset)];
              size_t newIdx = codes_[classCodeIndex].constants.size();
              codes_[classCodeIndex].constants.emplace_back(srcConst);
              auto &copied = codes_[classCodeIndex].constants.back();
              if ((copied.type == ConstType_str || copied.type == ConstType_fstr) && copied.value.str != nullptr) {
                copied.value.str = InternString(ConstantString(copied));
              }
              copiedInst.offset = static_cast<ssize_t>(newIdx);
            }
            break;
          }
          case Inst_StoreLocal:
          case Inst_StoreLocalFast:
          case Inst_LoadLocal: {
            // Class-init locals are class symbols: remap by name into this class.
            if (copiedInst.offset >= 0 && static_cast<size_t>(copiedInst.offset) < parentSymbols.size()) {
              const auto &symName = parentSymbols[static_cast<size_t>(copiedInst.offset)];
              auto childSymIt = codes_[classCodeIndex].symbolIndex.find(symName);
              if (childSymIt == codes_[classCodeIndex].symbolIndex.end()) {
                ReportError(parser_->filename(), lineno, name->columnStart, nameColLen,
                            "attribute '" + attr.first + "' initializer references '" + symName +
                              "' which is not inherited by class '" + className + "'");
                exit(EXIT_FAILURE);
              }
              copiedInst.offset = childSymIt->second;
            }
            break;
          }
          case Inst_DefineFunc:
          case Inst_DefineGraph:
          case Inst_DefineClass:
          case Inst_EnterBlock:
          case Inst_NewObject:
          case Inst_CallDirect:
          case Inst_CallDirectLocalConstSub:
            // These reference module-local code indexes that cannot be
            // expressed in this module's bytecode without cloning the whole
            // referenced code closure.
            ReportError(parser_->filename(), lineno, name->columnStart, nameColLen,
                        "attribute '" + attr.first +
                          "' initializer references module-local code, which is not "
                          "supported for cross-module inheritance yet");
            exit(EXIT_FAILURE);
          default:
            break;  // Stack-only or globally indexed: copy verbatim
        }
        AddInstruction(copiedInst);
      }

      if (!alreadyInClassContext) {
        codeStack_.pop();  // Restore original code
      }
    }
  }

  // Save classAttrs info for initializer compilation
  ClassInfo info;
  fillInfoAttrs(info);
  // Expose the ordered attribute names on the class Code so runtime keyword-arg
  // class instantiation (VM::InstDoCallKw, e.g. `mod.Box(value=99)` for a
  // class defined in an imported module) can map kw names to attribute slots.
  // Order matches ClassInfo::attrNames, the same order the compile-time named
  // initializer path pushes arguments in.
  codes_[classCodeIndex].argNames = info.attrNames;
  info.baseClassNames = codes_[classCodeIndex].baseClassNames;
  info.nestedClassNames = nestedClassNames;  // Store nested class names
  info.classCodeIndex = classCodeIndex;      // Store code index
  classInfos_[className] = info;

  // Build method table: scan codes_ for methods belonging to this class
  // Method name format: "ClassName::methodName"
  // First, add methods from parent classes (MRO: DFS left-to-right)
  // This ensures child methods override parent methods (added later, will overwrite)
  // IMPORTANT: For MRO, first parent wins - don't overwrite if method already exists
  for (const auto &baseName : codes_[classCodeIndex].baseClassNames) {
    // Find parent class code index (search backwards for correct scope)
    for (size_t j = codes_.size(); j > 0; --j) {
      if (codes_[j - 1].type == CodeClass && codes_[j - 1].name == baseName) {
        // Copy parent's method table, but don't overwrite existing entries (MRO: first parent wins)
        for (const auto &methodEntry : codes_[j - 1].methodTable) {
          if (codes_[classCodeIndex].methodTable.find(methodEntry.first) == codes_[classCodeIndex].methodTable.end()) {
            codes_[classCodeIndex].methodTable[methodEntry.first] = methodEntry.second;
          }
        }
        // Propagate inherited method and attribute names from parent
        for (const auto &mn : codes_[j - 1].classMethodNames) {
          codes_[classCodeIndex].classMethodNames.insert(mn);
        }
        for (const auto &an : codes_[j - 1].classAttrNames) {
          codes_[classCodeIndex].classAttrNames.insert(an);
        }
        break;
      }
    }
  }
  // Then add/override with this class's own methods
  for (size_t i = classCodeIndex + 1; i < codes_.size(); ++i) {
    const auto &code = codes_[i];
    if (code.type == CodeFunction && code.parentClassCodeIndex == classCodeIndex) {
      // Extract method name from "ClassName::methodName"
      std::string fullName = code.name;
      size_t colonPos = fullName.find("::");
      if (colonPos != std::string::npos && colonPos + 2 < fullName.size()) {
        std::string methodName = fullName.substr(colonPos + 2);
        codes_[classCodeIndex].methodTable[methodName] = i;
        // Mark _-prefix methods as private
        if (!methodName.empty() && methodName[0] == '_') {
          codes_[classCodeIndex].privateMethods.insert(methodName);
        }
      }
    }
  }

  // Step 2: emit InstDefineFunc + InstStoreLocal for inherited methods.
  // This stores their function slots (with correct module_) in the derived
  // class's object attrs, enabling the VM's fast path for cross-module calls.
  if (!inheritedMethods.empty()) {
    codeStack_.emplace(classCodeIndex);
    for (const auto &[mn, symIdx] : inheritedMethods) {
      auto mtIter = codes_[classCodeIndex].methodTable.find(mn);
      if (mtIter != codes_[classCodeIndex].methodTable.end()) {
        InstCall defineMethod = {.inst = Inst_DefineFunc,
                                 .offset = static_cast<ssize_t>(mtIter->second),
                                 .lineno = 0,
                                 .colStart = 0,
                                 .colLen = 1};
        AddInstruction(defineMethod);
        InstCall storeMethod = {.inst = Inst_StoreLocal, .offset = symIdx, .lineno = 0, .colStart = 0, .colLen = 1};
        AddInstruction(storeMethod);
      }
    }
    codeStack_.pop();
  }

  // Snapshot free variables for this class
  codes_[classCodeIndex].freeVarNames = std::move(CurrentOuterScopeSymbols());
  outerScopeSymbolVec_.pop_back();
  outerScopeSymbolIndex_.pop_back();
  outerNamesReadStack_.pop_back();
  classAttrRefs_.pop_back();

  // Populate class attrNameToFlatIndex from symbol pool
  for (size_t _i = 0; _i < codes_[classCodeIndex].symbols.size(); ++_i) {
    codes_[classCodeIndex].attrNameToFlatIndex[codes_[classCodeIndex].symbols[_i]] = _i;
  }

  LOG_D << "Class " << className << " compiled: " << classAttrs.size() << " attributes";

  return true;
}

bool Compiler::CompileBlock(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Block) {
    return false;
  }

#if 0
  // Push the block code.
  auto codeIndex = codes_.size();
  Code code{.type = CodeBlock, .name = "block{#" + std::to_string(codeIndex) + "}"};
  codeStack_.emplace(codes_.size());
  codes_.emplace_back(std::move(code));
#endif

  // Block body.
  const auto &blockStmt = stmt->stmt.Block;
  LOG_D << "block body len: " << blockStmt.len;
  for (size_t i = 0; i < blockStmt.len; ++i) {
    const auto &stmt = blockStmt.body[i];
    CallStmtHandler(stmt);
    LOG_D << "block body[" << i << "]: " << ToString(stmt);
  }

#if 0
  // Make extra return if no explicit return.
  if (lastInst_.inst != Inst_ReturnVal) {
    InstCall ret = {.inst = Inst_ReturnVal,
                    .offset = -1, // offset is not 0, means return void.
                    .lineno = stmt->lineStart};
    AddInstruction(ret);
  }

  codeStack_.pop();
  InstCall enterBlock = {.inst = Inst_EnterBlock,
                         .offset = static_cast<ssize_t>(codeIndex),
                         .lineno = lineno};
  AddInstruction(enterBlock);
#endif

  return true;
}

bool Compiler::CompileIf(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_If) {
    return false;
  }
  // Handle if condition.
  const auto &cond = stmt->stmt.If.condition;
  CallExprHandler(cond);

  size_t pendingJumpFalseIndex;
  int condColLen = cond->columnEnd - cond->columnStart;
  if (condColLen < 1) {
    condColLen = 1;
  }
  InstCall jumpFalseInst = {.inst = Inst_JumpFalse,
                            .offset = 0,
                            .lineno = cond->lineStart,
                            .colStart = cond->columnStart,
                            .colLen = condColLen};
  AddInstruction(jumpFalseInst);
  pendingJumpFalseIndex = CurrentCode().insts.size() - 1;

  // Handle if body.
  const auto ifLen = stmt->stmt.If.ifLen;
  const auto &ifBody = stmt->stmt.If.ifBody;
  for (size_t i = 0; i < ifLen; ++i) {
    CallStmtHandler(ifBody[i]);
  }
  // Add jump instruction for true branch, skip false branch instructions.
  const auto elseLen = stmt->stmt.If.elseLen;
  bool hasLastStmtRetInIfBody = (ifLen != 0 && ifBody[ifLen - 1]->type == StmtType_Return);
  size_t pendingJumpIndex = 0;
  if (elseLen != 0 && !hasLastStmtRetInIfBody) {
    int condColLen = cond->columnEnd - cond->columnStart;
    if (condColLen < 1) {
      condColLen = 1;
    }
    InstCall jumpInst = {.inst = Inst_Jump,
                         .offset = 0,  // Set as if ending offset later.
                         .lineno = cond->lineStart,
                         .colStart = cond->columnStart,
                         .colLen = condColLen};
    AddInstruction(jumpInst);
    pendingJumpIndex = CurrentCode().insts.size() - 1;
  }
  CurrentCode().insts[pendingJumpFalseIndex].offset = CurrentCode().insts.size();

  // Handle else body.
  const auto &elseBody = stmt->stmt.If.elseBody;
  for (size_t i = 0; i < elseLen; ++i) {
    CallStmtHandler(elseBody[i]);
  }

  // Set if ending offset to jump instruction offset.
  if (elseLen != 0 && !hasLastStmtRetInIfBody) {
    CurrentCode().insts[pendingJumpIndex].offset = CurrentCode().insts.size();
  }
  return true;
}

bool Compiler::CompileWhile(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_While) {
    return false;
  }

  // Push empty vectors for break/continue tracking
  pendingBreakJumps_.emplace_back(std::vector<size_t>());
  pendingContinueJumps_.emplace_back(std::vector<size_t>());
  // Snapshot the enclosing-try stack so break/continue only leave tries
  // opened inside this loop body (loopTryDepths_ parallels pendingBreakJumps_).
  loopTryDepths_.push_back(enclosingTries_.size());
  pendingLoopCodeIndices_.emplace_back(CurrentCodeIndex());

  // Handle while condition.
  const auto condIndex = CurrentCode().insts.size();
  const auto &cond = stmt->stmt.While.condition;
  CallExprHandler(cond);

  size_t pendingJumpIndex = 0;
  int condColLen = cond->columnEnd - cond->columnStart;
  if (condColLen < 1) {
    condColLen = 1;
  }
  InstCall jumpFalseInst = {.inst = Inst_JumpFalse,
                            .offset = 0,
                            .lineno = cond->lineStart,
                            .colStart = cond->columnStart,
                            .colLen = condColLen};
  AddInstruction(jumpFalseInst);
  pendingJumpIndex = CurrentCode().insts.size() - 1;

  // Handle while body.
  const auto len = stmt->stmt.While.len;
  const auto &body = stmt->stmt.While.body;
  for (size_t i = 0; i < len; ++i) {
    CallStmtHandler(body[i]);
  }

  // Just jump back to while start position.
  condColLen = cond->columnEnd - cond->columnStart;
  if (condColLen < 1) {
    condColLen = 1;
  }
  InstCall jumpInst = {.inst = Inst_Jump,
                       .offset = static_cast<ssize_t>(condIndex),  // Set offset as while beginning.
                       .lineno = cond->lineStart,
                       .colStart = cond->columnStart,
                       .colLen = condColLen};
  AddInstruction(jumpInst);

  CurrentCode().insts[pendingJumpIndex].offset = CurrentCode().insts.size();

  // Patch all break jumps to exit the loop
  auto &breakJumps = pendingBreakJumps_.back();
  for (size_t jumpIdx : breakJumps) {
    CurrentCode().insts[jumpIdx].offset = CurrentCode().insts.size();
  }

  // Patch all continue jumps to jump to condition check
  auto &continueJumps = pendingContinueJumps_.back();
  for (size_t jumpIdx : continueJumps) {
    CurrentCode().insts[jumpIdx].offset = condIndex;
  }

  // Pop break/continue tracking vectors
  pendingBreakJumps_.pop_back();
  pendingContinueJumps_.pop_back();
  loopTryDepths_.pop_back();
  pendingLoopCodeIndices_.pop_back();

  return true;
}

bool Compiler::CompileFor(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_For) {
    return false;
  }

  const auto &element = stmt->stmt.For.element;
  const auto &iterator = stmt->stmt.For.iterator;
  const auto len = stmt->stmt.For.len;
  const auto &body = stmt->stmt.For.body;

  if (element->type != ExprType_Name) {
    ReportError(parser_->filename(), stmt->lineStart, stmt->columnStart, "for loop element must be a variable name");
    exit(EXIT_FAILURE);
  }
  const auto &elemName = *element->expr.Name.identifier;
  const auto lineno = element->lineStart;

  // Unique sequence number per for-loop instance: hidden variables are plain
  // function-scoped symbols, so nested loops reusing the same element name
  // must not share counter/iterator state.
  const int hiddenSeq = ++forHiddenSeq_;

  // Element binding (spec 5.2.2 + 6.7): an extern-declared element name
  // without a local slot routes every iteration to the outer variable through
  // a hidden temp slot; otherwise the element reuses an existing local/param
  // binding or creates a new local. Creating a local for an outer name that
  // was already read is the read-then-shadow hazard and is rejected (6.7).
  const bool elemExtern = CurrentCode().type == CodeFunction && externDeclaredNames_.count(elemName) > 0;
  ssize_t elemIndex = FindSymbolIndex(elemName);
  // Whether this loop introduced a NEW local symbol for the element (vs
  // reusing an existing local/param binding).
  bool elemSymbolIsNew = (elemIndex == -1);
  bool elemRouteExtern = false;
  if (elemSymbolIsNew && elemExtern) {
    // Hidden element slot: the element name itself gains no local binding, so
    // body reads/writes keep resolving to the outer binding via extern while
    // the loop head keeps its own temp.
    std::string elemVarName = "__for_elem_" + std::to_string(hiddenSeq) + "_" + elemName;
    elemIndex = AddSymbol(elemVarName);
    elemSymbolIsNew = false;
    elemRouteExtern = true;
  } else if (elemSymbolIsNew) {
    if (CurrentCode().type == CodeFunction && OuterNameWasRead(elemName)) {
      ReportError(parser_->filename(), lineno, element->columnStart,
                  element->columnEnd > element->columnStart ? element->columnEnd - element->columnStart : 1,
                  "for-in element '" + elemName + "' creates a local, but an outer '" + elemName +
                    "' was read earlier in this scope; declare 'extern " + elemName +
                    "' to write the outer variable (spec 6.7)");
      exit(EXIT_FAILURE);
    }
    elemIndex = AddSymbol(elemName);
    CurrentCode().localDeclNames.insert(elemName);
    NoteModuleFuncRebind(elemName);
  } else if (IsSymbolConst(CurrentCodeIndex(), elemIndex)) {
    // The reused element slot is a const binding: every iteration stores into
    // it, which a const binding forbids (spec 3.4).
    ReportError(parser_->filename(), lineno, element->columnStart,
                element->columnEnd > element->columnStart ? element->columnEnd - element->columnStart : 1,
                "cannot assign to constant '" + elemName + "'");
    exit(EXIT_FAILURE);
  } else {
    // Reused non-const slot: the loop makes it a written local binding even
    // when the pool entry itself was only an attribute name string.
    CurrentCode().localDeclNames.insert(elemName);
    NoteModuleFuncRebind(elemName);
  }

  int forColLen = element->columnEnd - element->columnStart;
  if (forColLen < 1) {
    forColLen = 1;
  }

  // An imported module namespace (e.g. `path` from `import path`) must stay
  // visible after the loop: the element binding is a temporary of the loop
  // itself, so references following the loop must resolve to the module
  // again. In-loop references still resolve to the element via the new local
  // symbol (removed from the scope once the loop body is compiled).
  const bool elemShadowsModuleNamespace =
    elemSymbolIsNew && importedNamespaceToModule_.find(elemName) != importedNamespaceToModule_.end();

  // Detect reversed iteration sugar: for v : ~arr
  ExprConstPtr actualIterator = iterator;
  bool isReversed = false;
  if (iterator->type == ExprType_Unary && iterator->expr.Unary.op == OpId_Tilde) {
    isReversed = true;
    actualIterator = iterator->expr.Unary.operand;
  }

  // T9: Specialize `for elem : range(N)` pattern.
  // Skip list allocation; lower as `elem = 0; while elem < N { body; elem += 1 }`.
  // Only single-argument range() with non-reversed iteration is supported.
  if (!isReversed && actualIterator->type == ExprType_Call && actualIterator->expr.Call.function != nullptr &&
      actualIterator->expr.Call.function->type == ExprType_Name &&
      *(actualIterator->expr.Call.function->expr.Name.identifier) == "range" &&
      actualIterator->expr.Call.list != nullptr && actualIterator->expr.Call.list->type == ExprType_List &&
      actualIterator->expr.Call.list->expr.List.len == 1) {
    bool rangeOk = CompileForRangeSingle(stmt, actualIterator->expr.Call.list->expr.List.values[0], elemName, elemIndex,
                                         lineno, element, len, body, elemRouteExtern);
    if (elemShadowsModuleNamespace) {
      symbolIndexMap(CurrentCodeIndex()).erase(elemName);
    }
    return rangeOk;
  }

  // Evaluate the iterator expression exactly once and keep it in a hidden
  // local for the whole loop (`for x : expr` is a one-time snapshot, like
  // Python/C++/JS range-for). Re-evaluating it per iteration broke
  // side-effecting iterators: `for n : fs.listDir(dir)` re-listed the
  // shrinking directory on every iteration and silently skipped entries.
  // Simple Name iterators keep direct name loads (no extra temp), preserving
  // the existing mutation-visibility semantics and the T8 len-hoist path.
  ssize_t iterIndex = -1;
  if (actualIterator->type != ExprType_Name) {
    std::string iterVarName = "__for_iter_" + std::to_string(hiddenSeq) + "_" + elemName;
    iterIndex = FindSymbolIndex(iterVarName);
    if (iterIndex == -1) {
      iterIndex = AddSymbol(iterVarName);
    }
    CallExprHandler(actualIterator);
    InstCall storeIter = {.inst = Inst_StoreLocal,
                          .offset = iterIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    AddInstruction(storeIter);
  }

  // Emit the iterator value for condition/element-load: hidden local when the
  // iterator was materialized into a temp, otherwise the original expression.
  auto EmitIteratorLoad = [&]() {
    if (iterIndex >= 0) {
      InstCall loadIter = {.inst = Inst_LoadLocal,
                           .offset = iterIndex,
                           .lineno = lineno,
                           .colStart = element->columnStart,
                           .colLen = forColLen};
      AddInstruction(loadIter);
    } else if (isReversed) {
      CallExprHandler(actualIterator);
    } else {
      CallExprHandler(iterator);
    }
  };

  // Create hidden counter variable "__for_idx_<seq>_<elemName>"
  std::string idxVarName = "__for_idx_" + std::to_string(hiddenSeq) + "_" + elemName;
  ssize_t idxIndex = FindSymbolIndex(idxVarName);
  if (idxIndex == -1) {
    idxIndex = AddSymbol(idxVarName);
  }
  // Hidden counter is always int (initialized with 0 or array.len-1)
  {
    auto &cd = codes_[CurrentCodeIndex()];
    if (static_cast<size_t>(idxIndex) >= cd.varTypes.size()) {
      cd.varTypes.resize(static_cast<size_t>(idxIndex) + 1, End);
    }
    cd.varTypes[static_cast<size_t>(idxIndex)] = ConstType_int;
  }

  // Initialize counter
  if (isReversed) {
    // idx = array.len - 1
    EmitIteratorLoad();
    ssize_t lenSymIndex = FindSymbolIndex("len");
    if (lenSymIndex == -1) {
      lenSymIndex = AddSymbol("len");
    }
    InstCall loadAttr = {.inst = Inst_LoadAttr,
                         .offset = lenSymIndex,
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    AddInstruction(loadAttr);
    InstCall loadOne = {.inst = Inst_LoadConst,
                        .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                        .lineno = lineno,
                        .colStart = element->columnStart,
                        .colLen = forColLen};
    Constant oneConst2;
    oneConst2.type = ConstType_int;
    oneConst2.value.int_ = 1;
    constantPool(CurrentCodeIndex()).emplace_back(oneConst2);
    AddInstruction(loadOne);
    InstCall subOne = {
      .inst = Inst_BinarySub, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen};
    AddInstruction(subOne);
    InstCall storeIdxInit = {.inst = Inst_StoreLocal,
                             .offset = idxIndex,
                             .lineno = lineno,
                             .colStart = element->columnStart,
                             .colLen = forColLen};
    AddInstruction(storeIdxInit);
  } else {
    // idx = 0
    InstCall loadZero = {.inst = Inst_LoadConst,
                         .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    Constant zeroConst;
    zeroConst.type = ConstType_int;
    zeroConst.value.int_ = 0;
    constantPool(CurrentCodeIndex()).emplace_back(zeroConst);
    AddInstruction(loadZero);
    InstCall storeIdx = {.inst = Inst_StoreLocal,
                         .offset = idxIndex,
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    AddInstruction(storeIdx);
  }

  // NOTE: The old T8 len-hoist (evaluating arr.len once into a hidden local
  // via LoadAttr for simple Name iterators) was removed. ForInAdvance reads
  // the container length inline with no per-iteration LoadAttr, and the
  // LoadAttr-based hoist broke for-in over SlotIterator values, which carry
  // no .len attribute. All forward loops now take the unified T10 path.

  // Loop start position
  const auto loopStartIndex = CurrentCode().insts.size();

  // T10: Unified for-in loop head for the generic (non-T8-hoisted, forward)
  // path. The ForInAdvance instruction pops [iter, idx] and pushes
  // [elem, newIdx], dispatching at runtime between the SlotIterator protocol
  // (native generators, map/filter chains) and the legacy container shapes
  // (List/String/Bytes, with LoadSubscript-identical element access). The
  // cursor lives in the same hidden idx local, so continue lands on the loop
  // head and break falls out of the exit jump patched below.
  ssize_t pendingJumpFalseIndex = -1;     // legacy condition path
  ssize_t pendingForInAdvanceIndex = -1;  // T10 unified path
  if (!isReversed) {
    EmitIteratorLoad();
    InstCall loadIdx = {.inst = Inst_LoadLocal,
                        .offset = idxIndex,
                        .lineno = lineno,
                        .colStart = element->columnStart,
                        .colLen = forColLen};
    AddInstruction(loadIdx);
    InstCall forInAdvance = {.inst = Inst_ForInAdvance,
                             .offset = 0,  // patched to the loop exit below
                             .lineno = lineno,
                             .colStart = element->columnStart,
                             .colLen = forColLen};
    AddInstruction(forInAdvance);
    pendingForInAdvanceIndex = CurrentCode().insts.size() - 1;
    InstCall storeIdxNew = {.inst = Inst_StoreLocal,
                            .offset = idxIndex,
                            .lineno = lineno,
                            .colStart = element->columnStart,
                            .colLen = forColLen};
    AddInstruction(storeIdxNew);
    InstCall storeElem = {.inst = Inst_StoreLocal,
                          .offset = elemIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    AddInstruction(storeElem);
    if (elemRouteExtern) {
      // Route the element to the outer binding declared by extern (spec 6.7):
      // the loop head loads the hidden element temp and stores it outward, so
      // body reads and writes of the element name operate on the outer
      // variable and the outer keeps the last iterated value after the loop.
      InstCall loadElemRoute = {.inst = Inst_LoadLocal,
                                .offset = elemIndex,
                                .lineno = lineno,
                                .colStart = element->columnStart,
                                .colLen = forColLen};
      AddInstruction(loadElemRoute);
      EmitExternStore(elemName, lineno, element->columnStart, forColLen);
    }
  } else {
    // Legacy loop head: condition check
    InstCall loadIdx = {.inst = Inst_LoadLocal,
                        .offset = idxIndex,
                        .lineno = lineno,
                        .colStart = element->columnStart,
                        .colLen = forColLen};
    AddInstruction(loadIdx);
    if (isReversed) {
      // idx >= 0
      InstCall loadZeroCheck = {.inst = Inst_LoadConst,
                                .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                                .lineno = lineno,
                                .colStart = element->columnStart,
                                .colLen = forColLen};
      Constant zeroConstCheck;
      zeroConstCheck.type = ConstType_int;
      zeroConstCheck.value.int_ = 0;
      constantPool(CurrentCodeIndex()).emplace_back(zeroConstCheck);
      AddInstruction(loadZeroCheck);
      InstCall compare = {.inst = Inst_Compare,
                          .offset = OpId_GreaterEqual,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
      AddInstruction(compare);
    }

    InstCall jumpFalseInst = {
      .inst = Inst_JumpFalse, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen};
    AddInstruction(jumpFalseInst);
    pendingJumpFalseIndex = CurrentCode().insts.size() - 1;

    // Load array element: array[index]
    EmitIteratorLoad();
    InstCall loadIdx2 = {.inst = Inst_LoadLocal,
                         .offset = idxIndex,
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    AddInstruction(loadIdx2);
    InstCall loadSubscript = {
      .inst = Inst_LoadSubscript, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen};
    AddInstruction(loadSubscript);

    InstCall storeElem = {.inst = Inst_StoreLocal,
                          .offset = elemIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    AddInstruction(storeElem);
    if (elemRouteExtern) {
      // Route the element to the outer binding declared by extern (spec 6.7):
      // the loop head loads the hidden element temp and stores it outward, so
      // body reads and writes of the element name operate on the outer
      // variable and the outer keeps the last iterated value after the loop.
      InstCall loadElemRoute = {.inst = Inst_LoadLocal,
                                .offset = elemIndex,
                                .lineno = lineno,
                                .colStart = element->columnStart,
                                .colLen = forColLen};
      AddInstruction(loadElemRoute);
      EmitExternStore(elemName, lineno, element->columnStart, forColLen);
    }
  }

  pendingBreakJumps_.emplace_back(std::vector<size_t>());
  pendingContinueJumps_.emplace_back(std::vector<size_t>());
  loopTryDepths_.push_back(enclosingTries_.size());
  pendingLoopCodeIndices_.emplace_back(CurrentCodeIndex());

  for (size_t i = 0; i < len; ++i) {
    CallStmtHandler(body[i]);
  }

  // Update counter (this is where continue jumps to on the legacy paths).
  // The T10 unified path advances the cursor inside ForInAdvance, so continue
  // lands directly on the loop head.
  size_t continueTarget = loopStartIndex;
  if (isReversed) {
    const auto incrementIndex = CurrentCode().insts.size();
    continueTarget = incrementIndex;
    InstCall loadIdx3 = {.inst = Inst_LoadLocal,
                         .offset = idxIndex,
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    AddInstruction(loadIdx3);
    InstCall loadOneBC = {.inst = Inst_LoadConst,
                          .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    Constant oneConstBC;
    oneConstBC.type = ConstType_int;
    oneConstBC.value.int_ = 1;
    constantPool(CurrentCodeIndex()).emplace_back(oneConstBC);
    AddInstruction(loadOneBC);
    if (isReversed) {
      InstCall decOne = {
        .inst = Inst_BinarySub, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen};
      AddInstruction(decOne);
    } else {
      InstCall incOne = {
        .inst = Inst_BinaryAdd, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen};
      AddInstruction(incOne);
    }
    InstCall storeIdx2 = {.inst = Inst_StoreLocal,
                          .offset = idxIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    AddInstruction(storeIdx2);
  }

  InstCall jumpBack = {.inst = Inst_Jump,
                       .offset = static_cast<ssize_t>(loopStartIndex),
                       .lineno = lineno,
                       .colStart = element->columnStart,
                       .colLen = forColLen};
  AddInstruction(jumpBack);

  const auto loopExitIndex = CurrentCode().insts.size();
  if (pendingJumpFalseIndex >= 0) {
    CurrentCode().insts[pendingJumpFalseIndex].offset = loopExitIndex;
  }
  if (pendingForInAdvanceIndex >= 0) {
    CurrentCode().insts[pendingForInAdvanceIndex].offset = loopExitIndex;
  }

  auto &breakJumps = pendingBreakJumps_.back();
  for (size_t jumpIdx : breakJumps) {
    CurrentCode().insts[jumpIdx].offset = loopExitIndex;
  }
  auto &continueJumps = pendingContinueJumps_.back();
  for (size_t jumpIdx : continueJumps) {
    CurrentCode().insts[jumpIdx].offset = continueTarget;
  }
  pendingBreakJumps_.pop_back();
  pendingContinueJumps_.pop_back();
  loopTryDepths_.pop_back();
  pendingLoopCodeIndices_.pop_back();

  // Restore an imported module namespace shadowed by the element name: drop
  // the temporary element local so post-loop references resolve to the module
  // again (the frame slot itself stays valid for in-loop upvalue captures).
  if (elemShadowsModuleNamespace) {
    symbolIndexMap(CurrentCodeIndex()).erase(elemName);
  }

  return true;
}

// Helper: check if an expression contains a mutating method call on `iterName`.
// Mutating methods: append, pop, clear, insert, remove, extend, erase, push, shift, unshift.
// Conservative: only checks direct `iterName.method(...)` patterns; does not
// track aliases or nested calls. Returns true if a mutating call is found.
// T9: Specialized lowering for `for elem : range(N)`.
// Semantics match the documented range() behavior (SPEC 5.2.3: the range is
// materialized before the loop starts) and the observable behavior of the
// generic for-in path:
//   - the bound expression is evaluated exactly ONCE into a hidden temp;
//   - a hidden counter drives the iteration and the element slot is re-stored
//     from the counter every iteration, so assigning to the element inside the
//     body neither truncates the loop nor corrupts the iteration state.
// No list is allocated. Only single-arg range with non-reversed iteration is
// supported; other forms fall back to the generic CompileFor path.
bool Compiler::CompileForRangeSingle(StmtConstPtr stmt, ExprConstPtr rangeArg, const std::string &elemName,
                                     ssize_t elemIndex, int lineno, ExprConstPtr element, size_t len,
                                     const StmtConstPtr *body, bool elemRouteExtern) {
  CHECK_IF_NULL(stmt);
  const int forColLen = (element->columnEnd > element->columnStart) ? (element->columnEnd - element->columnStart) : 1;
  const int hiddenSeq = ++forHiddenSeq_;

  // Bound snapshot: evaluate the range argument exactly once into a hidden
  // temp (aligns with the __for_iter_* pattern of the generic path). With
  // materialized-list semantics, body mutations of the bound variable must
  // not extend or shrink the iteration.
  const std::string boundVarName = "__for_iter_" + std::to_string(hiddenSeq) + "_" + elemName;
  ssize_t boundIndex = FindSymbolIndex(boundVarName);
  if (boundIndex == -1) {
    boundIndex = AddSymbol(boundVarName);
  }
  CallExprHandler(rangeArg);
  {
    InstCall storeBound = {.inst = Inst_StoreLocal,
                           .offset = boundIndex,
                           .lineno = lineno,
                           .colStart = element->columnStart,
                           .colLen = forColLen};
    AddInstruction(storeBound);
  }

  // Hidden counter is always int (aligned with the generic path's counter).
  const std::string idxVarName = "__for_idx_" + std::to_string(hiddenSeq) + "_" + elemName;
  ssize_t idxIndex = FindSymbolIndex(idxVarName);
  if (idxIndex == -1) {
    idxIndex = AddSymbol(idxVarName);
  }
  {
    auto &cd = codes_[CurrentCodeIndex()];
    if (static_cast<size_t>(idxIndex) >= cd.varTypes.size()) {
      cd.varTypes.resize(static_cast<size_t>(idxIndex) + 1, End);
    }
    cd.varTypes[static_cast<size_t>(idxIndex)] = ConstType_int;
  }

  // counter = 0
  {
    Constant zeroConst;
    zeroConst.type = ConstType_int;
    zeroConst.value.int_ = 0;
    InstCall loadZero = {.inst = Inst_LoadConst,
                         .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    constantPool(CurrentCodeIndex()).emplace_back(zeroConst);
    AddInstruction(loadZero);
    InstCall storeIdx = {.inst = Inst_StoreLocal,
                         .offset = idxIndex,
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    AddInstruction(storeIdx);
  }

  // Loop head: while counter < bound
  const auto loopStartIndex = CurrentCode().insts.size();
  size_t pendingJumpFalseIndex = 0;
  {
    InstCall loadIdx = {.inst = Inst_LoadLocal,
                        .offset = idxIndex,
                        .lineno = lineno,
                        .colStart = element->columnStart,
                        .colLen = forColLen};
    AddInstruction(loadIdx);
    InstCall loadBound = {.inst = Inst_LoadLocal,
                          .offset = boundIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    AddInstruction(loadBound);
    InstCall compare = {.inst = Inst_Compare,
                        .offset = OpId_LessThan,
                        .lineno = lineno,
                        .colStart = element->columnStart,
                        .colLen = forColLen};
    AddInstruction(compare);
    InstCall jumpFalseInst = {
      .inst = Inst_JumpFalse, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen};
    AddInstruction(jumpFalseInst);
    pendingJumpFalseIndex = CurrentCode().insts.size() - 1;
  }

  // Element re-store: elem = counter on every iteration, like Inst_ForInAdvance
  // re-stores the element on the generic path. Body writes to the element are
  // overwritten by the next iteration instead of feeding back into the loop.
  {
    InstCall loadIdx2 = {.inst = Inst_LoadLocal,
                         .offset = idxIndex,
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    AddInstruction(loadIdx2);
    InstCall storeElem = {.inst = Inst_StoreLocal,
                          .offset = elemIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    AddInstruction(storeElem);
    if (elemRouteExtern) {
      // Route the element to the outer binding declared by extern (spec 6.7):
      // the loop head loads the hidden element temp and stores it outward, so
      // body reads and writes of the element name operate on the outer
      // variable and the outer keeps the last iterated value after the loop.
      InstCall loadElemRoute = {.inst = Inst_LoadLocal,
                                .offset = elemIndex,
                                .lineno = lineno,
                                .colStart = element->columnStart,
                                .colLen = forColLen};
      AddInstruction(loadElemRoute);
      EmitExternStore(elemName, lineno, element->columnStart, forColLen);
    }
  }

  // Loop body
  pendingBreakJumps_.emplace_back(std::vector<size_t>());
  pendingContinueJumps_.emplace_back(std::vector<size_t>());
  loopTryDepths_.push_back(enclosingTries_.size());
  pendingLoopCodeIndices_.emplace_back(CurrentCodeIndex());
  for (size_t i = 0; i < len; ++i) {
    CallStmtHandler(body[i]);
  }

  // Increment (continue target): counter += 1
  const auto incrementIndex = CurrentCode().insts.size();
  {
    InstCall loadIdx3 = {.inst = Inst_LoadLocal,
                         .offset = idxIndex,
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    AddInstruction(loadIdx3);
    Constant oneConst;
    oneConst.type = ConstType_int;
    oneConst.value.int_ = 1;
    InstCall loadOne = {.inst = Inst_LoadConst,
                        .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                        .lineno = lineno,
                        .colStart = element->columnStart,
                        .colLen = forColLen};
    constantPool(CurrentCodeIndex()).emplace_back(oneConst);
    AddInstruction(loadOne);
    InstCall incOne = {
      .inst = Inst_BinaryAdd, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen};
    AddInstruction(incOne);
    InstCall storeIdx2 = {.inst = Inst_StoreLocal,
                          .offset = idxIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    AddInstruction(storeIdx2);
  }

  InstCall jumpBack = {.inst = Inst_Jump,
                       .offset = static_cast<ssize_t>(loopStartIndex),
                       .lineno = lineno,
                       .colStart = element->columnStart,
                       .colLen = forColLen};
  AddInstruction(jumpBack);

  // Patch loop exit and break/continue jumps
  const auto loopExitIndex = CurrentCode().insts.size();
  CurrentCode().insts[pendingJumpFalseIndex].offset = loopExitIndex;
  auto &breakJumps = pendingBreakJumps_.back();
  for (size_t jumpIdx : breakJumps) {
    CurrentCode().insts[jumpIdx].offset = loopExitIndex;
  }
  // Patch continue jumps to increment block
  auto &continueJumps = pendingContinueJumps_.back();
  for (size_t jumpIdx : continueJumps) {
    CurrentCode().insts[jumpIdx].offset = incrementIndex;
  }
  pendingBreakJumps_.pop_back();
  pendingContinueJumps_.pop_back();
  loopTryDepths_.pop_back();
  pendingLoopCodeIndices_.pop_back();

  return true;
}

bool Compiler::CompileBreak(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Break) {
    return false;
  }

  // break must belong to a loop compiled in THIS code object. A nested or
  // anonymous function inside a loop body opens a new code object while the
  // enclosing loop's pending stacks stay alive; letting break through would
  // record the jump against the inner code and have the outer loop patch an
  // arbitrary instruction offset in the outer code object (runtime corruption).
  //
  // Leave only the tries opened inside this loop, innermost first: pop their
  // still-live handlers and inline their finally bodies so the finally runs
  // on this exit path too. Tries that WRAP the loop keep their handlers: the
  // loop exit is still lexically inside them, so their protection must stay
  // armed for the code after the loop.
  if (pendingBreakJumps_.empty() || loopTryDepths_.empty() || pendingLoopCodeIndices_.back() != CurrentCodeIndex()) {
    ReportError(parser_->filename(), stmt->lineStart, stmt->columnStart, "break statement not inside a loop");
    exit(EXIT_FAILURE);
  }
  const size_t loopEntryDepth = loopTryDepths_.back();
  for (size_t ti = enclosingTries_.size(); ti-- > loopEntryDepth;) {
    EnclosingTry &layer = enclosingTries_[ti];
    const size_t liveHandlers = layer.activeHandlers;
    for (size_t i = 0; i < liveHandlers; ++i) {
      AddInstruction(
        {.inst = Inst_TryExit, .offset = 0, .lineno = stmt->lineStart, .colStart = stmt->columnStart, .colLen = 0});
    }
    if (layer.hasFinally && liveHandlers > 0) {
      layer.activeHandlers = 0;
      const auto &tryStmt = layer.tryStmt->stmt.Try;
      for (size_t i = 0; i < tryStmt.finallyLen; ++i) {
        ++finallyBodyDepth_;
        CallStmtHandler(tryStmt.finallyBody[i]);
        --finallyBodyDepth_;
      }
      layer.activeHandlers = liveHandlers;
    }
  }
  // Generate jump to loop exit
  // The actual jump target will be patched by the enclosing loop (while/for)
  // We use a placeholder offset that will be fixed up later
  int breakColLen = stmt->columnEnd - stmt->columnStart;
  if (breakColLen < 1) {
    breakColLen = 1;
  }
  InstCall jumpToExit = {
    .inst = Inst_Jump, .offset = -1, .lineno = stmt->lineStart, .colStart = stmt->columnStart, .colLen = breakColLen};
  AddInstruction(jumpToExit);

  // Track this jump instruction for later patching
  // Store in a pendingBreakJumps_ list that the loop will resolve
  pendingBreakJumps_.back().emplace_back(CurrentCode().insts.size() - 1);

  return true;
}

bool Compiler::CompileContinue(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Continue) {
    return false;
  }

  // Same code-object ownership rule as break: continue inside a nested or
  // anonymous function must not reach the enclosing loop's pending stacks.
  //
  // Leave only the tries opened inside this loop, innermost first: pop their
  // still-live handlers and inline their finally bodies so the finally runs
  // on this exit path too. Tries that WRAP the loop keep their handlers: the
  // loop condition/increment is still lexically inside them, so their
  // protection must stay armed.
  if (pendingContinueJumps_.empty() || loopTryDepths_.empty() || pendingLoopCodeIndices_.back() != CurrentCodeIndex()) {
    ReportError(parser_->filename(), stmt->lineStart, stmt->columnStart, "continue statement not inside a loop");
    exit(EXIT_FAILURE);
  }
  const size_t loopEntryDepth = loopTryDepths_.back();
  for (size_t ti = enclosingTries_.size(); ti-- > loopEntryDepth;) {
    EnclosingTry &layer = enclosingTries_[ti];
    const size_t liveHandlers = layer.activeHandlers;
    for (size_t i = 0; i < liveHandlers; ++i) {
      AddInstruction(
        {.inst = Inst_TryExit, .offset = 0, .lineno = stmt->lineStart, .colStart = stmt->columnStart, .colLen = 0});
    }
    if (layer.hasFinally && liveHandlers > 0) {
      layer.activeHandlers = 0;
      const auto &tryStmt = layer.tryStmt->stmt.Try;
      for (size_t i = 0; i < tryStmt.finallyLen; ++i) {
        ++finallyBodyDepth_;
        CallStmtHandler(tryStmt.finallyBody[i]);
        --finallyBodyDepth_;
      }
      layer.activeHandlers = liveHandlers;
    }
  }
  // Generate jump to loop condition/increment
  // The actual jump target will be patched by the enclosing loop (while/for)
  int continueColLen = stmt->columnEnd - stmt->columnStart;
  if (continueColLen < 1) {
    continueColLen = 1;
  }
  InstCall jumpToLoop = {.inst = Inst_Jump,
                         .offset = -1,
                         .lineno = stmt->lineStart,
                         .colStart = stmt->columnStart,
                         .colLen = continueColLen};
  AddInstruction(jumpToLoop);

  // Track this jump instruction for later patching
  pendingContinueJumps_.back().emplace_back(CurrentCode().insts.size() - 1);

  return true;
}

bool Compiler::CompilePass(StmtConstPtr stmt) {
  LOG_D << ToString(stmt);
  // Pass is a no-op statement, no bytecode needed
  return true;
}

void Compiler::StabilizeModuleCodes(std::vector<Code> &moduleCodes) {
  for (auto &code : moduleCodes) {
    for (auto &cons : code.constants) {
      if (cons.type == ConstType_str || cons.type == ConstType_fstr) {
        if (cons.value.str != nullptr) {
          code.stringPool.emplace_back(ConstantString(cons));
          cons.value.str = code.stringPool.back().c_str();
        }
      } else if (cons.type == ConstType_bytes) {
        if (cons.value.str != nullptr) {
          code.stringPool.emplace_back(cons.value.str, cons.strLen);
          cons.value.str = code.stringPool.back().c_str();
        }
      }
    }
    for (auto &cons : code.argDefaults) {
      if (cons.type == ConstType_str || cons.type == ConstType_fstr) {
        if (cons.value.str != nullptr) {
          code.stringPool.emplace_back(ConstantString(cons));
          cons.value.str = code.stringPool.back().c_str();
        }
      } else if (cons.type == ConstType_bytes) {
        if (cons.value.str != nullptr) {
          code.stringPool.emplace_back(cons.value.str, cons.strLen);
          cons.value.str = code.stringPool.back().c_str();
        }
      }
    }
  }
}

// Compute per-class initializer tables (attribute names + has-default flags)
// for every class in a module's codes. Consumed by the imported-class
// construction paths so argument counts and bare-attribute coverage are
// validated at compile time; derived from serialized state (symbols,
// constants, insts, classMethodNames), so cache-loaded modules get the same
// tables as freshly compiled ones.
static void ComputeImportedClassInits(const std::vector<Code> &codes,
                                      std::unordered_map<std::string, compiler::ImportedClassInit> &out) {
  for (const auto &code : codes) {
    if (code.type != CodeClass) {
      continue;
    }
    compiler::ImportedClassInit init;
    for (size_t si = 0; si < code.symbols.size(); ++si) {
      const auto &sym = code.symbols[si];
      if (code.classMethodNames.count(sym) > 0) {
        continue;  // Methods are not initializer slots
      }
      // Find this symbol's StoreLocal, if any; a DefineClass/DefineFunc right
      // before it marks a nested class / method slot rather than an attribute.
      bool hasStore = false;
      bool isSlotForCallable = false;
      for (size_t ii = 0; ii < code.insts.size(); ++ii) {
        if ((code.insts[ii].inst == Inst_StoreLocal || code.insts[ii].inst == Inst_StoreLocalFast) &&
            static_cast<size_t>(code.insts[ii].offset) == si) {
          hasStore = true;
          if (ii > 0 && (code.insts[ii - 1].inst == Inst_DefineClass || code.insts[ii - 1].inst == Inst_DefineFunc)) {
            isSlotForCallable = true;
          }
          break;
        }
      }
      if (isSlotForCallable) {
        continue;
      }
      bool hasConst = si < code.constants.size() && code.constants[si].type != End;
      init.attrNames.push_back(sym);
      init.hasDefault.push_back(hasConst || hasStore);
    }
    out[code.name] = std::move(init);
  }
}

bool Compiler::CompileImport(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Import) {
    return false;
  }

  // Get module name
  if (stmt->stmt.Import.moduleName == nullptr || stmt->stmt.Import.moduleName->type != ExprType_Name) {
    return false;
  }

  std::string moduleName = *stmt->stmt.Import.moduleName->expr.Name.identifier;
  const auto lineno = stmt->lineStart;

  // Extract namespace name (last segment after /, or moduleName if no path)
  std::string namespaceName = moduleName;
  size_t lastSlash = moduleName.find_last_of('/');
  if (lastSlash != std::string::npos) {
    namespaceName = moduleName.substr(lastSlash + 1);
  }

  const std::string *symbolName = nullptr;
  if (stmt->stmt.Import.symbolName != nullptr && stmt->stmt.Import.symbolName->type == ExprType_Name) {
    symbolName = stmt->stmt.Import.symbolName->expr.Name.identifier;
  }

  const std::string *alias = nullptr;
  if (stmt->stmt.Import.alias != nullptr && stmt->stmt.Import.alias->type == ExprType_Name) {
    alias = stmt->stmt.Import.alias->expr.Name.identifier;
  }

  ExprConstPtr initializerList = stmt->stmt.Import.initializerList;
  bool isSingleSymbolImport = (symbolName != nullptr);
  std::string bindName =
    isSingleSymbolImport ? ((alias != nullptr) ? *alias : *symbolName) : ((alias != nullptr) ? *alias : namespaceName);

  // Bind the namespace/symbol name to the FINAL module name for this import.
  // Every registration goes through this one helper so the maps can never
  // hold the raw import spelling ("../box") while lookups use the canonical
  // id ("__alc_parent_dir__/box") -- that mismatch is what broke cross-module
  // class and function resolution. Called once per import path, after the
  // module name has settled.
  auto bindImportName = [&](const std::string &finalModuleName) {
    importedNamespaceToModule_[bindName] = finalModuleName;
    if (!isSingleSymbolImport) {
      moduleAliasToName_[bindName] = finalModuleName;
    }
  };

  int importColLen = stmt->columnEnd - stmt->columnStart;
  if (importColLen < 1) {
    importColLen = 1;
  }

  auto emitImport = [&]() {
    // Emit module name string constant for ImportModule
    Constant moduleNameConst;
    moduleNameConst.type = ConstType_str;
    moduleNameConst.value.str = InternString(moduleName);
    ssize_t moduleNameConstIndex = static_cast<ssize_t>(CurrentCode().constants.size());
    CurrentCode().constants.emplace_back(moduleNameConst);

    // Push initializer pairs onto stack (before ImportModule instruction)
    size_t initializerPairCount = 0;
    if (initializerList != nullptr) {
      if (isSingleSymbolImport) {
        ReportError(parser_->filename(), lineno, stmt->columnStart,
                    "symbol import does not support module initializer");
        exit(EXIT_FAILURE);
      }
      if (initializerList->type == ExprType_List) {
        const auto &listExpr = initializerList->expr.List;
        for (size_t i = 0; i < listExpr.len; ++i) {
          ExprConstPtr elem = listExpr.values[i];
          if (elem == nullptr || elem->type != ExprType_Call || elem->expr.Call.function == nullptr ||
              elem->expr.Call.function->type != ExprType_Name) {
            ReportError(parser_->filename(), lineno, stmt->columnStart, "invalid module initializer");
            exit(EXIT_FAILURE);
          }
          const auto &varName = *elem->expr.Call.function->expr.Name.identifier;
          Constant nameConst;
          nameConst.type = ConstType_str;
          nameConst.value.str = InternString(varName);
          ssize_t constIndex = CurrentCode().constants.size();
          CurrentCode().constants.emplace_back(nameConst);
          InstCall loadName = {.inst = Inst_LoadConst,
                               .offset = constIndex,
                               .lineno = lineno,
                               .colStart = stmt->columnStart,
                               .colLen = importColLen};
          AddInstruction(loadName);
          CallExprHandler(elem->expr.Call.list);
          ++initializerPairCount;
        }
      }
    }

    // Fused ImportModule: offset packs (constIdx << 20) | pairCount
    ssize_t packedOffset =
      (static_cast<ssize_t>(moduleNameConstIndex) << 20) | static_cast<ssize_t>(initializerPairCount);
    InstCall importModule = {.inst = Inst_ImportModule,
                             .offset = packedOffset,
                             .lineno = lineno,
                             .colStart = stmt->columnStart,
                             .colLen = importColLen};
    AddInstruction(importModule);

    if (isSingleSymbolImport) {
      ssize_t attrIndex = AddSymbol(*symbolName);
      InstCall loadAttr = {.inst = Inst_LoadAttr,
                           .offset = attrIndex,
                           .lineno = lineno,
                           .colStart = stmt->columnStart,
                           .colLen = importColLen};
      AddInstruction(loadAttr);
    }

    ssize_t bindIndex = FindSymbolIndex(bindName);
    if (bindIndex == -1) {
      bindIndex = AddSymbol(bindName);
      CurrentCode().localDeclNames.insert(bindName);
      NoteModuleFuncRebind(bindName);
    }
    InstCall store = {.inst = Inst_StoreLocal,
                      .offset = bindIndex,
                      .lineno = lineno,
                      .colStart = stmt->columnStart,
                      .colLen = importColLen};
    AddInstruction(store);
    // A module import whose bound name collides with an intrinsic (e.g.
    // `import x/input` binding the name `input`) shadows the intrinsic for
    // the whole module, same as a module-level assignment would. Register the
    // slot so CompileName emits LoadLocal/LoadGlobal instead of LoadIntrin.
    if (CurrentCode().type == CodeModule && bindIndex >= 0 && bindIndex < intrinsicSize_) {
      moduleScopeShadowedIntrinsics_.insert(bindIndex);
    }
    // Function-scope import binding an intrinsic name (e.g. `import
    // mod.Add as sum`): record the name so CompileCall skips the
    // intrinsic fast-path and loads the imported local instead.
    if (CurrentCode().type != CodeModule) {
      auto gidx = FindGlobalSymbolIndex(bindName);
      if (gidx != -1 && gidx < intrinsicSize_) {
        functionShadowedIntrinsics_.insert(bindName);
      }
    }
  };

  auto existingModuleIter = sharedModuleData_->infos.find(moduleName);
  if (existingModuleIter != sharedModuleData_->infos.end()) {
    // infos keys are canonical ids, so a hit here means the raw import
    // spelling already matches; bind under it before either early return.
    bindImportName(moduleName);
    if (existingModuleIter->second.isNative) {
      if (!isSingleSymbolImport) {
        nativeNamespaceImports_[bindName] = moduleName;
      }
      // Native module: re-emit LoadConst + ImportNativeModule + StoreLocal
      auto emitNativeImport = [&]() {
        Constant nameConst;
        nameConst.type = ConstType_str;
        nameConst.value.str = InternString(moduleName);
        ssize_t constIndex = static_cast<ssize_t>(CurrentCode().constants.size());
        CurrentCode().constants.emplace_back(nameConst);
        AddInstruction({.inst = Inst_LoadConst,
                        .offset = constIndex,
                        .lineno = lineno,
                        .colStart = stmt->columnStart,
                        .colLen = importColLen});

        AddInstruction({.inst = Inst_ImportNativeModule,
                        .offset = 0,
                        .lineno = lineno,
                        .colStart = stmt->columnStart,
                        .colLen = importColLen});

        ssize_t bindIndex = FindSymbolIndex(bindName);
        if (bindIndex == -1) {
          bindIndex = AddSymbol(bindName);
          CurrentCode().localDeclNames.insert(bindName);
          NoteModuleFuncRebind(bindName);
        }
        AddInstruction({.inst = Inst_StoreLocal,
                        .offset = bindIndex,
                        .lineno = lineno,
                        .colStart = stmt->columnStart,
                        .colLen = importColLen});
        if (CurrentCode().type == CodeModule && bindIndex >= 0 && bindIndex < intrinsicSize_) {
          moduleScopeShadowedIntrinsics_.insert(bindIndex);
        }
        if (CurrentCode().type != CodeModule) {
          auto gidx = FindGlobalSymbolIndex(bindName);
          if (gidx != -1 && gidx < intrinsicSize_) {
            functionShadowedIntrinsics_.insert(bindName);
          }
        }
      };
      emitNativeImport();
      LOG_D << "Native module '" << moduleName << "' re-imported (cached at VM level)";
      return true;
    }
    emitImport();
    // Register class alias for imported class symbol
    if (symbolName != nullptr) {
      auto infoIter = sharedModuleData_->infos.find(moduleName);
      if (infoIter != sharedModuleData_->infos.end() && infoIter->second.classNames.count(*symbolName) > 0) {
        aliasToClass_[bindName] = *symbolName;
        importedClassInits_[bindName] = infoIter->second.classInits[*symbolName];
      }
    }
    LOG_D << "Module '" << moduleName << "' imported from existing module code";
    return true;
  }

  std::string moduleFile = moduleLoader_->FindModuleFile(moduleName, filename_);
  if (moduleFile.empty()) {
    LOG_E << "Module '" << moduleName << "' not found";
    ReportError(parser_->filename(), lineno, stmt->columnStart, "module '" + moduleName + "' not found");
    exit(EXIT_FAILURE);
  }

  // Normalize the path for dedup (resolves ../../ relative segments)
  std::string canonicalFile = std::filesystem::weakly_canonical(moduleFile).string();

  // Dedup by canonical file path: check if same .al file was already imported under a different name.
  // The moduleFilePathToName_ map stores canonical-module-name (relative to entryDir, without .al suffix)
  // so that all imports of the same physical file produce the same canonical module name.
  // When dedup triggers, moduleName is overridden with the stored canonical name,
  // ensuring Inst_ImportModule emits a consistent name for VM deduplication.
  {
    auto dedupIter = moduleFilePathToName_->find(canonicalFile);
    if (dedupIter != moduleFilePathToName_->end() && dedupIter->second != moduleName) {
      LOG_D << "Module '" << moduleName << "' reuses '" << dedupIter->second << "' (compiler file-path dedup)";
      moduleName = dedupIter->second;
      bindImportName(moduleName);
      emitImport();
      // Register class alias for imported class symbol. Without this, a
      // single-symbol class import whose module was already compiled under a
      // different relative path spelling loses the class binding, and bare
      // calls to the alias fall through to same-name methods (SPEC 7.5.7
      // requires a known class name to outrank methods).
      if (symbolName != nullptr) {
        auto infoIter = sharedModuleData_->infos.find(moduleName);
        if (infoIter != sharedModuleData_->infos.end() && infoIter->second.classNames.count(*symbolName) > 0) {
          aliasToClass_[bindName] = *symbolName;
          importedClassInits_[bindName] = infoIter->second.classInits[*symbolName];
        }
      }
      return true;
    }
  }

  // Compute canonical module name for .al source modules only.
  // For native shared libraries and pre-compiled .alc modules, keep the
  // original moduleName (they are resolved by name at runtime, not by file
  // path). Any platform's shared-library extension counts as native: module
  // trees and fixtures may carry a foreign platform's extension.
  // The canonical name is the entry-anchored, entry-relative path (with ".."
  // segments encoded via "__alc_parent_dir__"), see CanonicalModuleId. This
  // gives every physical module a unique id regardless of the import spelling,
  // and matches the cache path (ModuleCacheFilePath) used at runtime.
  bool isNativeModule = ModuleLoader::HasNativeLibExt(moduleFile);
  bool isAlcModule = moduleFile.size() >= 4 && moduleFile.substr(moduleFile.size() - 4) == ".alc";

  if (!isNativeModule && !isAlcModule) {
    std::string canonicalModName = CanonicalModuleId(canonicalFile, rootEntryDirectory_);
    if (canonicalModName.empty()) {
      canonicalModName = moduleName;
    }
    (*moduleFilePathToName_)[canonicalFile] = canonicalModName;
    moduleName = canonicalModName;
  } else {
    (*moduleFilePathToName_)[canonicalFile] = moduleName;
  }

  // The module name has settled (canonical id for source modules, raw name
  // for native/.alc modules resolved by name); bind the namespace/symbol
  // name to it. Single registration point for freshly compiled modules.
  bindImportName(moduleName);

  // Check if this is a native .so module (isNativeModule/isAlcModule already computed above)
  if (isNativeModule) {
    if (!isSingleSymbolImport) {
      nativeNamespaceImports_[bindName] = moduleName;
    }
    // Native module: emit LoadConst(moduleName) + ImportNativeModule(pairCount)
    // No bytecode compilation needed
    auto emitNativeImport = [&]() {
      // Load module name as string constant
      Constant nameConst;
      nameConst.type = ConstType_str;
      nameConst.value.str = InternString(moduleName);
      ssize_t constIndex = static_cast<ssize_t>(CurrentCode().constants.size());
      CurrentCode().constants.emplace_back(nameConst);
      AddInstruction({.inst = Inst_LoadConst,
                      .offset = constIndex,
                      .lineno = lineno,
                      .colStart = stmt->columnStart,
                      .colLen = importColLen});

      // Push initializer name/value pairs
      size_t initializerPairCount = 0;
      if (initializerList != nullptr) {
        if (initializerList->type == ExprType_List) {
          initializerPairCount = initializerList->expr.List.len;
          for (size_t i = 0; i < initializerPairCount; ++i) {
            ExprConstPtr pairExpr = initializerList->expr.List.values[i];
            if (pairExpr != nullptr && pairExpr->type == ExprType_Call) {
              CallExprHandler(pairExpr->expr.Call.function);
              CallExprHandler(pairExpr->expr.Call.list);
            }
          }
        } else {
          initializerPairCount = 1;
          if (initializerList->type == ExprType_Call) {
            CallExprHandler(initializerList->expr.Call.function);
            CallExprHandler(initializerList->expr.Call.list);
          }
        }
      }

      // Import native module
      AddInstruction({.inst = Inst_ImportNativeModule,
                      .offset = static_cast<ssize_t>(initializerPairCount),
                      .lineno = lineno,
                      .colStart = stmt->columnStart,
                      .colLen = importColLen});

      // Store result with bindName
      ssize_t bindIndex = FindSymbolIndex(bindName);
      if (bindIndex == -1) {
        bindIndex = AddSymbol(bindName);
        CurrentCode().localDeclNames.insert(bindName);
        NoteModuleFuncRebind(bindName);
      }
      InstCall store = {.inst = Inst_StoreLocal,
                        .offset = bindIndex,
                        .lineno = lineno,
                        .colStart = stmt->columnStart,
                        .colLen = importColLen};
      AddInstruction(store);
    };

    // Cache module info
    ModuleInfo info;
    info.isNative = true;
    info.nativePath = moduleFile;
    sharedModuleData_->infos[moduleName] = info;

    emitNativeImport();
    LOG_D << "Native module '" << moduleName << "' import emitted";
    return true;
  }

  // Handle .alc stdlib modules: emit ImportModule without source compilation
  // The VM will dynamically load the .alc at runtime
  if (isAlcModule) {
    LOG_D << "Detected .alc module: " << moduleFile;
    // Store module info (minimal -- no exported symbols known at compile time)
    {
      ModuleInfo info;
      info.isAlc = true;
      info.isNative = false;
      info.nativePath = moduleFile;
      sharedModuleData_->infos[moduleName] = info;
    }

    emitImport();
    LOG_D << "Pre-compiled .alc module '" << moduleName << "' import emitted";
    return true;
  }

  // Check for circular import: if module is already being compiled, report error with full chain
  if (compilingModules_.find(moduleName) != compilingModules_.end()) {
    // Build circular import chain message
    std::stringstream chainMsg;
    chainMsg << "circular import detected:\n";
    chainMsg << "  Import chain: ";
    for (size_t i = 0; i < compilingModulePath_.size(); ++i) {
      chainMsg << compilingModulePath_[i];
      if (i < compilingModulePath_.size() - 1) {
        chainMsg << " -> ";
      }
    }
    chainMsg << " -> " << moduleName << " (circular)\n";
    chainMsg << "  Module '" << moduleName << "' is already being compiled, creating a circular dependency.";

    LOG_E << "Circular import detected: module '" << moduleName << "' creates circular dependency";
    ReportError(parser_->filename(), lineno, stmt->columnStart, chainMsg.str());
    exit(EXIT_FAILURE);
  }

  LOG_D << "Loading module: " << moduleName << " from " << moduleFile;

  // Check bytecode cache before compiling
  std::vector<Code> cachedCodes;
  CachedHeader cachedHeader;
  bool useCache = false;

  if (bytecodeCache_ != nullptr) {
    std::string cachePath = bytecodeCache_->GetCachePath(moduleName, moduleFile, rootEntryDirectory_);
    if (bytecodeCache_->IsValid(cachePath, moduleFile)) {
      if (bytecodeCache_->Load(cachePath, cachedCodes, cachedHeader)) {
        useCache = true;
        LOG_D << "Loaded module '" << moduleName << "' from bytecode cache: " << cachePath;
      }
    }
  }

  if (!useCache) {
    // Mark module as being compiled (for circular import detection)
    compilingModules_.insert(moduleName);
    compilingModulePath_.push_back(moduleName);

    // Compile the imported module independently.
    // Module codes stay independent -- not merged into main program codes_.
    // VM will load module codes dynamically at runtime via ImportModule.
    // Use canonicalFile (already normalized) so code.name and code.sourceFile
    // are canonical paths, avoiding "module not found" errors from unresolved
    // relative segments (e.g., "tests/../agent/events.al").
    Compiler moduleCompiler(canonicalFile, false, false, true, true);
    moduleCompiler.currentModuleName_ = moduleName;
    moduleCompiler.moduleFilePathToName_ = moduleFilePathToName_;
    moduleCompiler.sharedModuleData_ = sharedModuleData_;
    moduleCompiler.rootEntryDirectory_ = rootEntryDirectory_;
    if (!rootEntryDirectory_.empty()) {
      moduleCompiler.AddModuleImportPath(rootEntryDirectory_);
    }
    moduleCompiler.Compile();

    // Store module info with private flags from module's top-level code symbols
    {
      ModuleInfo info;
      const auto &moduleTopCode = moduleCompiler.codes()[0];
      for (size_t si = 0; si < moduleTopCode.symbols.size(); ++si) {
        info.varNames.emplace_back(moduleTopCode.symbols[si]);
        info.varPrivate.emplace_back(si < moduleTopCode.symbolPrivate.size() ? moduleTopCode.symbolPrivate[si] : false);
      }
      // Extract class names from compiled module codes
      for (size_t ci = 1; ci < moduleCompiler.codes().size(); ++ci) {
        if (moduleCompiler.codes()[ci].type == CodeClass) {
          info.classNames.insert(moduleCompiler.codes()[ci].name);
        }
      }
      // Extract top-level function names so module-qualified calls from other
      // units (mod.func(..)) resolve at compile time (LoadAttr + DoCall)
      // instead of runtime method dispatch. Bytecode-cached modules skip this
      // extraction and keep using the method-dispatch path.
      for (const auto &fn : moduleCompiler.funcNameToCodeIndex_) {
        info.funcNames.insert(fn.first);
      }
      ComputeImportedClassInits(moduleCompiler.codes(), info.classInits);
      sharedModuleData_->infos[moduleName] = info;
    }

    // Remove from compiling set after compilation completes
    compilingModules_.erase(moduleName);
    compilingModulePath_.pop_back();

    // Store module codes for PreLoadModules (avoids runtime re-compilation)
    // Stabilize string pointers into each Code's stringPool before storing
    // (moduleCompiler is a local -- its pool dies after this scope)
    auto &codes = sharedModuleData_->codes[moduleName];
    codes = moduleCompiler.codes();
    StabilizeModuleCodes(codes);

    // Save module's own codes to .alc cache (module-local indices, no sub-imports)
    if (bytecodeCache_ != nullptr && !moduleCompiler.codes().empty()) {
      std::string cachePath = bytecodeCache_->GetCachePath(moduleName, moduleFile, rootEntryDirectory_);
      bytecodeCache_->Save(cachePath, moduleCompiler.codes(), moduleName, moduleFile);
      LOG_D << "Saved module '" << moduleName << "' to bytecode cache: " << cachePath;
    }

    // Emit ImportModule -- VM will dynamically load this module at runtime
    emitImport();
    // Register class alias for imported class symbol
    if (symbolName != nullptr) {
      auto infoIter = sharedModuleData_->infos.find(moduleName);
      if (infoIter != sharedModuleData_->infos.end() && infoIter->second.classNames.count(*symbolName) > 0) {
        aliasToClass_[bindName] = *symbolName;
        importedClassInits_[bindName] = infoIter->second.classInits[*symbolName];
      }
    }

    LOG_D << "Module '" << moduleName << "' imported (non-cache path)";
    return true;
  }

  // Cache path: module codes loaded from .alc cache, not merged into main codes
  // Store module info
  {
    ModuleInfo info;
    const auto &cachedTopCode = cachedCodes[0];
    for (size_t si = 0; si < cachedTopCode.symbols.size(); ++si) {
      info.varNames.emplace_back(cachedTopCode.symbols[si]);
      info.varPrivate.emplace_back(si < cachedTopCode.symbolPrivate.size() ? cachedTopCode.symbolPrivate[si] : false);
    }
    for (size_t ci = 1; ci < cachedCodes.size(); ++ci) {
      if (cachedCodes[ci].type == CodeClass) {
        info.classNames.insert(cachedCodes[ci].name);
      }
    }
    ComputeImportedClassInits(cachedCodes, info.classInits);
    sharedModuleData_->infos[moduleName] = info;
  }
  // Store module codes for PreLoadModules (avoids runtime re-compilation)
  sharedModuleData_->codes[moduleName] = cachedCodes;
  // Stabilize string pointers (BytecodeCache's stablePool_ is local to cache-load scope)
  StabilizeModuleCodes(sharedModuleData_->codes[moduleName]);
  // Emit ImportModule -- VM will dynamically load this module at runtime
  emitImport();
  // Register class alias for imported class symbol
  if (symbolName != nullptr) {
    auto infoIter = sharedModuleData_->infos.find(moduleName);
    if (infoIter != sharedModuleData_->infos.end() && infoIter->second.classNames.count(*symbolName) > 0) {
      aliasToClass_[bindName] = *symbolName;
      importedClassInits_[bindName] = infoIter->second.classInits[*symbolName];
    }
  }
  LOG_D << "Module '" << moduleName << "' imported from cache";

  return true;
}

bool Compiler::CompileStdCin(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_StdCin) {
    return false;
  }
  // Handle stdin variable.
  const auto &in = stmt->stmt.StdCin.value;
  if (in->type != ExprType_Name) {
    return false;
  }
  const auto &name = *in->expr.Name.identifier;
  const auto lineno = in->lineStart;
  int cinColLen = in->columnEnd - in->columnStart;
  if (cinColLen < 1) {
    cinColLen = 1;
  }
  const auto index = FindSymbolIndex(name);
  InstCall stdcin = {.inst = Inst_StdCin,
                     .offset = (index == -1 ? static_cast<ssize_t>(symbolPool(CurrentCodeIndex()).size()) : index),
                     .lineno = lineno,
                     .colStart = in->columnStart,
                     .colLen = cinColLen};
  if (index == -1) {  // Not used before.
    AddSymbol(name);
  }
  // StdCin stores the read line into this slot: a real local binding even
  // when the pool entry pre-existed as an attribute name string.
  CurrentCode().localDeclNames.insert(name);
  NoteModuleFuncRebind(name);
  AddInstruction(stdcin);
  return true;
}

bool Compiler::CompileStdCout(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_StdCout) {
    return false;
  }
  // Handle stdout value.
  const auto &stdoutVal = stmt->stmt.StdCout.value;
  CallExprHandler(stdoutVal);
  // Make stdout instruction.
  const auto lineno = stdoutVal->lineStart;
  int coutColLen = stdoutVal->columnEnd - stdoutVal->columnStart;
  if (coutColLen < 1) {
    coutColLen = 1;
  }
  InstCall stdcout = {
    .inst = Inst_StdCout, .offset = 0, .lineno = lineno, .colStart = stdoutVal->columnStart, .colLen = coutColLen};
  AddInstruction(stdcout);
  return true;
}

bool Compiler::CompileTry(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Try) {
    return false;
  }
  const auto &tryStmt = stmt->stmt.Try;
  const auto tryLineno = stmt->lineStart;
  int tryColLen = stmt->columnEnd - stmt->columnStart;
  if (tryColLen < 1) {
    tryColLen = 1;
  }
  const size_t catchCount = tryStmt.catchCount;
  const bool hasFinally = (tryStmt.finallyLen > 0);
  // Total number of exception handlers pushed onto the VM stack: one per catch
  // clause plus one for the finally handler (if any). tryDepth_ must track this
  // exact count so return/break/continue emit enough Inst_TryExit to avoid
  // leaking handlers (which would otherwise corrupt later exception routing).
  const size_t handlerCount = catchCount + (hasFinally ? 1 : 0);

  // Track this try for return/break/continue exits (see EnclosingTry).
  enclosingTries_.push_back(EnclosingTry{
    .tryStmt = stmt, .handlerCount = handlerCount, .activeHandlers = handlerCount, .hasFinally = hasFinally});

  // Compute catch variable symbol indices upfront
  std::vector<ssize_t> catchVarIndices(catchCount, -1);
  for (size_t i = 0; i < catchCount; ++i) {
    if (tryStmt.catchVars[i] != nullptr) {
      const auto &varName = *tryStmt.catchVars[i]->expr.Name.identifier;
      ssize_t symIdx = FindSymbolIndex(varName);
      if (symIdx == -1) {
        AddSymbol(varName);
        symIdx = FindSymbolIndex(varName);
      }
      // The catch clause stores the exception into this slot: a real local,
      // even when the pool entry pre-existed as an attribute name string.
      CurrentCode().localDeclNames.insert(varName);
      NoteModuleFuncRebind(varName);
      catchVarIndices[i] = symIdx;
    }
  }

  // --- Push exception handlers (outermost first) ---
  //   finally handler (if hasFinally) -> outermost (last resort)
  //   catch_N -> middle
  //   ...
  //   catch_0 (innermost) -> innermost = first tried

  std::vector<ssize_t> catchEnterIndices(catchCount, -1);
  ssize_t finallyEnterIndex = -1;
  if (hasFinally) {
    InstCall fe = {
      .inst = Inst_TryEnter, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen};
    finallyEnterIndex = CurrentCode().insts.size();
    AddInstruction(fe);
  }
  for (size_t i = catchCount; i > 0; --i) {
    size_t ci = i - 1;
    InstCall ce = {
      .inst = Inst_TryEnter, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen};
    catchEnterIndices[ci] = CurrentCode().insts.size();
    AddInstruction(ce);
  }

  // --- Compile try body ---
  // Save/restore style instead of +/-: a return inside the body consumes the
  // live-handler count (via the enclosingTries_ exit loop), and the restore
  // must not depend on the body leaving tryDepth_ untouched.
  const size_t savedTryDepthAtBody = tryDepth_;
  tryDepth_ = savedTryDepthAtBody + handlerCount;
  for (size_t i = 0; i < tryStmt.tryLen; ++i) {
    CallStmtHandler(tryStmt.tryBody[i]);
  }
  tryDepth_ = savedTryDepthAtBody;

  // --- Normal path: pop all catch handlers + finally handler, inline finally, jump past ---
  for (size_t i = 0; i < handlerCount; ++i) {
    AddInstruction(
      {.inst = Inst_TryExit, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});
  }
  if (hasFinally) {
    // Handlers are popped above; while the copy compiles, a return/break
    // inside it must not re-inline this try's finally (it IS the finally).
    enclosingTries_.back().activeHandlers = 0;
    for (size_t i = 0; i < tryStmt.finallyLen; ++i) {
      ++finallyBodyDepth_;
      CallStmtHandler(tryStmt.finallyBody[i]);
      --finallyBodyDepth_;
    }
  }
  size_t jumpPastAllIdx = CurrentCode().insts.size();
  AddInstruction(
    {.inst = Inst_Jump, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});

  // --- Catch landing pads (innermost first) ---
  std::vector<size_t> catchEndJumps;

  for (size_t ci = 0; ci < catchCount; ++ci) {
    size_t catchPc = CurrentCode().insts.size();
    CurrentCode().insts[catchEnterIndices[ci]].offset =
      (static_cast<ssize_t>(catchPc) << 32) | (catchVarIndices[ci] & 0xFFFFFFFFLL);

    bool hasTypeName = (tryStmt.catchTypeNames[ci] != nullptr);
    bool hasVar = (catchVarIndices[ci] != -1);
    ssize_t typeCheckJfIdx = -1;

    // Type check: if type doesn't match, jump to re-throw (emitted after this clause)
    if (hasTypeName) {
      AddInstruction(
        {.inst = Inst_DupTop, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});
      auto &pool = constantPool(CurrentCodeIndex());
      ssize_t tcIdx = FindConstantIndex(*tryStmt.catchTypeNames[ci]->expr.Name.identifier, ConstType_str);
      if (tcIdx == -1) {
        tcIdx = static_cast<ssize_t>(pool.size());
        pool.emplace_back(Constant{.type = ConstType_str,
                                   .value = {.str = InternString(*tryStmt.catchTypeNames[ci]->expr.Name.identifier)}});
      }
      AddInstruction({.inst = Inst_TypeCheck,
                      .offset = tcIdx,
                      .lineno = tryLineno,
                      .colStart = stmt->columnStart,
                      .colLen = tryColLen});
      typeCheckJfIdx = static_cast<ssize_t>(CurrentCode().insts.size());
      AddInstruction(
        {.inst = Inst_JumpFalse, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});
    }

    if (hasVar) {
      AddInstruction({.inst = Inst_StoreLocal,
                      .offset = catchVarIndices[ci],
                      .lineno = tryLineno,
                      .colStart = stmt->columnStart,
                      .colLen = tryColLen});
    }

    // Handler bookkeeping for the catch path: when the VM routes an exception
    // to this catch clause, the search has already popped THIS clause's
    // handler, but the outer siblings (catch_{ci+1} .. catch_{catchCount-1})
    // and the finally handler are still live on the VM handler stack. Widen
    // tryDepth_ by that count so return/break/continue inside the catch body
    // emit the matching Inst_TryExit instructions. Without this, leaving the
    // catch body via return/break/continue leaks those handlers and a later
    // unrelated exception is routed to the stale handler's catchPc inside a
    // foreign frame (garbage bytecode execution / crash).
    const size_t liveOuterHandlers = (catchCount - 1 - ci) + (hasFinally ? 1 : 0);
    enclosingTries_.back().activeHandlers = liveOuterHandlers;
    const size_t savedTryDepthAtCatch = tryDepth_;
    tryDepth_ = savedTryDepthAtCatch + liveOuterHandlers;
    for (size_t i = 0; i < tryStmt.catchBodyLens[ci]; ++i) {
      CallStmtHandler(tryStmt.catchBodies[ci][i]);
    }

    // Inline finally (catch path)
    if (hasFinally) {
      enclosingTries_.back().activeHandlers = 0;
      for (size_t i = 0; i < tryStmt.finallyLen; ++i) {
        ++finallyBodyDepth_;
        CallStmtHandler(tryStmt.finallyBody[i]);
        --finallyBodyDepth_;
      }
    }
    tryDepth_ = savedTryDepthAtCatch;

    // Pop remaining handlers: catch_{ci+1} ... catch_{catchCount-1} + finally
    size_t outerPops = (catchCount - 1 - ci) + (hasFinally ? 1 : 0);
    for (size_t p = 0; p < outerPops; ++p) {
      AddInstruction(
        {.inst = Inst_TryExit, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});
    }
    catchEndJumps.push_back(CurrentCode().insts.size());
    AddInstruction(
      {.inst = Inst_Jump, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});

    // Type-check failure re-throw: patch JumpFalse to here
    if (hasTypeName && typeCheckJfIdx != -1) {
      CurrentCode().insts[typeCheckJfIdx].offset = CurrentCode().insts.size();
      AddInstruction(
        {.inst = Inst_Throw, .offset = -1, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});
    }
  }

  // --- Finally handler (for uncaught/re-thrown exceptions) ---
  if (hasFinally) {
    size_t finallyPc = CurrentCode().insts.size();
    CurrentCode().insts[finallyEnterIndex].offset =
      (static_cast<ssize_t>(finallyPc) << 32) | (static_cast<ssize_t>(-2) & 0xFFFFFFFFLL);
    // The VM's exception routing has already popped this try's handlers by
    // the time control reaches the landing pad; a return inside the finally
    // body must not re-inline it (documented: return inside finally swallows
    // the active exception).
    enclosingTries_.back().activeHandlers = 0;
    for (size_t i = 0; i < tryStmt.finallyLen; ++i) {
      ++finallyBodyDepth_;
      CallStmtHandler(tryStmt.finallyBody[i]);
      --finallyBodyDepth_;
    }
    AddInstruction(
      {.inst = Inst_Throw, .offset = -1, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});
  }

  enclosingTries_.pop_back();

  // Patch all jumps (normal path + catch body ends) to after the try/catch construct
  ssize_t afterTarget = CurrentCode().insts.size();
  CurrentCode().insts[jumpPastAllIdx].offset = afterTarget;
  for (size_t i = 0; i < catchEndJumps.size(); ++i) {
    CurrentCode().insts[catchEndJumps[i]].offset = afterTarget;
  }

  return true;
}
bool Compiler::CompileThrow(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Throw) {
    return false;
  }
  const auto &throwStmt = stmt->stmt.Throw;
  const auto lineno = stmt->lineStart;
  int throwColLen = stmt->columnEnd - stmt->columnStart;
  if (throwColLen < 1) {
    throwColLen = 1;
  }

  if (throwStmt.value != nullptr) {
    CallExprHandler(throwStmt.value);
    AddInstruction(
      {.inst = Inst_Throw, .offset = 0, .lineno = lineno, .colStart = stmt->columnStart, .colLen = throwColLen});
  } else {
    // Re-throw: no value on stack
    AddInstruction(
      {.inst = Inst_Throw, .offset = -1, .lineno = lineno, .colStart = stmt->columnStart, .colLen = throwColLen});
  }
  return true;
}

bool Compiler::CompileYield(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Yield) {
    return false;
  }
  int yieldColLen = stmt->columnEnd - stmt->columnStart;
  if (yieldColLen < 1) {
    yieldColLen = 1;
  }
  // Semantic split: `yield expr` (value present) makes the enclosing function
  // a generator - the emitted Inst_Yield carries offset=1 so the VM consumes
  // the value on the stack top as the yielded result. Bare `yield` stays the
  // cooperative coroutine yield (offset=0, no stack effect).
  const bool hasValue = stmt->stmt.Yield.value != nullptr;
  if (hasValue) {
    CallExprHandler(stmt->stmt.Yield.value);
    CurrentCode().isGenerator = true;
  }
  AddInstruction({.inst = Inst_Yield,
                  .offset = hasValue ? 1 : 0,
                  .lineno = stmt->lineStart,
                  .colStart = stmt->columnStart,
                  .colLen = yieldColLen});
  return true;
}

// Collect names bound by module-level statements into moduleTopLevelNames_.
// Walks nested control-flow bodies (a module-level if/for assignment still
// creates a module global) but never descends into function/class/graph
// bodies, where bindings are locals/attributes rather than module globals.
void Compiler::CollectModuleTopLevelNames(StmtConstPtr stmt) {
  if (stmt == nullptr) {
    return;
  }
  auto AddNameExpr = [this](ExprConstPtr nameExpr) {
    if (nameExpr != nullptr && nameExpr->type == ExprType_Name && nameExpr->expr.Name.identifier != nullptr) {
      moduleTopLevelNames_.insert(*nameExpr->expr.Name.identifier);
    }
  };
  switch (stmt->type) {
    case StmtType_Module: {
      for (size_t i = 0; i < stmt->stmt.Module.len; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.Module.body[i]);
      }
      break;
    }
    case StmtType_Assign: {
      AddNameExpr(stmt->stmt.Assign.target);
      break;
    }
    case StmtType_MultiAssign: {
      for (size_t i = 0; i < stmt->stmt.MultiAssign.targetsLen; ++i) {
        AddNameExpr(stmt->stmt.MultiAssign.targets[i]);
      }
      break;
    }
    case StmtType_AugAssign: {
      AddNameExpr(stmt->stmt.AugAssign.target);
      break;
    }
    case StmtType_TypeDecl: {
      AddNameExpr(stmt->stmt.TypeDecl.name);
      break;
    }
    case StmtType_Function: {
      AddNameExpr(stmt->stmt.Function.name);
      break;
    }
    case StmtType_Class: {
      AddNameExpr(stmt->stmt.Class.name);
      break;
    }
    case StmtType_Graph: {
      AddNameExpr(stmt->stmt.Graph.name);
      break;
    }
    case StmtType_Import: {
      // `import a.b.c as x` binds x; `import a.b.c` binds c; `import a` binds a.
      if (stmt->stmt.Import.alias != nullptr) {
        AddNameExpr(stmt->stmt.Import.alias);
      } else if (stmt->stmt.Import.symbolName != nullptr) {
        AddNameExpr(stmt->stmt.Import.symbolName);
      } else {
        AddNameExpr(stmt->stmt.Import.moduleName);
      }
      break;
    }
    case StmtType_If: {
      for (size_t i = 0; i < stmt->stmt.If.ifLen; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.If.ifBody[i]);
      }
      for (size_t i = 0; i < stmt->stmt.If.elseLen; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.If.elseBody[i]);
      }
      break;
    }
    case StmtType_While: {
      for (size_t i = 0; i < stmt->stmt.While.len; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.While.body[i]);
      }
      break;
    }
    case StmtType_For: {
      AddNameExpr(stmt->stmt.For.element);
      for (size_t i = 0; i < stmt->stmt.For.len; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.For.body[i]);
      }
      break;
    }
    case StmtType_Try: {
      for (size_t i = 0; i < stmt->stmt.Try.tryLen; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.Try.tryBody[i]);
      }
      for (size_t c = 0; c < stmt->stmt.Try.catchCount; ++c) {
        AddNameExpr(stmt->stmt.Try.catchVars[c]);
        for (size_t i = 0; i < stmt->stmt.Try.catchBodyLens[c]; ++i) {
          CollectModuleTopLevelNames(stmt->stmt.Try.catchBodies[c][i]);
        }
      }
      for (size_t i = 0; i < stmt->stmt.Try.finallyLen; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.Try.finallyBody[i]);
      }
      break;
    }
    case StmtType_Block: {
      for (size_t i = 0; i < stmt->stmt.Block.len; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.Block.body[i]);
      }
      break;
    }
    default:
      break;
  }
}

// Resolve extern global-creation candidates (spec 6.7): a candidate whose name
// is bound by no module-level statement anywhere in the file was genuinely
// unknown at its store site -- the assignment silently created a module-level
// global. Warn so a typo'd extern name is not mistaken for a working write.
void Compiler::ReportExternGlobalWarnings() {
  for (const auto &candidate : externGlobalCandidates_) {
    if (moduleTopLevelNames_.count(candidate.name) == 0) {
      ReportWarning(parser_->filename(), candidate.line, candidate.col, candidate.colLen,
                    "extern '" + candidate.name +
                      "' resolves to no outer variable; assignment creates a module-level global (spec 6.7)");
    }
  }
}

// Emit the store for an extern-declared name (spec 6.7): resolve to the
// nearest enclosing function scope and store through an upvalue, otherwise
// store to the module scope -- creating the global symbol (and recording the
// creation candidate for the end-of-module warning) when it does not exist.
void Compiler::EmitExternStore(const std::string &name, int lineno, int colStart, int colLen) {
  size_t foundCodeIndex;
  int depth;
  auto symIndex = FindNearestEnclosingSymbol(name, foundCodeIndex, depth);

  if (symIndex != -1 && depth > 0) {
    // The target slot may be a const binding in the enclosing scope.
    if (IsSymbolConst(foundCodeIndex, symIndex)) {
      ReportError(parser_->filename(), lineno, colStart, colLen, "cannot assign to constant '" + name + "'");
      exit(EXIT_FAILURE);
    }
    ssize_t upvalIndex = UpvalueIndexForName(name);
    PropagateFreeVar(name, depth);
    InstCall store = {
      .inst = Inst_StoreUpvalue, .offset = upvalIndex, .lineno = lineno, .colStart = colStart, .colLen = colLen};
    LOG_D << "extern store (parent scope): " << name << ", depth: " << depth << ", upval index: " << store.offset;
    AddInstruction(store);
    return;
  }
  if (symIndex == -1) {
    NoteExternGlobalCreation(name, lineno, colStart, colLen);
    AddGlobalSymbol(name);
  }
  auto globalIndex = FindGlobalSymbolIndex(name);
  // A module-level const binding rejects extern writes as well.
  if (IsSymbolConst(0, globalIndex)) {
    ReportError(parser_->filename(), lineno, colStart, colLen, "cannot assign to constant '" + name + "'");
    exit(EXIT_FAILURE);
  }
  if (funcNameToCodeIndex_.count(name) > 0) {
    moduleFuncRebindNames_.insert(name);
  }
  InstCall store = {
    .inst = Inst_StoreGlobal, .offset = globalIndex, .lineno = lineno, .colStart = colStart, .colLen = colLen};
  LOG_D << "extern store (global): " << name << ", index: " << store.offset;
  AddInstruction(store);
}

bool Compiler::CompileExtern(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Extern) {
    return false;
  }
  for (size_t i = 0; i < stmt->stmt.Extern.len; ++i) {
    ExprConstPtr nameExpr = stmt->stmt.Extern.names[i];
    if (nameExpr->type != ExprType_Name || nameExpr->expr.Name.identifier == nullptr) {
      ReportError(parser_->filename(), stmt->lineStart, stmt->columnStart, "'extern' requires a variable name.");
      exit(EXIT_FAILURE);
    }
    const std::string &name = *nameExpr->expr.Name.identifier;
    // A declaration following a local assignment of the same name does not
    // rebind: writes keep targeting the local and the outer variable stays
    // untouched (spec 6.7.1). Warn so the ignored declaration is visible.
    if (CurrentCode().type == CodeFunction) {
      auto localIndex = FindSymbolIndex(name);
      if (localIndex != -1 && !IsOuterScopeSymbol(name)) {
        int nameColLen = nameExpr->columnEnd - nameExpr->columnStart;
        if (nameColLen < 1) {
          nameColLen = 1;
        }
        ReportWarning(
          parser_->filename(), nameExpr->lineStart, nameExpr->columnStart, nameColLen,
          "extern '" + name + "' declared after a local assignment; writes keep targeting the local (spec 6.7.1)");
      }
    }
    externDeclaredNames_.insert(name);
    LOG_D << "extern: " << name;
  }
  return true;
}

bool Compiler::CompileBinary(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Binary) {
    return false;
  }
  const auto lineno = expr->expr.Binary.left->lineStart;

  switch (expr->expr.Binary.op) {
    case OpId_LogicalAnd: {
      // Short-circuit AND: if left is false, skip right evaluation
      // left -> JumpFalse -> result=false -> Jump -> end
      //        -> right -> result=right -> end
      CallExprHandler(expr->expr.Binary.left);
      int binColLen = expr->columnEnd - expr->columnStart;
      if (binColLen < 1) {
        binColLen = 1;
      }

      // If left is false, result is false (skip right)
      InstCall jumpFalse = {.inst = Inst_JumpFalse,
                            .offset = 0,
                            .lineno = lineno,
                            .colStart = expr->columnStart,
                            .colLen = binColLen};  // patched later
      size_t jumpFalseIndex = CurrentCode().insts.size();
      AddInstruction(jumpFalse);

      // Evaluate right operand
      CallExprHandler(expr->expr.Binary.right);

      // Result is on stack (right value), jump to end
      InstCall jumpEnd = {.inst = Inst_Jump,
                          .offset = 0,
                          .lineno = lineno,
                          .colStart = expr->columnStart,
                          .colLen = binColLen};  // patched later
      size_t jumpEndIndex = CurrentCode().insts.size();
      AddInstruction(jumpEnd);

      // Patch jumpFalse: if left is false, push false and skip to end
      CurrentCode().insts[jumpFalseIndex].offset = CurrentCode().insts.size();
      InstCall pushFalse = {.inst = Inst_LoadConst,
                            .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                            .lineno = lineno,
                            .colStart = expr->columnStart,
                            .colLen = binColLen};
      Constant falseConst;
      falseConst.type = ConstType_bool;
      falseConst.value.bool_ = false;
      constantPool(CurrentCodeIndex()).emplace_back(falseConst);
      AddInstruction(pushFalse);

      // Patch jumpEnd
      CurrentCode().insts[jumpEndIndex].offset = CurrentCode().insts.size();

      LOG_D << "LogicalAnd compiled with short-circuit";
      return true;
    }
    case OpId_LogicalOr: {
      // Short-circuit OR: if left is true, skip right evaluation
      // left -> JumpTrue -> result=true -> Jump -> end
      //        -> right -> result=right -> end
      CallExprHandler(expr->expr.Binary.left);
      int binColLen = expr->columnEnd - expr->columnStart;
      if (binColLen < 1) {
        binColLen = 1;
      }

      // If left is true, result is true (skip right)
      InstCall jumpTrue = {.inst = Inst_JumpTrue,
                           .offset = 0,
                           .lineno = lineno,
                           .colStart = expr->columnStart,
                           .colLen = binColLen};  // patched later
      size_t jumpTrueIndex = CurrentCode().insts.size();
      AddInstruction(jumpTrue);

      // Evaluate right operand
      CallExprHandler(expr->expr.Binary.right);

      // Result is on stack (right value), jump to end
      InstCall jumpEnd = {.inst = Inst_Jump,
                          .offset = 0,
                          .lineno = lineno,
                          .colStart = expr->columnStart,
                          .colLen = binColLen};  // patched later
      size_t jumpEndIndex = CurrentCode().insts.size();
      AddInstruction(jumpEnd);

      // Patch jumpTrue: if left is true, push true and skip to end
      CurrentCode().insts[jumpTrueIndex].offset = CurrentCode().insts.size();
      InstCall pushTrue = {.inst = Inst_LoadConst,
                           .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                           .lineno = lineno,
                           .colStart = expr->columnStart,
                           .colLen = binColLen};
      Constant trueConst;
      trueConst.type = ConstType_bool;
      trueConst.value.bool_ = true;
      constantPool(CurrentCodeIndex()).emplace_back(trueConst);
      AddInstruction(pushTrue);

      // Patch jumpEnd
      CurrentCode().insts[jumpEndIndex].offset = CurrentCode().insts.size();

      LOG_D << "LogicalOr compiled with short-circuit";
      return true;
    }
    default:
      break;
  }

  CallExprHandler(expr->expr.Binary.left);
  CallExprHandler(expr->expr.Binary.right);
  int binColLen = expr->columnEnd - expr->columnStart;
  if (binColLen < 1) {
    binColLen = 1;
  }

  switch (expr->expr.Binary.op) {
    case OpId_Add: {
      AddInstruction(
        {.inst = Inst_BinaryAdd, .offset = 0, .lineno = lineno, .colStart = expr->columnStart, .colLen = binColLen});
      return true;
    }
    case OpId_Sub: {
      AddInstruction(
        {.inst = Inst_BinarySub, .offset = 0, .lineno = lineno, .colStart = expr->columnStart, .colLen = binColLen});
      return true;
    }
    case OpId_Mul: {
      AddInstruction(
        {.inst = Inst_BinaryMul, .offset = 0, .lineno = lineno, .colStart = expr->columnStart, .colLen = binColLen});
      return true;
    }
    case OpId_Div: {
      AddInstruction(
        {.inst = Inst_BinaryDiv, .offset = 0, .lineno = lineno, .colStart = expr->columnStart, .colLen = binColLen});
      return true;
    }
    case OpId_Mod: {
      AddInstruction(
        {.inst = Inst_BinaryMod, .offset = 0, .lineno = lineno, .colStart = expr->columnStart, .colLen = binColLen});
      return true;
    }
    case OpId_BitwiseAnd: {
      AddInstruction({.inst = Inst_BinaryBitwiseAnd,
                      .offset = 0,
                      .lineno = lineno,
                      .colStart = expr->columnStart,
                      .colLen = binColLen});
      return true;
    }
    case OpId_BitwiseOr: {
      AddInstruction({.inst = Inst_BinaryBitwiseOr,
                      .offset = 0,
                      .lineno = lineno,
                      .colStart = expr->columnStart,
                      .colLen = binColLen});
      return true;
    }
    case OpId_BitwiseXor: {
      AddInstruction({.inst = Inst_BinaryBitwiseXor,
                      .offset = 0,
                      .lineno = lineno,
                      .colStart = expr->columnStart,
                      .colLen = binColLen});
      return true;
    }
    case OpId_ShiftLeft: {
      AddInstruction({.inst = Inst_BinaryShiftLeft,
                      .offset = 0,
                      .lineno = lineno,
                      .colStart = expr->columnStart,
                      .colLen = binColLen});
      return true;
    }
    case OpId_ShiftRight: {
      AddInstruction({.inst = Inst_BinaryShiftRight,
                      .offset = 0,
                      .lineno = lineno,
                      .colStart = expr->columnStart,
                      .colLen = binColLen});
      return true;
    }
    case OpId_Equal:
    case OpId_NotEqual:
    case OpId_GreaterThan:
    case OpId_LessThan:
    case OpId_GreaterEqual:
    case OpId_LessEqual: {
      AddInstruction({.inst = Inst_Compare,
                      .offset = expr->expr.Binary.op,
                      .lineno = lineno,
                      .colStart = expr->columnStart,
                      .colLen = binColLen});
      return true;
    }
    default:
      break;
  }
  return false;
}

bool Compiler::CompileUnary(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Unary) {
    return false;
  }

  const auto &operand = expr->expr.Unary.operand;
  const auto op = expr->expr.Unary.op;
  const auto lineno = expr->lineStart;

  // Compile operand
  CallExprHandler(operand);

  int unaryColLen = expr->columnEnd - expr->columnStart;
  if (unaryColLen < 1) {
    unaryColLen = 1;
  }

  // Generate unary instruction based on operator
  switch (op) {
    case OpId_Sub: {
      // Unary minus: -x
      InstCall call = {
        .inst = Inst_UnaryMinus, .offset = 0, .lineno = lineno, .colStart = expr->columnStart, .colLen = unaryColLen};
      AddInstruction(call);
      break;
    }
    case OpId_LogicalNot: {
      // Logical not: not x
      InstCall call = {
        .inst = Inst_UnaryNot, .offset = 0, .lineno = lineno, .colStart = expr->columnStart, .colLen = unaryColLen};
      AddInstruction(call);
      break;
    }
    case OpId_Tilde: {
      // Unary tilde: ~x (list reverse)
      InstCall call = {
        .inst = Inst_UnaryTilde, .offset = 0, .lineno = lineno, .colStart = expr->columnStart, .colLen = unaryColLen};
      AddInstruction(call);
      break;
    }
    default: {
      LOG_E << "Unsupported unary operator: " << op;
      return false;
    }
  }

  return true;
}

bool Compiler::CompileAttribute(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Attribute) {
    return false;
  }

  const auto &entity = expr->expr.Attribute.entity;
  const auto &attr = expr->expr.Attribute.attribute;
  const auto lineno = expr->lineStart;
  int attrColLen = expr->columnEnd - expr->columnStart;
  if (attrColLen < 1) {
    attrColLen = 1;
  }

  // Check if entity is a namespace (e.g., ma.PI where ma is an imported namespace)
  if (entity->type == ExprType_Name) {
    const auto &entityName = *entity->expr.Name.identifier;

    // Private access check: block access to _-prefix members from outside
    if (attr->type == ExprType_Name) {
      const auto &attrName = *attr->expr.Name.identifier;
      std::string privErrorMsg;
      if (IsPrivateAccess(entityName, attrName, privErrorMsg)) {
        ReportError(parser_->filename(), lineno, expr->columnStart, privErrorMsg);
        exit(EXIT_FAILURE);
      }
    }

    // Check for ops keyword (built-in tensor operations)
    if (entityName == lexer::ToStr(KwId_ops) && FindSymbolIndex(entityName) == -1 && attr->type == ExprType_Name) {
      const auto &attrName = *attr->expr.Name.identifier;
      LOG_D << "Load ops." << attrName;
      const auto index = ops::MatchOp(attrName.c_str());
      InstCall loadOps = {
        .inst = Inst_LoadOps, .offset = index, .lineno = lineno, .colStart = expr->columnStart, .colLen = attrColLen};
      AddInstruction(loadOps);
      return true;
    }

    // Check if this is 'this.attr' inside a method
    if (entityName == "this") {
      ssize_t thisIndex = FindSymbolIndex("this");
      if (thisIndex == -1) {
        ReportError(parser_->filename(), lineno, expr->columnStart, "'this' not defined in current context");
        exit(EXIT_FAILURE);
      }
      InstCall loadThis = {.inst = Inst_LoadLocal,
                           .offset = thisIndex,
                           .lineno = lineno,
                           .colStart = expr->columnStart,
                           .colLen = attrColLen};
      AddInstruction(loadThis);

      if (attr->type == ExprType_Name) {
        const auto &attrName = *attr->expr.Name.identifier;
        ssize_t attrIndex = AddSymbol(attrName);
        bool emittedImm = false;
        {
          size_t _classIdx = CurrentCode().parentClassCodeIndex;
          if (_classIdx > 0 && _classIdx < codes_.size() && codes_[_classIdx].type == CodeClass) {
            auto _flatIter = codes_[_classIdx].attrNameToFlatIndex.find(attrName);
            if (_flatIter != codes_[_classIdx].attrNameToFlatIndex.end()) {
              // Flat index known -- emit LoadAttrImm (direct access, no hash lookup)
              InstCall loadAttrImm = {.inst = Inst_LoadAttrImm,
                                      .offset = static_cast<ssize_t>(_flatIter->second),
                                      .lineno = lineno,
                                      .colStart = expr->columnStart,
                                      .colLen = attrColLen};
              AddInstruction(loadAttrImm);
              emittedImm = true;
            }
          }
        }
        if (!emittedImm) {
          MarkClassAttrRef(attrName);
          // Even though attrNameToFlatIndex may not be populated yet (it's
          // filled after all methods are compiled at line 2591-2592), the
          // symbol is already in the class code's symbol pool at this point
          // (added at line 2026). Use its pool index as the flat index so
          // AttrImmFusionPass and JIT trace recorder can find the mapping.
          {
            size_t _flatClassIdx = CurrentCode().parentClassCodeIndex;
            ssize_t _flatPoolIdx = FindStringPoolIndex(symbolPool(_flatClassIdx), attrName);
            if (_flatPoolIdx != -1) {
              codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                      static_cast<size_t>(_flatPoolIdx));
            }
          }
          InstCall loadAttr = {.inst = Inst_LoadAttr,
                               .offset = attrIndex,
                               .lineno = lineno,
                               .colStart = expr->columnStart,
                               .colLen = attrColLen};
          AddInstruction(loadAttr);
        }
        LOG_D << "Load this." << attrName;
        return true;
      }
    }
  }

  // General case: load entity, then load attribute
  CallExprHandler(entity);

  if (attr->type == ExprType_Name) {
    const auto &attrName = *attr->expr.Name.identifier;
    ssize_t attrIndex = AddSymbol(attrName);
    InstCall loadAttr = {.inst = Inst_LoadAttr,
                         .offset = attrIndex,
                         .lineno = lineno,
                         .colStart = expr->columnStart,
                         .colLen = attrColLen};
    AddInstruction(loadAttr);
    LOG_D << "Load attribute: " << attrName;
    return true;
  }

  return false;
}

bool Compiler::CompileSubscript(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Subscript) {
    return false;
  }

  const auto &entity = expr->expr.Subscript.entity;
  const auto &index = expr->expr.Subscript.index;
  const auto lineno = expr->lineStart;
  // Point error span at the index/key expression, not the entire subscript
  int colStart = index->columnStart;
  int colLen = index->columnEnd - index->columnStart;
  if (colLen < 1) {
    colLen = 1;
  }

  // Load array object
  CallExprHandler(entity);

  // Load index
  CallExprHandler(index);

  // Generate subscript instruction
  InstCall loadSubscript = {
    .inst = Inst_LoadSubscript, .offset = 0, .lineno = lineno, .colStart = colStart, .colLen = colLen};
  AddInstruction(loadSubscript);
  LOG_D << "Load subscript: arr[index]";

  return true;
}

bool Compiler::CompileSlice(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Slice) {
    return false;
  }

  const auto &entity = expr->expr.Slice.entity;
  const auto &start = expr->expr.Slice.start;
  const auto &end = expr->expr.Slice.end;
  const auto &step = expr->expr.Slice.step;
  const auto lineno = expr->lineStart;
  int sliceColLen = expr->columnEnd - expr->columnStart;
  if (sliceColLen < 1) {
    sliceColLen = 1;
  }

  // Load entity
  CallExprHandler(entity);

  // Load start (push SlotVoid placeholder if omitted)
  if (start != nullptr) {
    CallExprHandler(start);
  } else {
    InstCall loadVoid = {
      .inst = Inst_LoadConst, .offset = -1, .lineno = lineno, .colStart = expr->columnStart, .colLen = sliceColLen};
    AddInstruction(loadVoid);
  }

  // Load end (push SlotVoid placeholder if omitted)
  if (end != nullptr) {
    CallExprHandler(end);
  } else {
    InstCall loadVoid = {
      .inst = Inst_LoadConst, .offset = -1, .lineno = lineno, .colStart = expr->columnStart, .colLen = sliceColLen};
    AddInstruction(loadVoid);
  }

  // Load step (push SlotVoid placeholder if omitted)
  if (step != nullptr) {
    CallExprHandler(step);
  } else {
    InstCall loadVoid = {
      .inst = Inst_LoadConst, .offset = -1, .lineno = lineno, .colStart = expr->columnStart, .colLen = sliceColLen};
    AddInstruction(loadVoid);
  }

  // Generate slice instruction
  InstCall loadSlice = {
    .inst = Inst_LoadSlice, .offset = 0, .lineno = lineno, .colStart = expr->columnStart, .colLen = sliceColLen};
  AddInstruction(loadSlice);
  LOG_D << "Load slice: entity[start:end:step]";

  return true;
}

bool Compiler::CompileList(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_List) {
    return false;
  }
  const auto &list = expr->expr.List;
  const auto lineno = expr->lineStart;

  // Load 'list' intrinsic FIRST (so it's at the bottom of args on stack)
  ssize_t listIntrinIndex = -1;
  for (size_t i = 0; i < static_cast<size_t>(intrinsicSize_); ++i) {
    if (symbolPool(0)[i] == "list") {
      listIntrinIndex = static_cast<ssize_t>(i);
      break;
    }
  }
  if (listIntrinIndex == -1) {
    LOG_E << "list intrinsic not found";
    return false;
  }
  int listColLen = expr->columnEnd - expr->columnStart;
  if (listColLen < 1) {
    listColLen = 1;
  }
  InstCall loadList = {.inst = Inst_LoadIntrin,
                       .offset = listIntrinIndex,
                       .lineno = lineno,
                       .colStart = expr->columnStart,
                       .colLen = listColLen};
  AddInstruction(loadList);

  // Push all elements onto stack AFTER intrinsic
  for (size_t i = 0; i < list.len; ++i) {
    CallExprHandler(list.values[i]);
  }

  // Call list intrinsic to create array object (argsSize = list.len)
  InstCall callList = {.inst = Inst_CallIntrin,
                       .offset = static_cast<ssize_t>(list.len),
                       .lineno = lineno,
                       .colStart = expr->columnStart,
                       .colLen = listColLen};
  AddInstruction(callList);
  LOG_D << "Create list object with " << list.len << " elements";

  return true;
}

bool Compiler::CompileDict(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Dict) {
    return false;
  }
  const auto &dict = expr->expr.Dict;
  const auto lineno = expr->lineStart;

  // Load 'dict' intrinsic FIRST
  ssize_t dictIntrinIndex = -1;
  for (size_t i = 0; i < static_cast<size_t>(intrinsicSize_); ++i) {
    if (symbolPool(0)[i] == "dict") {
      dictIntrinIndex = static_cast<ssize_t>(i);
      break;
    }
  }
  if (dictIntrinIndex == -1) {
    LOG_E << "dict intrinsic not found";
    return false;
  }
  int dictColLen = expr->columnEnd - expr->columnStart;
  if (dictColLen < 1) {
    dictColLen = 1;
  }
  InstCall loadDict = {.inst = Inst_LoadIntrin,
                       .offset = dictIntrinIndex,
                       .lineno = lineno,
                       .colStart = expr->columnStart,
                       .colLen = dictColLen};
  AddInstruction(loadDict);

  // Push all key-value pairs onto stack AFTER intrinsic
  // Order: key0, value0, key1, value1, ...
  for (size_t i = 0; i < dict.len; ++i) {
    CallExprHandler(dict.keys[i]);
    CallExprHandler(dict.values[i]);
  }

  // Call dict intrinsic to create dict object (argsSize = 2 * dict.len)
  InstCall callDict = {.inst = Inst_CallIntrin,
                       .offset = static_cast<ssize_t>(2 * dict.len),
                       .lineno = lineno,
                       .colStart = expr->columnStart,
                       .colLen = dictColLen};
  AddInstruction(callDict);
  LOG_D << "Create dict object with " << dict.len << " entries";

  return true;
}

bool Compiler::CompileSet(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Set) {
    return false;
  }
  const auto &set = expr->expr.Set;
  const auto lineno = expr->lineStart;

  // Load 'set' intrinsic FIRST
  ssize_t setIntrinIndex = -1;
  for (size_t i = 0; i < static_cast<size_t>(intrinsicSize_); ++i) {
    if (symbolPool(0)[i] == "set") {
      setIntrinIndex = static_cast<ssize_t>(i);
      break;
    }
  }
  if (setIntrinIndex == -1) {
    LOG_E << "set intrinsic not found";
    return false;
  }
  int setColLen = expr->columnEnd - expr->columnStart;
  if (setColLen < 1) {
    setColLen = 1;
  }
  InstCall loadSet = {.inst = Inst_LoadIntrin,
                      .offset = setIntrinIndex,
                      .lineno = lineno,
                      .colStart = expr->columnStart,
                      .colLen = setColLen};
  AddInstruction(loadSet);

  // Push all elements onto stack AFTER intrinsic
  for (size_t i = 0; i < set.len; ++i) {
    CallExprHandler(set.values[i]);
  }

  // Call set intrinsic to create set object (argsSize = set.len)
  InstCall callSet = {.inst = Inst_CallIntrin,
                      .offset = static_cast<ssize_t>(set.len),
                      .lineno = lineno,
                      .colStart = expr->columnStart,
                      .colLen = setColLen};
  AddInstruction(callSet);
  LOG_D << "Create set object with " << set.len << " elements";

  return true;
}

// Check if an expression node is a keyword arg pair (name=value)
static bool IsKeywordArgPair(ExprConstPtr elem) {
  return elem != nullptr && elem->type == ExprType_KwPair && elem->expr.KwPair.name != nullptr &&
         elem->expr.KwPair.name->type == ExprType_Name && elem->expr.KwPair.value != nullptr;
}

// Extract keyword name from a keyword arg pair node
static const std::string &GetKeywordArgName(ExprConstPtr pair) { return *pair->expr.KwPair.name->expr.Name.identifier; }

// Extract keyword value expression from a keyword arg pair node
static ExprConstPtr GetKeywordArgValue(ExprConstPtr pair) { return pair->expr.KwPair.value; }

// Emit keyword args as DoCallKw/CallMethodKw stack layout: posArgs, then kwNameStr+kwValue pairs
void Compiler::EmitKeywordArgs(const std::vector<ExprConstPtr> &positionalArgs,
                               const std::vector<std::pair<std::string, ExprConstPtr>> &keywordPairs, int lineno,
                               int colStart, int colLen) {
  for (size_t i = 0; i < positionalArgs.size(); ++i) {
    CallExprHandler(positionalArgs[i]);
  }
  for (size_t i = 0; i < keywordPairs.size(); ++i) {
    ssize_t kwNameIndex = constantPool(CurrentCodeIndex()).size();
    Constant kwNameConst;
    kwNameConst.type = ConstType_str;
    kwNameConst.value.str = InternString(keywordPairs[i].first);
    constantPool(CurrentCodeIndex()).emplace_back(kwNameConst);
    InstCall loadKwName = {
      .inst = Inst_LoadConst, .offset = kwNameIndex, .lineno = lineno, .colStart = colStart, .colLen = colLen};
    AddInstruction(loadKwName);
    CallExprHandler(keywordPairs[i].second);
  }
}

// De-kwargs: reorder keyword args to match target function's parameter order
// and emit reordered positional args on stack (including default values for unfilled slots).
// For method calls, thisSlotOffset=1 to skip 'this' in argNames[0].
// Returns the total number of args pushed (userParamCount after reordering).
size_t Compiler::DeKwargsAndEmitArgs(size_t codeIndex, size_t thisSlotOffset,
                                     const std::vector<ExprConstPtr> &positionalArgs,
                                     const std::vector<std::pair<std::string, ExprConstPtr>> &keywordPairs,
                                     const std::string &funcName, int lineno, int colStart, int colLen) {
  return DeKwargsAndEmitArgs(codes_[codeIndex], thisSlotOffset, positionalArgs, keywordPairs, funcName, lineno,
                             colStart, colLen);
}

size_t Compiler::DeKwargsAndEmitArgs(const Code &targetCode, size_t thisSlotOffset,
                                     const std::vector<ExprConstPtr> &positionalArgs,
                                     const std::vector<std::pair<std::string, ExprConstPtr>> &keywordPairs,
                                     const std::string &funcName, int lineno, int colStart, int colLen) {
  const auto &argNames = targetCode.argNames;
  size_t userParamCount = argNames.size() - thisSlotOffset;
  std::vector<ExprConstPtr> reorderedArgs(userParamCount, nullptr);
  // Track the source of each filled parameter for better error messages.
  // key=paramName, value="positional" or "keyword"
  std::unordered_map<std::string, std::string> filledNames;

  // Fill positional args
  for (size_t pi = 0; pi < userParamCount && pi < positionalArgs.size(); ++pi) {
    reorderedArgs[pi] = positionalArgs[pi];
    filledNames[argNames[pi + thisSlotOffset]] = "positional";
  }
  // Check positional arg count doesn't exceed params
  if (positionalArgs.size() > userParamCount) {
    ReportError(parser_->filename(), lineno, colStart, colLen,
                "too many positional arguments (" + std::to_string(positionalArgs.size()) + ") for function '" +
                  funcName + "' (max: " + std::to_string(userParamCount) + ")");
    exit(EXIT_FAILURE);
  }
  // Fill keyword args
  for (const auto &kw : keywordPairs) {
    ssize_t paramIdx = -1;
    for (size_t pi = 0; pi < userParamCount; ++pi) {
      if (argNames[pi + thisSlotOffset] == kw.first) {
        paramIdx = static_cast<ssize_t>(pi);
        break;
      }
    }
    if (paramIdx == -1) {
      ReportError(parser_->filename(), lineno, colStart, colLen,
                  "function '" + funcName + "' has no parameter named '" + kw.first + "'");
      exit(EXIT_FAILURE);
    }
    if (filledNames.count(kw.first)) {
      ReportError(parser_->filename(), lineno, colStart, colLen,
                  "parameter '" + kw.first + "' already provided as " + filledNames[kw.first] + " argument");
      exit(EXIT_FAILURE);
    }
    reorderedArgs[paramIdx] = kw.second;
    filledNames[kw.first] = "keyword";
  }
  // Emit all args in parameter order, fill defaults for unfilled slots
  for (size_t pi = 0; pi < userParamCount; ++pi) {
    if (reorderedArgs[pi] == nullptr) {
      size_t argIdx = pi + thisSlotOffset;
      if (argIdx < targetCode.argDefaults.size()) {
        const auto &def = targetCode.argDefaults[argIdx];
        bool hasDef = (def.type == ConstType_int || def.type == ConstType_float || def.type == ConstType_bool ||
                       ((def.type == ConstType_str || def.type == ConstType_fstr) && def.value.str != nullptr));
        if (hasDef) {
          size_t constIdx = constantPool(CurrentCodeIndex()).size();
          constantPool(CurrentCodeIndex()).emplace_back(def);
          InstCall loadDef = {.inst = Inst_LoadConst,
                              .offset = static_cast<ssize_t>(constIdx),
                              .lineno = lineno,
                              .colStart = colStart,
                              .colLen = colLen};
          AddInstruction(loadDef);
          continue;
        }
      }
      ReportError(parser_->filename(), lineno, colStart, colLen,
                  "missing required argument '" + argNames[pi + thisSlotOffset] + "' for function '" + funcName + "'");
      exit(EXIT_FAILURE);
    }
    CallExprHandler(reorderedArgs[pi]);
  }
  return userParamCount;
}

// Returns true when the class's init bytecode stores to the given symbol index
// (i.e. NewObject fills the attribute at runtime), so a constructor may push a
// placeholder for it instead of rejecting it as a missing attribute. Covers
// non-literal attribute defaults, including segments copied from cross-module
// parent classes.
static bool ClassInitStoresToSymbol(const Code &classCode, ssize_t symIdx) {
  for (const auto &inst : classCode.insts) {
    if ((inst.inst == Inst_StoreLocal || inst.inst == Inst_StoreLocalFast) && inst.offset == symIdx) {
      return true;
    }
  }
  return false;
}

const Code *Compiler::FindMethodCodeForKwargs(const Code &cls, const std::vector<Code> *ownerCodes,
                                              const std::string &methodName, const std::vector<Code> **outOwner,
                                              int depth) {
  if (depth > 32) {
    return nullptr;  // Inheritance cycle guard
  }
  auto mtIter = cls.methodTable.find(methodName);
  if (mtIter != cls.methodTable.end() && (ownerCodes == nullptr || mtIter->second < ownerCodes->size())) {
    *outOwner = ownerCodes;
    return ownerCodes != nullptr ? &(*ownerCodes)[mtIter->second] : &codes_[mtIter->second];
  }
  for (const auto &baseName : cls.baseClassNames) {
    const Code *baseCode = nullptr;
    const std::vector<Code> *baseOwner = nullptr;
    if (ownerCodes != nullptr) {
      for (const auto &cand : *ownerCodes) {
        if (cand.type == CodeClass && cand.name == baseName) {
          baseCode = &cand;
          baseOwner = ownerCodes;
          break;
        }
      }
    }
    if (baseCode == nullptr) {
      for (const auto &[modName, modCodes] : sharedModuleData_->codes) {
        auto modInfoIter = sharedModuleData_->infos.find(modName);
        if (modInfoIter == sharedModuleData_->infos.end() || modInfoIter->second.classNames.count(baseName) == 0) {
          continue;
        }
        for (const auto &cand : modCodes) {
          if (cand.type == CodeClass && cand.name == baseName) {
            baseCode = &cand;
            baseOwner = &modCodes;
            break;
          }
        }
        if (baseCode != nullptr) {
          break;
        }
      }
    }
    if (baseCode != nullptr) {
      const Code *found = FindMethodCodeForKwargs(*baseCode, baseOwner, methodName, outOwner, depth + 1);
      if (found != nullptr) {
        return found;
      }
    }
  }
  return nullptr;
}

bool Compiler::EmitParentClassMethodCall(const std::string &targetClassName, bool importedParent,
                                         const std::string &displayPath, const std::string &funcName, ExprConstPtr expr,
                                         ExprConstPtr funcNameExpr, const std::vector<ExprConstPtr> &posArgs,
                                         const std::vector<std::pair<std::string, ExprConstPtr>> &kwPairs, bool hasKw) {
  ssize_t thisIndex = FindSymbolIndex("this");
  if (thisIndex == -1) {
    return false;  // Top-level code: caller falls through to the generic paths
  }
  const auto lineno = funcNameExpr->lineStart;
  int callColLen = expr->columnEnd - expr->columnStart;
  if (callColLen < 1) {
    callColLen = 1;
  }

  // Load 'this' object
  InstCall loadThis = {.inst = Inst_LoadLocal,
                       .offset = thisIndex,
                       .lineno = lineno,
                       .colStart = funcNameExpr->columnStart,
                       .colLen = callColLen};
  AddInstruction(loadThis);

  // Load target class name as string constant. InternString copies into the
  // code's string pool: targetClassName is a local std::string (unlike the
  // AST-backed entityName) and a .c_str() pointer would dangle.
  ssize_t targetClassNameIndex = constantPool(CurrentCodeIndex()).size();
  Constant classNameConst;
  classNameConst.type = ConstType_str;
  classNameConst.value.str = InternString(targetClassName);
  constantPool(CurrentCodeIndex()).emplace_back(classNameConst);
  InstCall loadTargetClass = {.inst = Inst_LoadConst,
                              .offset = targetClassNameIndex,
                              .lineno = lineno,
                              .colStart = funcNameExpr->columnStart,
                              .colLen = callColLen};
  AddInstruction(loadTargetClass);

  // Load method name as string constant (AST-backed reference, stable)
  ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
  Constant methodConst;
  methodConst.type = ConstType_str;
  methodConst.value.str = funcName.c_str();
  constantPool(CurrentCodeIndex()).emplace_back(methodConst);
  InstCall loadMethodName = {.inst = Inst_LoadConst,
                             .offset = methodNameIndex,
                             .lineno = lineno,
                             .colStart = funcNameExpr->columnStart,
                             .colLen = callColLen};
  AddInstruction(loadMethodName);

  if (!hasKw) {
    for (const auto &arg : posArgs) {
      CallExprHandler(arg);
    }
    // Call method with explicit target class
    InstCall callMethodExplicit = {.inst = Inst_CallMethodExplicit,
                                   .offset = static_cast<ssize_t>(posArgs.size()),
                                   .lineno = expr->lineStart,
                                   .colStart = expr->columnStart,
                                   .colLen = callColLen};
    AddInstruction(callMethodExplicit);
    LOG_D << "Call parent class method: " << displayPath << "." << funcName << " with implicit this";
    return true;
  }

  // Has keyword args - de-kwargs if the method code index is known.
  // Resolve the parent class Code: same-module classes live in codes_;
  // imported classes live in the defining module's codes
  // (sharedModuleData_->codes). The reorder reads the method's parameter
  // list from that Code.
  const Code *parentClassCode = nullptr;
  const std::vector<Code> *ownerCodes = nullptr;
  if (!importedParent) {
    for (size_t c = codes_.size(); c > 0; --c) {
      if (codes_[c - 1].name == targetClassName && codes_[c - 1].type == CodeClass) {
        parentClassCode = &codes_[c - 1];
        break;
      }
    }
  } else {
    for (const auto &[modName, modCodes] : sharedModuleData_->codes) {
      auto modInfoIter = sharedModuleData_->infos.find(modName);
      if (modInfoIter == sharedModuleData_->infos.end() || modInfoIter->second.classNames.count(targetClassName) == 0) {
        continue;
      }
      for (size_t ci = 0; ci < modCodes.size(); ++ci) {
        if (modCodes[ci].type == CodeClass && modCodes[ci].name == targetClassName) {
          parentClassCode = &modCodes[ci];
          ownerCodes = &modCodes;
          break;
        }
      }
      if (parentClassCode != nullptr) {
        break;
      }
    }
  }
  if (parentClassCode == nullptr) {
    ReportError(parser_->filename(), lineno, expr->columnStart, callColLen,
                "class '" + targetClassName + "' code not found");
    exit(EXIT_FAILURE);
  }
  const std::vector<Code> *methodOwner = nullptr;
  const Code *parentMethodCode = FindMethodCodeForKwargs(*parentClassCode, ownerCodes, funcName, &methodOwner, 0);
  if (parentMethodCode != nullptr) {
    // Known method - de-kwargs. The resolved Code lives in methodOwner
    // (nullptr = this compiler's codes_).
    size_t totalArgs = DeKwargsAndEmitArgs(*parentMethodCode, 1, posArgs, kwPairs, funcName, lineno,
                                           funcNameExpr->columnStart, callColLen);
    InstCall callMethodExplicit = {.inst = Inst_CallMethodExplicit,
                                   .offset = static_cast<ssize_t>(totalArgs),
                                   .lineno = expr->lineStart,
                                   .colStart = expr->columnStart,
                                   .colLen = callColLen};
    AddInstruction(callMethodExplicit);
    LOG_D << "Call parent class method (de-kwargs): " << displayPath << "." << funcName << " with " << totalArgs
          << " reordered args";
  } else {
    // Unknown method across the whole MRO - can't de-kwargs statically
    ReportError(
      parser_->filename(), lineno, expr->columnStart, callColLen,
      "cannot resolve keyword arguments for method '" + funcName + "' on parent class '" + targetClassName + "'");
    exit(EXIT_FAILURE);
  }
  return true;
}

bool Compiler::CompileCall(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Call) {
    return false;
  }

  // Not CallExprHandler(expr->expr.Call.function) to LoadLocal, but LoadGlobal
  // for function name.
  const auto &funcNameExpr = expr->expr.Call.function;

  // Handle attribute function calls: ops.add(x,y), ns.func(args), this.method(args), obj.method(args)
  if (funcNameExpr->type == ExprType_Attribute) {
    const auto &entity = funcNameExpr->expr.Attribute.entity;
    const auto &attr = funcNameExpr->expr.Attribute.attribute;

    // Separate positional args and keyword arg pairs from the args list
    std::vector<ExprConstPtr> attrPosArgs;
    std::vector<std::pair<std::string, ExprConstPtr>> attrKwPairs;
    bool attrHasKw = false;
    if (expr->expr.Call.list != nullptr) {
      const auto &attrArgsList = expr->expr.Call.list->expr.List;
      for (size_t i = 0; i < attrArgsList.len; ++i) {
        if (IsKeywordArgPair(attrArgsList.values[i])) {
          attrKwPairs.emplace_back(GetKeywordArgName(attrArgsList.values[i]),
                                   GetKeywordArgValue(attrArgsList.values[i]));
        } else {
          attrPosArgs.emplace_back(attrArgsList.values[i]);
        }
      }
      attrHasKw = !attrKwPairs.empty();
    }

    if (entity->type == ExprType_Name && attr->type == ExprType_Name) {
      const auto &entityName = *entity->expr.Name.identifier;
      const auto &funcName = *attr->expr.Name.identifier;
      const auto lineno = funcNameExpr->lineStart;

      // Private access check: block calls to _-prefix methods from outside
      std::string privErrorMsg;
      if (IsPrivateAccess(entityName, funcName, privErrorMsg)) {
        ReportError(parser_->filename(), lineno, funcNameExpr->columnStart, privErrorMsg);
        exit(EXIT_FAILURE);
      }

      // Support ops.xxx for tensor operations.
      if (entityName == lexer::ToStr(KwId_ops) && FindSymbolIndex(entityName) == -1) {
        // Ops don't support keyword arguments
        if (attrHasKw) {
          ReportError(parser_->filename(), lineno, funcNameExpr->columnStart,
                      "ops functions do not support keyword arguments");
          exit(EXIT_FAILURE);
        }
        LOG_D << "Call ops." << funcName;
        const auto index = ops::MatchOp(funcName.c_str());
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        InstCall loadOps = {.inst = Inst_LoadOps,
                            .offset = index,
                            .lineno = lineno,
                            .colStart = funcNameExpr->columnStart,
                            .colLen = callColLen};
        AddInstruction(loadOps);

        // Push arguments (iterate through list elements, not the list itself)
        const auto &argsList = expr->expr.Call.list->expr.List;
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }
        InstCall call = {.inst = Inst_CallOps,
                         .offset = static_cast<ssize_t>(argsList.len),
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
        return true;
      }

      // `builtin.<intrinsic>(...)` escape hatch: bare member resolution is
      // attribute-first (spec 7.5.7), so an attribute shadowing an intrinsic
      // needs an explicit way to reach the builtin. Emit the same sequence as
      // the bare intrinsic call path. Recognized only when `builtin` is not a
      // user binding (local, module symbol, class or alias).
      if (entityName == "builtin" && FindRealLocalIndex("builtin") == -1 && FindGlobalSymbolIndex("builtin") == -1 &&
          declaredClasses_.count("builtin") == 0 && aliasToClass_.count("builtin") == 0) {
        const auto builtinIndex = FindGlobalSymbolIndex(funcName);
        if (builtinIndex != -1 && builtinIndex < intrinsicSize_) {
          if (funcName == "recover" && finallyBodyDepth_ == 0) {
            // SPEC 13.6.1: recover() outside a finally block is rejected
            // exactly like the bare call form.
            ReportError(parser_->filename(), lineno, funcNameExpr->columnStart,
                        "recover() is only allowed inside a finally block (SPEC 13.6.1)");
            exit(EXIT_FAILURE);
          }
          if (attrHasKw) {
            ReportError(parser_->filename(), lineno, funcNameExpr->columnStart,
                        "intrinsic function '" + funcName + "' does not support keyword arguments");
            exit(EXIT_FAILURE);
          }
          int callColLen = expr->columnEnd - expr->columnStart;
          if (callColLen < 1) {
            callColLen = 1;
          }
          InstCall loadIntrinsic = {.inst = Inst_LoadIntrin,
                                    .offset = builtinIndex,
                                    .lineno = lineno,
                                    .colStart = funcNameExpr->columnStart,
                                    .colLen = callColLen};
          AddInstruction(loadIntrinsic);
          const auto &builtinArgsList = expr->expr.Call.list->expr.List;
          for (size_t i = 0; i < builtinArgsList.len; ++i) {
            CallExprHandler(builtinArgsList.values[i]);
          }
          InstCall callIntrinsic = {.inst = Inst_CallIntrin,
                                    .offset = static_cast<ssize_t>(builtinArgsList.len),
                                    .lineno = expr->lineStart,
                                    .colStart = expr->columnStart,
                                    .colLen = callColLen};
          AddInstruction(callIntrinsic);
          LOG_D << "Call builtin escape hatch: " << funcName << " with " << builtinArgsList.len << " args";
          return true;
        }
      }

      // Cross-module class instantiation: module.ClassName(args)
      {
        // Resolve entity name to actual module name (handle aliases like `import mod as ns`)
        std::string modName = entityName;
        auto aliasIter = moduleAliasToName_.find(entityName);
        if (aliasIter != moduleAliasToName_.end()) {
          modName = aliasIter->second;
        }
        auto modInfoIter = sharedModuleData_->infos.find(modName);
        if (modInfoIter != sharedModuleData_->infos.end() && modInfoIter->second.classNames.count(funcName) > 0) {
          // Load module namespace object. Only a declared local of this
          // scope may load as a local; attribute-name strings interned for
          // LoadAttr offsets share the pool but own no frame slot.
          ssize_t modLocal = FindRealLocalIndex(entityName);
          ssize_t modGlobal = (modLocal == -1) ? FindGlobalSymbolIndex(entityName) : -1;
          if (modLocal == -1 && modGlobal == -1) {
            ReportError(parser_->filename(), lineno, funcNameExpr->columnStart,
                        "module '" + entityName + "' not found");
            exit(EXIT_FAILURE);
          }
          int callColLen = expr->columnEnd - expr->columnStart;
          if (callColLen < 1) {
            callColLen = 1;
          }
          InstCall loadMod = {
            .inst = (modGlobal != -1) ? Inst_LoadGlobal : (UseDictAccess() ? Inst_LoadName : Inst_LoadLocal),
            .offset = (modGlobal != -1) ? modGlobal : modLocal,
            .lineno = lineno,
            .colStart = funcNameExpr->columnStart,
            .colLen = callColLen};
          AddInstruction(loadMod);
          // Load class attribute from module
          ssize_t attrIndex = AddSymbol(funcName);
          InstCall loadAttr = {.inst = Inst_LoadAttr,
                               .offset = attrIndex,
                               .lineno = lineno,
                               .colStart = funcNameExpr->columnStart,
                               .colLen = callColLen};
          AddInstruction(loadAttr);

          // Compile-time validation against the imported class's initializer
          // table (SPEC 7.2 / 7.9.1): argument count cap and bare-attribute
          // coverage for both the keyword and sequential forms.
          auto classInitIter = modInfoIter->second.classInits.find(funcName);
          if (classInitIter != modInfoIter->second.classInits.end()) {
            const auto &init = classInitIter->second;
            if (attrHasKw) {
              if (attrPosArgs.size() > init.attrNames.size()) {
                ReportError(parser_->filename(), lineno, expr->columnStart, callColLen,
                            "too many arguments (" + std::to_string(attrPosArgs.size()) + ") for class '" + funcName +
                              "' (max: " + std::to_string(init.attrNames.size()) + ")");
                exit(EXIT_FAILURE);
              }
              std::unordered_set<std::string> covered;
              for (size_t i = 0; i < attrPosArgs.size() && i < init.attrNames.size(); ++i) {
                covered.insert(init.attrNames[i]);
              }
              for (const auto &kw : attrKwPairs) {
                bool known = false;
                for (const auto &an : init.attrNames) {
                  if (an == kw.first) {
                    known = true;
                    break;
                  }
                }
                if (!known) {
                  ReportError(parser_->filename(), lineno, expr->columnStart, callColLen,
                              "class '" + funcName + "' has no attribute named '" + kw.first + "'");
                  exit(EXIT_FAILURE);
                }
                covered.insert(kw.first);
              }
              for (size_t i = 0; i < init.attrNames.size(); ++i) {
                if (!init.hasDefault[i] && covered.count(init.attrNames[i]) == 0) {
                  ReportError(parser_->filename(), lineno, expr->columnStart, callColLen,
                              "initializer must provide value for attribute '" + init.attrNames[i] + "' (class '" +
                                funcName + "' has no default value)");
                  exit(EXIT_FAILURE);
                }
              }
            } else {
              const auto &nsArgsList = expr->expr.Call.list->expr.List;
              if (nsArgsList.len > init.attrNames.size()) {
                ReportError(parser_->filename(), lineno, expr->columnStart, callColLen,
                            "too many arguments (" + std::to_string(nsArgsList.len) + ") for class '" + funcName +
                              "' (max: " + std::to_string(init.attrNames.size()) + ")");
                exit(EXIT_FAILURE);
              }
              for (size_t i = nsArgsList.len; i < init.attrNames.size(); ++i) {
                if (!init.hasDefault[i]) {
                  ReportError(parser_->filename(), lineno, expr->columnStart, callColLen,
                              "initializer must provide value for attribute '" + init.attrNames[i] + "' (class '" +
                                funcName + "' has no default value)");
                  exit(EXIT_FAILURE);
                }
              }
            }
          }

          if (attrHasKw) {
            // Cross-module class instantiation with keyword args
            EmitKeywordArgs(attrPosArgs, attrKwPairs, lineno, funcNameExpr->columnStart, callColLen);
            ssize_t packedOffset =
              (static_cast<ssize_t>(attrPosArgs.size()) << 20) | static_cast<ssize_t>(attrKwPairs.size());
            InstCall newObjKw = {.inst = Inst_DoCallKw,
                                 .offset = packedOffset,
                                 .lineno = expr->lineStart,
                                 .colStart = expr->columnStart,
                                 .colLen = callColLen};
            AddInstruction(newObjKw);
            LOG_D << "Cross-module class instantiation (kw): " << entityName << "." << funcName << " with "
                  << attrPosArgs.size() << " pos args, " << attrKwPairs.size() << " kw args";
          } else {
            // Push positional arguments
            const auto &argsList = expr->expr.Call.list->expr.List;
            for (size_t i = 0; i < argsList.len; ++i) {
              CallExprHandler(argsList.values[i]);
            }
            // Emit NewObject
            InstCall newObj = {.inst = Inst_NewObject,
                               .offset = static_cast<ssize_t>(argsList.len),
                               .lineno = expr->lineStart,
                               .colStart = expr->columnStart,
                               .colLen = callColLen};
            AddInstruction(newObj);
            LOG_D << "Cross-module class instantiation: " << entityName << "." << funcName << " with " << argsList.len
                  << " args";
          }
          return true;
        }
      }

      // Module namespace function call: mod.func(args). When the callee is a
      // recorded top-level function of a source module (see
      // ModuleInfo::funcNames), load the namespace object and the function
      // attribute and call it directly -- no method-name dispatch, no
      // receiver. Non-functions (values, re-exported natives) and namespaces
      // without compile-time info (bytecode-cached modules, outer-scope
      // bindings) fall through to the generic method path as before.
      {
        std::string modName = entityName;
        auto aliasIter = moduleAliasToName_.find(entityName);
        if (aliasIter != moduleAliasToName_.end()) {
          modName = aliasIter->second;
        }
        auto modInfoIter = sharedModuleData_->infos.find(modName);
        if (modInfoIter != sharedModuleData_->infos.end() && !modInfoIter->second.isNative &&
            modInfoIter->second.funcNames.count(funcName) > 0) {
          ssize_t modLocal = FindRealLocalIndex(entityName);
          ssize_t modGlobal = (modLocal == -1) ? FindGlobalSymbolIndex(entityName) : -1;
          if (modLocal != -1 || modGlobal != -1) {
            int callColLen = expr->columnEnd - expr->columnStart;
            if (callColLen < 1) {
              callColLen = 1;
            }
            InstCall loadMod = {
              .inst = (modGlobal != -1) ? Inst_LoadGlobal : (UseDictAccess() ? Inst_LoadName : Inst_LoadLocal),
              .offset = (modGlobal != -1) ? modGlobal : modLocal,
              .lineno = lineno,
              .colStart = funcNameExpr->columnStart,
              .colLen = callColLen};
            AddInstruction(loadMod);

            // Load the function slot from the namespace object
            ssize_t fnAttrIndex = AddSymbol(funcName);
            InstCall loadFn = {.inst = Inst_LoadAttr,
                               .offset = fnAttrIndex,
                               .lineno = lineno,
                               .colStart = funcNameExpr->columnStart,
                               .colLen = callColLen};
            AddInstruction(loadFn);

            if (!attrHasKw) {
              const auto &argsList = expr->expr.Call.list->expr.List;
              for (size_t i = 0; i < argsList.len; ++i) {
                CallExprHandler(argsList.values[i]);
              }
              InstCall call = {.inst = Inst_DoCall,
                               .offset = static_cast<ssize_t>(argsList.len),
                               .lineno = expr->lineStart,
                               .colStart = expr->columnStart,
                               .colLen = callColLen};
              AddInstruction(call);
              LOG_D << "Call module namespace function: " << entityName << "." << funcName << " with " << argsList.len
                    << " args";
            } else {
              EmitKeywordArgs(attrPosArgs, attrKwPairs, lineno, funcNameExpr->columnStart, callColLen);
              ssize_t packedOffset =
                (static_cast<ssize_t>(attrPosArgs.size()) << 20) | static_cast<ssize_t>(attrKwPairs.size());
              InstCall call = {.inst = Inst_DoCallKw,
                               .offset = packedOffset,
                               .lineno = expr->lineStart,
                               .colStart = expr->columnStart,
                               .colLen = callColLen};
              AddInstruction(call);
              LOG_D << "Call module namespace function (kw): " << entityName << "." << funcName << " with "
                    << attrPosArgs.size() << " pos args, " << attrKwPairs.size() << " kw args";
            }
            return true;
          }
        }
      }

      // Parent class method call: ParentClass.method(args)
      // Same-module classes are tracked in declaredClasses_; single-symbol
      // imports (import mod.Base as Base) are tracked in aliasToClass_ and map
      // to the DEFINING class name, which is what the runtime class lookup
      // (FindClassCodeIndex) knows. Both paths emit CallMethodExplicit with
      // the implicit this receiver -- binding this to the class object would
      // break this.attr access inside the parent body (SPEC 7.9.4).
      std::string parentTargetClassName;
      const bool parentIsImported = declaredClasses_.count(entityName) == 0;
      if (!parentIsImported) {
        parentTargetClassName = entityName;
      } else {
        auto importedClassIter = aliasToClass_.find(entityName);
        if (importedClassIter != aliasToClass_.end()) {
          parentTargetClassName = importedClassIter->second;
        }
      }
      if (!parentTargetClassName.empty() &&
          EmitParentClassMethodCall(parentTargetClassName, parentIsImported, entityName, funcName, expr, funcNameExpr,
                                    attrPosArgs, attrKwPairs, attrHasKw)) {
        return true;
      }

      // Method call on this: this.method(args)
      if (entityName == "this") {
        // Load 'this' object
        ssize_t thisIndex = FindSymbolIndex("this");
        if (thisIndex == -1) {
          ReportError(parser_->filename(), lineno, funcNameExpr->columnStart, "'this' not defined in current context");
          exit(EXIT_FAILURE);
        }
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        InstCall loadThis = {.inst = Inst_LoadLocal,
                             .offset = thisIndex,
                             .lineno = lineno,
                             .colStart = funcNameExpr->columnStart,
                             .colLen = callColLen};
        AddInstruction(loadThis);

        // Get method name index for CallMethodImm encoding
        ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
        Constant methodConst;
        methodConst.type = ConstType_str;
        methodConst.value.str = funcName.c_str();
        constantPool(CurrentCodeIndex()).emplace_back(methodConst);

        // Push arguments
        if (!attrHasKw) {
          const auto &argsList = expr->expr.Call.list->expr.List;
          for (size_t i = 0; i < argsList.len; ++i) {
            CallExprHandler(argsList.values[i]);
          }
          // Call method (method name from const pool, no LoadConst needed)
          InstCall callMethod = {.inst = Inst_CallMethodImm,
                                 .offset = (static_cast<ssize_t>(argsList.len) << 24) | methodNameIndex,
                                 .lineno = expr->lineStart,
                                 .colStart = expr->columnStart,
                                 .colLen = callColLen};
          AddInstruction(callMethod);
          LOG_D << "Call method this." << funcName;
        } else {
          // Has keyword args - try de-kwargs via class methodTable
          size_t classIdx = CurrentCode().parentClassCodeIndex;
          auto methodIter = codes_[classIdx].methodTable.find(funcName);
          if (methodIter != codes_[classIdx].methodTable.end()) {
            size_t totalArgs = DeKwargsAndEmitArgs(methodIter->second, 1, attrPosArgs, attrKwPairs, funcName, lineno,
                                                   funcNameExpr->columnStart, callColLen);
            InstCall callMethod = {.inst = Inst_CallMethodImm,
                                   .offset = (static_cast<ssize_t>(totalArgs) << 24) | methodNameIndex,
                                   .lineno = expr->lineStart,
                                   .colStart = expr->columnStart,
                                   .colLen = callColLen};
            AddInstruction(callMethod);
            LOG_D << "Call method this." << funcName << " (de-kwargs) with " << totalArgs << " args";
          } else {
            // Method code index not known - use CallMethodKw (needs method name on stack)
            InstCall loadMethodName = {.inst = Inst_LoadConst,
                                       .offset = methodNameIndex,
                                       .lineno = lineno,
                                       .colStart = funcNameExpr->columnStart,
                                       .colLen = callColLen};
            AddInstruction(loadMethodName);
            EmitKeywordArgs(attrPosArgs, attrKwPairs, lineno, funcNameExpr->columnStart, callColLen);
            ssize_t packedOffset =
              (static_cast<ssize_t>(attrPosArgs.size()) << 20) | static_cast<ssize_t>(attrKwPairs.size());
            InstCall callMethod = {.inst = Inst_CallMethodKw,
                                   .offset = packedOffset,
                                   .lineno = expr->lineStart,
                                   .colStart = expr->columnStart,
                                   .colLen = callColLen};
            AddInstruction(callMethod);
            LOG_D << "Call method this." << funcName << " (kw) with " << attrPosArgs.size() << " pos args, "
                  << attrKwPairs.size() << " kw args";
          }
        }
        return true;
      }

      // General object method call: obj.method(args). Only a declared local
      // of this scope (parameter, assignment, for-in/catch bind, import,
      // this) may load as a local: attribute-name strings interned for
      // LoadAttr/StoreAttr offsets during this.attr compilation share the
      // pool but own no frame slot. Those fall through to the scope chain
      // search below, which resolves bare class-attribute names via
      // this.attr.
      //
      // An entity that resolves nowhere is not a compile error either: the
      // module binding may be defined further down the file (module
      // statements run in order), so the name is loaded by identifier and
      // resolved at runtime -- the same path a bare read of the name takes.
      // An identifier that never binds raises NameError there (SPEC 27.5.10).
      auto emitDeferredEntityLoad = [&]() {
        int entityColLen = funcNameExpr->columnEnd - funcNameExpr->columnStart;
        if (entityColLen < 1) {
          entityColLen = 1;
        }
        InstCall load = {.inst = Inst_LoadName,
                         .offset = AddSymbol(entityName),
                         .lineno = lineno,
                         .colStart = funcNameExpr->columnStart,
                         .colLen = entityColLen};
        AddInstruction(load);
        LOG_D << "Deferred entity load by name: " << entityName;
      };
      bool entityIsRealLocal = false;
      ssize_t objIndex = FindRealLocalIndex(entityName);
      if (objIndex != -1) {
        entityIsRealLocal = true;
      }
      // Attribute-first receiver resolution (spec 7.5.7): a bare class
      // member skips the global tier -- an intrinsic head slot of the same
      // name (attr `input` vs builtin input()) would otherwise win it, emit
      // a bogus LoadGlobal and NameError at runtime. The scope-chain class
      // branch below loads the member via this.attr.
      if (objIndex == -1 && !IsEnclosingClassMember(entityName)) {
        objIndex = FindGlobalSymbolIndex(entityName);
      }
      if (objIndex == -1) {
          // Check scope chain for symbols from outer scopes (e.g., module imports in parent function)
          size_t foundCodeIndex;
          int depth;
          auto scopeChainIndex = FindSymbolInScopeChain(entityName, foundCodeIndex, depth);
          if (scopeChainIndex != -1 && depth > 0) {
            // Check if the found scope is a class -- class attributes are on the object instance,
            // accessible via this.attr, not as upvalues (init frame is temporary and destroyed).
            if (codes_[foundCodeIndex].type == CodeClass) {
              ssize_t thisIndex = FindSymbolIndex("this");
              if (thisIndex != -1) {
                int callColLen = expr->columnEnd - expr->columnStart;
                if (callColLen < 1) {
                  callColLen = 1;
                }
                InstCall loadThis = {.inst = Inst_LoadLocal,
                                     .offset = thisIndex,
                                     .lineno = lineno,
                                     .colStart = funcNameExpr->columnStart,
                                     .colLen = callColLen};
                AddInstruction(loadThis);
                ssize_t attrIndex = AddSymbol(entityName);
                MarkClassAttrRef(entityName);
                InstCall loadEntity = {.inst = Inst_LoadAttr,
                                       .offset = attrIndex,
                                       .lineno = lineno,
                                       .colStart = funcNameExpr->columnStart,
                                       .colLen = callColLen};
                AddInstruction(loadEntity);
                LOG_D << "Load class attr for method call: this." << entityName;
              } else {
                ReportError(parser_->filename(), lineno, funcNameExpr->columnStart, "'this' not found in class method");
                exit(EXIT_FAILURE);
              }
            } else {
              // Found in parent scope. Only a real local of that scope
              // (parameter, assignment, for-in, catch, import, nested
              // declaration) can be captured as an upvalue: method pools also
              // hold attribute-name strings added as LoadAttr/StoreAttr
              // offsets during this.attr compilation, and capturing one of
              // those reads a frame slot nothing ever wrote. Bare attribute
              // names resolve through the captured `this` instead, matching
              // the bare-name read and write of the same name in the method
              // body (SPEC 7.5.7 implicit this).
              bool foundIsRealLocal = codes_[foundCodeIndex].localDeclNames.count(entityName) > 0;
              size_t foundClassIdx = codes_[foundCodeIndex].parentClassCodeIndex;
              bool nameIsClassAttr = foundClassIdx > 0 && foundClassIdx < codes_.size() &&
                                     codes_[foundClassIdx].type == CodeClass &&
                                     codes_[foundClassIdx].classAttrNames.count(entityName) > 0;
              size_t thisCodeIndex = 0;
              int thisDepth = 0;
              auto thisScopeIndex = FindSymbolInScopeChain("this", thisCodeIndex, thisDepth);
              int callColLen = expr->columnEnd - expr->columnStart;
              if (callColLen < 1) {
                callColLen = 1;
              }
              if (!foundIsRealLocal && nameIsClassAttr && thisScopeIndex != -1 && thisDepth > 0) {
                ssize_t thisUpvalIndex = UpvalueIndexForName("this");
                PropagateFreeVar("this", thisDepth);

                InstCall loadThis = {.inst = Inst_LoadUpvalue,
                                     .offset = thisUpvalIndex,
                                     .lineno = lineno,
                                     .colStart = funcNameExpr->columnStart,
                                     .colLen = callColLen};
                AddInstruction(loadThis);

                ssize_t attrIndex = AddSymbol(entityName);
                {
                  auto _flatIter = codes_[foundClassIdx].attrNameToFlatIndex.find(entityName);
                  if (_flatIter != codes_[foundClassIdx].attrNameToFlatIndex.end()) {
                    codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                            _flatIter->second);
                  }
                }
                InstCall loadEntity = {.inst = Inst_LoadAttr,
                                       .offset = attrIndex,
                                       .lineno = lineno,
                                       .colStart = funcNameExpr->columnStart,
                                       .colLen = callColLen};
                AddInstruction(loadEntity);
                LOG_D << "Load class attr for method call via captured this." << entityName;
              } else if (foundIsRealLocal) {
                ssize_t upvalIndex = UpvalueIndexForName(entityName);
                PropagateFreeVar(entityName, depth);
                InstCall loadObj = {.inst = Inst_LoadUpvalue,
                                    .offset = upvalIndex,
                                    .lineno = lineno,
                                    .colStart = funcNameExpr->columnStart,
                                    .colLen = callColLen};
                AddInstruction(loadObj);
                LOG_D << "Load object from outer scope: " << entityName << " depth " << depth;
              } else {
                emitDeferredEntityLoad();
              }
            }
        } else {
          emitDeferredEntityLoad();
        }
      } else if (entityIsRealLocal) {
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        InstCall loadObj = {.inst = (UseDictAccess() && entityName != "this") ? Inst_LoadName : Inst_LoadLocal,
                            .offset = objIndex,
                            .lineno = lineno,
                            .colStart = funcNameExpr->columnStart,
                            .colLen = callColLen};
        AddInstruction(loadObj);
      } else {
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        InstCall loadObj = {.inst = Inst_LoadGlobal,
                            .offset = objIndex,
                            .lineno = lineno,
                            .colStart = funcNameExpr->columnStart,
                            .colLen = callColLen};
        AddInstruction(loadObj);
      }

      // Get method name index for CallMethodImm encoding
      int callColLen = expr->columnEnd - expr->columnStart;
      if (callColLen < 1) {
        callColLen = 1;
      }
      ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
      Constant methodConst;
      methodConst.type = ConstType_str;
      methodConst.value.str = funcName.c_str();
      constantPool(CurrentCodeIndex()).emplace_back(methodConst);

      // Push arguments
      if (!attrHasKw) {
        const auto &argsList = expr->expr.Call.list->expr.List;
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }
        InstCall callMethod = {.inst = Inst_CallMethodImm,
                               .offset = (static_cast<ssize_t>(argsList.len) << 24) | methodNameIndex,
                               .lineno = expr->lineStart,
                               .colStart = expr->columnStart,
                               .colLen = callColLen};
        AddInstruction(callMethod);
        LOG_D << "Call method " << entityName << "." << funcName;
      } else {
        // Has keyword args - use CallMethodKw (dynamic target, object type unknown)
        InstCall loadMethodName = {.inst = Inst_LoadConst,
                                   .offset = methodNameIndex,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = callColLen};
        AddInstruction(loadMethodName);
        EmitKeywordArgs(attrPosArgs, attrKwPairs, lineno, funcNameExpr->columnStart, callColLen);
        ssize_t packedOffset =
          (static_cast<ssize_t>(attrPosArgs.size()) << 20) | static_cast<ssize_t>(attrKwPairs.size());
        InstCall callMethod = {.inst = Inst_CallMethodKw,
                               .offset = packedOffset,
                               .lineno = expr->lineStart,
                               .colStart = expr->columnStart,
                               .colLen = callColLen};
        AddInstruction(callMethod);
        LOG_D << "Call method " << entityName << "." << funcName << " (kw) with " << attrPosArgs.size() << " pos args, "
              << attrKwPairs.size() << " kw args";
      }
      return true;
    }

    // Module-qualified parent class method call: mod.Class.method(args)
    // Same CallMethodExplicit shape as the plain-name forms above; the entity
    // is a module namespace attribute instead of a bare class name. Without
    // this branch the class object itself becomes the receiver and this.attr
    // inside the body fails (SPEC 7.9.4).
    if (entity->type == ExprType_Attribute && attr->type == ExprType_Name &&
        entity->expr.Attribute.entity->type == ExprType_Name &&
        entity->expr.Attribute.attribute->type == ExprType_Name) {
      const auto &nsName = *entity->expr.Attribute.entity->expr.Name.identifier;
      const auto &nsClassName = *entity->expr.Attribute.attribute->expr.Name.identifier;
      std::string modName = nsName;
      auto modAliasIter = moduleAliasToName_.find(nsName);
      if (modAliasIter != moduleAliasToName_.end()) {
        modName = modAliasIter->second;
      }
      auto nsModInfoIter = sharedModuleData_->infos.find(modName);
      if (nsModInfoIter != sharedModuleData_->infos.end() && nsModInfoIter->second.classNames.count(nsClassName) > 0) {
        if (EmitParentClassMethodCall(nsClassName, true, nsName + "." + nsClassName, *attr->expr.Name.identifier, expr,
                                      funcNameExpr, attrPosArgs, attrKwPairs, attrHasKw)) {
          return true;
        }
      }
    }

    // Not a namespace call - handle as method call (obj.method(args))
    // For method calls, we need: [object, methodName, args...] on stack, then CallMethod

    // Load the object
    CallExprHandler(entity);

    // Get method name index for CallMethodImm encoding
    const auto &attrName = *attr->expr.Name.identifier;
    ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
    Constant methodConst;
    methodConst.type = ConstType_str;
    methodConst.value.str = attrName.c_str();
    constantPool(CurrentCodeIndex()).emplace_back(methodConst);
    int callColLen = expr->columnEnd - expr->columnStart;
    if (callColLen < 1) {
      callColLen = 1;
    }

    // Push arguments
    if (!attrHasKw) {
      const auto &argsList = expr->expr.Call.list->expr.List;
      for (size_t i = 0; i < argsList.len; ++i) {
        CallExprHandler(argsList.values[i]);
      }
      // CallMethodImm instruction (stack: [object, args...], method name from const pool)
      InstCall callMethod = {.inst = Inst_CallMethodImm,
                             .offset = (static_cast<ssize_t>(argsList.len) << 24) | methodNameIndex,
                             .lineno = expr->lineStart,
                             .colStart = expr->columnStart,
                             .colLen = callColLen};
      AddInstruction(callMethod);
      LOG_D << "Call method: " << attrName << " with " << argsList.len << " args";
    } else {
      // Has keyword args - use CallMethodKw (dynamic target)
      InstCall loadMethodName = {.inst = Inst_LoadConst,
                                 .offset = methodNameIndex,
                                 .lineno = funcNameExpr->lineStart,
                                 .colStart = funcNameExpr->columnStart,
                                 .colLen = callColLen};
      AddInstruction(loadMethodName);
      EmitKeywordArgs(attrPosArgs, attrKwPairs, funcNameExpr->lineStart, funcNameExpr->columnStart, callColLen);
      ssize_t packedOffset =
        (static_cast<ssize_t>(attrPosArgs.size()) << 20) | static_cast<ssize_t>(attrKwPairs.size());
      InstCall callMethod = {.inst = Inst_CallMethodKw,
                             .offset = packedOffset,
                             .lineno = expr->lineStart,
                             .colStart = expr->columnStart,
                             .colLen = callColLen};
      AddInstruction(callMethod);
      LOG_D << "Call method: " << attrName << " (kw) with " << attrPosArgs.size() << " pos args, " << attrKwPairs.size()
            << " kw args";
    }
    return true;
  }

  if (funcNameExpr->type == ExprType_Name) {
    const auto &funcName = *funcNameExpr->expr.Name.identifier;
    const auto lineno = funcNameExpr->lineStart;

    // Separate positional args and keyword arg pairs from the args list
    std::vector<ExprConstPtr> positionalArgs;
    std::vector<std::pair<std::string, ExprConstPtr>> keywordPairs;
    bool hasKeywordArgs = false;
    if (expr->expr.Call.list != nullptr) {
      const auto &argsList = expr->expr.Call.list->expr.List;
      for (size_t i = 0; i < argsList.len; ++i) {
        if (IsKeywordArgPair(argsList.values[i])) {
          keywordPairs.emplace_back(GetKeywordArgName(argsList.values[i]), GetKeywordArgValue(argsList.values[i]));
        } else {
          positionalArgs.emplace_back(argsList.values[i]);
        }
      }
      hasKeywordArgs = !keywordPairs.empty();
    }

    const auto index = FindGlobalSymbolIndex(funcName);
    // Skip the intrinsic fast-path when a local binding (function-scope
    // import like `import mod.Add as sum`) or a module-scope shadowed
    // intrinsic overrides the builtin. Fall through to the normal
    // LoadLocal/LoadGlobal + DoCall path below.
    const auto shadowLocalIdx = FindSymbolIndex(funcName);
    const bool shadowedByLocal = (CurrentCode().type != CodeModule && functionShadowedIntrinsics_.count(funcName) > 0 &&
                                  shadowLocalIdx != -1 && !IsOuterScopeSymbol(funcName));
    const bool shadowedInModule =
      (index != -1 && index < intrinsicSize_ && moduleScopeShadowedIntrinsics_.count(index) > 0);
    if (index != -1 && index < intrinsicSize_ && !shadowedByLocal && !shadowedInModule) {  // Call intrinsic.
      if (funcName == "recover" && finallyBodyDepth_ == 0) {
        // SPEC 13.6.1: recover() consumes (or misses) an in-flight panic -
        // outside a finally block the call is a silent programming error,
        // rejected here instead of returning a misleading void at runtime.
        ReportError(parser_->filename(), lineno, funcNameExpr->columnStart,
                    "recover() is only allowed inside a finally block (SPEC 13.6.1)");
        exit(EXIT_FAILURE);
      }
      // Only a whitelist of intrinsics accept keyword arguments; the rest reject them.
      bool intrinsicAllowsKw = (funcName == "sorted");
      if (hasKeywordArgs && !intrinsicAllowsKw) {
        ReportError(parser_->filename(), lineno, funcNameExpr->columnStart,
                    "intrinsic function '" + funcName + "' does not support keyword arguments");
        exit(EXIT_FAILURE);
      }
      int callColLen = expr->columnEnd - expr->columnStart;
      if (callColLen < 1) {
        callColLen = 1;
      }
      InstCall loadIntrinsic = {.inst = Inst_LoadIntrin,
                                .offset = index,
                                .lineno = lineno,
                                .colStart = funcNameExpr->columnStart,
                                .colLen = callColLen};
      LOG_D << "intrinsic name: " << funcName << ", index: " << loadIntrinsic.offset << ", size: " << intrinsicSize_;
      AddInstruction(loadIntrinsic);

      // Push arguments. Intrinsics that accept kwargs use the standard kwarg
      // stack layout: posArgs, then kwNameStr+kwValue pairs.
      const auto &argsList = expr->expr.Call.list->expr.List;
      if (hasKeywordArgs) {
        EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
      } else {
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }
      }
      int colStart, colLen;
      if (funcName == "assert") {
        // Point ^ inside parentheses: assert(^~~~~~~)
        const auto &group = expr->expr.Call.list;
        colStart = group->columnStart + 1;
        colLen = group->columnEnd - group->columnStart - 2;
        if (colLen < 1) {
          colLen = 1;
        }
      } else {
        colStart = expr->columnStart;
        colLen = expr->columnEnd - expr->columnStart;
        if (colLen < 1) {
          colLen = 1;
        }
      }
      InstCall call = {.inst = Inst_CallIntrin,
                       .offset = hasKeywordArgs ? ((static_cast<ssize_t>(positionalArgs.size()) << 20) |
                                                   static_cast<ssize_t>(keywordPairs.size()))
                                                : static_cast<ssize_t>(argsList.len),
                       .lineno = expr->lineStart,
                       .colStart = colStart,
                       .colLen = colLen};
      AddInstruction(call);
      return true;
    }

    const auto localIndex = FindSymbolIndex(funcName);
    const auto globalIndex = FindGlobalSymbolIndex(funcName);

    // Also check scope chain for nested classes
    size_t foundCodeIndex;
    int depth;
    auto scopeChainIndex = FindSymbolInScopeChain(funcName, foundCodeIndex, depth);
    if (std::getenv("AL_UV_DEBUG") != nullptr && funcName == "mk") {
      std::fprintf(stderr, "[UVDBG] call-resolve mk local=%zd global=%zd chain=%zd depth=%d stack=%zu code=%s\n",
                   localIndex, globalIndex, scopeChainIndex, depth, codeStack_.size(), CurrentCode().name.c_str());
    }

    // Check if this is a class or class alias (before checking local/global function)
    // Classes use NewObject, aliases of classes also use NewObject
    std::string actualClassName;
    bool isClassOrAlias = false;

    if (declaredClasses_.count(funcName) > 0) {
      // Direct class name
      actualClassName = funcName;
      isClassOrAlias = true;
    } else if (aliasToClass_.count(funcName) > 0) {
      // Class alias
      actualClassName = aliasToClass_[funcName];
      isClassOrAlias = true;
    }

    if (isClassOrAlias) {
      // Whole-call span for compile-error carets (^~~~) reported below: the
      // initializer call itself is the offending construct.
      int callSpanStart = expr->columnStart;
      int callSpanLen = expr->columnEnd - expr->columnStart;
      if (callSpanLen < 1) {
        callSpanLen = 1;
      }

      // Get class attribute info (use actual class name, not alias name).
      // A declared class of this compilation unit without a ClassInfo entry is
      // still being compiled (e.g. a later sibling nested class referenced from
      // an earlier one) -- reject with a guiding error instead of falling back
      // to an empty attribute table, which produced misleading "(max: 0)"
      // arity errors. Imported-class aliases never take this path: their actual
      // class name is not in declaredClasses_.
      auto classInfoIter = classInfos_.find(actualClassName);
      if (classInfoIter == classInfos_.end() && declaredClasses_.count(actualClassName) > 0) {
        ReportError(parser_->filename(), lineno, callSpanStart, callSpanLen,
                    "class '" + actualClassName + "' is still being compiled and cannot be instantiated yet");
        exit(EXIT_FAILURE);
      }
      const ClassInfo info = (classInfoIter != classInfos_.end()) ? classInfoIter->second : ClassInfo();

      // Case 1: Class name alone (no args) - treat as alias, just load class slot
      // Case 2: Class() empty initializer - create object with defaults
      // Case 3: Class(attr=val) named initializer - create object with named args
      // Case 4: Class(val1, val2) sequential initializer - create object with positional args

      // Find class symbol in local, global, or scope chain
      ssize_t classSymbolIndex = -1;
      bool loadFromScopeChain = false;
      ssize_t scopeChainUpvalIndex = -1;

      if (globalIndex != -1) {
        classSymbolIndex = globalIndex;
      } else if (localIndex != -1 && !IsOuterScopeSymbol(funcName)) {
        // Use local only if NOT from outer scope (avoid using LoadLocal for closure symbols)
        classSymbolIndex = localIndex;
      } else if (scopeChainIndex != -1 && depth > 0) {
        // Found in parent scope (nested class in parent class/function)
        // Class attributes (including nested classes) are on the object instance,
        // accessible via this.attr, not as upvalues (init frame is temporary).
        if (codes_[foundCodeIndex].type == CodeClass) {
          // Load nested class via this.attr (class is stored as object attribute)
          ssize_t thisIndex = FindSymbolIndex("this");
          if (thisIndex != -1) {
            loadFromScopeChain = false;  // Use this.attr instead of LoadUpvalue
            classSymbolIndex = -2;       // Special marker: load via this.attr
          } else {
            // Fallback to upvalue if 'this' not available
            loadFromScopeChain = true;
            classSymbolIndex = scopeChainIndex;
            scopeChainUpvalIndex = UpvalueIndexForName(funcName);
            PropagateFreeVar(funcName, depth);
          }
        } else {
          loadFromScopeChain = true;
          classSymbolIndex = scopeChainIndex;
          scopeChainUpvalIndex = UpvalueIndexForName(funcName);
          PropagateFreeVar(funcName, depth);
        }
      }

      if (classSymbolIndex == -1) {
        int nameSpanLen = funcNameExpr->columnEnd - funcNameExpr->columnStart;
        if (nameSpanLen < 1) {
          nameSpanLen = 1;
        }
        ReportError(parser_->filename(), lineno, funcNameExpr->columnStart, nameSpanLen,
                    "class '" + funcName + "' symbol not found");
        exit(EXIT_FAILURE);
      }

      // Check if this has parentheses (expr->expr.Call.list != nullptr means Call expression)
      if (expr->expr.Call.list == nullptr) {
        // Case 1: Class name alone - just load class slot (alias)
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        if (classSymbolIndex == -2) {
          // Load nested class via this.attr -- mark as outer scope symbol
          // so subsequent references also use this.attr (not LoadLocal)
          MarkClassAttrRef(funcName);
          ssize_t thisIndex = FindSymbolIndex("this");
          InstCall loadThis = {.inst = Inst_LoadLocal,
                               .offset = thisIndex,
                               .lineno = lineno,
                               .colStart = funcNameExpr->columnStart,
                               .colLen = callColLen};
          AddInstruction(loadThis);
          ssize_t attrIndex = AddSymbol(funcName);
          InstCall loadAttr = {.inst = Inst_LoadAttr,
                               .offset = attrIndex,
                               .lineno = lineno,
                               .colStart = funcNameExpr->columnStart,
                               .colLen = callColLen};
          AddInstruction(loadAttr);
          LOG_D << "Load nested class alias: " << funcName << " via this." << funcName;
        } else {
          InstType loadInst =
            loadFromScopeChain ? Inst_LoadUpvalue : (globalIndex != -1 ? Inst_LoadGlobal : Inst_LoadLocal);
          ssize_t loadOffset = loadFromScopeChain ? scopeChainUpvalIndex : classSymbolIndex;
          InstCall loadClass = {.inst = loadInst,
                                .offset = loadOffset,
                                .lineno = lineno,
                                .colStart = funcNameExpr->columnStart,
                                .colLen = callColLen};
          AddInstruction(loadClass);
          LOG_D << "Load class alias: " << funcName << (loadFromScopeChain ? " (from upvalue)" : "");
        }
        return true;
      }

      // Has parentheses - this is an initializer
      // Load class slot first
      int callColLen = expr->columnEnd - expr->columnStart;
      if (callColLen < 1) {
        callColLen = 1;
      }
      if (classSymbolIndex == -2) {
        // Load nested class via this.attr -- mark as outer scope symbol
        UpvalueIndexForName(funcName);  // Add to outerScopeSymbolVec_ for IsOuterScopeSymbol check
        ssize_t thisIndex = FindSymbolIndex("this");
        InstCall loadThis = {.inst = Inst_LoadLocal,
                             .offset = thisIndex,
                             .lineno = lineno,
                             .colStart = funcNameExpr->columnStart,
                             .colLen = callColLen};
        AddInstruction(loadThis);
        ssize_t attrIndex = AddSymbol(funcName);
        InstCall loadAttr = {.inst = Inst_LoadAttr,
                             .offset = attrIndex,
                             .lineno = lineno,
                             .colStart = funcNameExpr->columnStart,
                             .colLen = callColLen};
        AddInstruction(loadAttr);
        LOG_D << "Load nested class: " << funcName << " via this." << funcName;
      } else {
        InstType loadInst =
          loadFromScopeChain ? Inst_LoadUpvalue : (globalIndex != -1 ? Inst_LoadGlobal : Inst_LoadLocal);
        ssize_t loadOffset = loadFromScopeChain ? scopeChainUpvalIndex : classSymbolIndex;
        InstCall loadClass = {.inst = loadInst,
                              .offset = loadOffset,
                              .lineno = lineno,
                              .colStart = funcNameExpr->columnStart,
                              .colLen = callColLen};
        AddInstruction(loadClass);
      }

      const auto &argsList = expr->expr.Call.list->expr.List;

      // Determine initializer style: named (attr=val) or sequential (val1, val2)
      // The legacy `name(list)` sugar (attr bound to the argument list) counts
      // ONLY when the callee name is an actual attribute of the class --
      // otherwise a bare call in first position (Inner(Get())) is a plain
      // positional value and must compile as one (spec 7.5.7).
      auto legacySugarTarget = [&info, this, &funcName](const ExprConstPtr &elem) {
        if (elem == nullptr || elem->type != ExprType_Call || elem->expr.Call.function == nullptr ||
            elem->expr.Call.function->type != ExprType_Name) {
          return false;
        }
        const std::string &callee = *elem->expr.Call.function->expr.Name.identifier;
        if (std::find(info.attrNames.begin(), info.attrNames.end(), callee) != info.attrNames.end()) {
          return true;
        }
        auto initIter = importedClassInits_.find(funcName);
        if (initIter != importedClassInits_.end()) {
          const auto &init = initIter->second;
          return std::find(init.attrNames.begin(), init.attrNames.end(), callee) != init.attrNames.end();
        }
        return false;
      };
      bool isNamedInitializer = false;
      if (argsList.len > 0) {
        ExprConstPtr firstElem = argsList.values[0];
        if (IsKeywordArgPair(firstElem)) {
          isNamedInitializer = true;
        } else if (legacySugarTarget(firstElem)) {
          isNamedInitializer = true;
        }
      }

      // Imported class with keyword arguments: no compiler-side ClassInfo
      // exists (the attribute table lives in the defining module), so the
      // initializer cannot be expanded at compile time. Defer binding to the
      // runtime keyword-arg path -- the VM matches arguments against the
      // class's argNames (spec 7.2.2 / 7.3 named init through symbol-imported
      // classes and aliases, 12.1.3). This also covers mixed positional +
      // named argument lists, which the sequential alias path cannot express.
      // Form detection: a `name=value` pair anywhere makes this the kw form
      // (mixed positional + named lists are supported for imported classes,
      // SPEC 12.1.12); the legacy `name(list)` sugar counts only in FIRST
      // position -- a class-construction call in a later argument position
      // (B(7, 8, S(), "owner")) is a plain positional value, not a binding.
      bool argsHaveKwPairs = false;
      for (size_t i = 0; i < argsList.len; ++i) {
        ExprConstPtr argExpr = argsList.values[i];
        if (IsKeywordArgPair(argExpr)) {
          argsHaveKwPairs = true;
          break;
        }
        if (i == 0 && legacySugarTarget(argExpr)) {
          argsHaveKwPairs = true;
          break;
        }
      }
      if (classInfoIter == classInfos_.end() && argsHaveKwPairs) {
        std::vector<ExprConstPtr> runPosArgs;
        std::vector<std::pair<std::string, ExprConstPtr>> runKwPairs;
        for (size_t i = 0; i < argsList.len; ++i) {
          ExprConstPtr pairExpr = argsList.values[i];
          if (IsKeywordArgPair(pairExpr)) {
            runKwPairs.emplace_back(GetKeywordArgName(pairExpr), GetKeywordArgValue(pairExpr));
          } else if (i == 0 && legacySugarTarget(pairExpr)) {
            // Legacy `name(list)` sugar, first position only and only when the
            // callee names a real attribute (the form selector above matched
            // it). Calls in later argument positions are plain positional
            // values -- e.g. inline class constructions.
            runKwPairs.emplace_back(*pairExpr->expr.Call.function->expr.Name.identifier, pairExpr->expr.Call.list);
          } else {
            runPosArgs.emplace_back(pairExpr);
          }
        }
        int kwCallColLen = expr->columnEnd - expr->columnStart;
        if (kwCallColLen < 1) {
          kwCallColLen = 1;
        }
        // Compile-time validation against the imported class's initializer
        // table: positional args cover the first N attributes (runtime kw
        // fills positionally), keyword args cover by name; bare attributes
        // left uncovered are rejected here (SPEC 7.2 / 7.9.1).
        {
          auto initIter = importedClassInits_.find(funcName);
          if (initIter != importedClassInits_.end()) {
            const auto &init = initIter->second;
            std::string importedClassName = actualClassName;
            if (runPosArgs.size() > init.attrNames.size()) {
              ReportError(parser_->filename(), lineno, expr->columnStart, callColLen,
                          "too many arguments (" + std::to_string(runPosArgs.size()) + ") for class '" +
                            importedClassName + "' (max: " + std::to_string(init.attrNames.size()) + ")");
              exit(EXIT_FAILURE);
            }
            std::unordered_set<std::string> covered;
            for (size_t i = 0; i < runPosArgs.size() && i < init.attrNames.size(); ++i) {
              covered.insert(init.attrNames[i]);
            }
            for (const auto &kw : runKwPairs) {
              bool known = false;
              for (const auto &an : init.attrNames) {
                if (an == kw.first) {
                  known = true;
                  break;
                }
              }
              if (!known) {
                ReportError(parser_->filename(), lineno, expr->columnStart, callColLen,
                            "class '" + importedClassName + "' has no attribute named '" + kw.first + "'");
                exit(EXIT_FAILURE);
              }
              covered.insert(kw.first);
            }
            for (size_t i = 0; i < init.attrNames.size(); ++i) {
              if (!init.hasDefault[i] && covered.count(init.attrNames[i]) == 0) {
                ReportError(parser_->filename(), lineno, expr->columnStart, callColLen,
                            "initializer must provide value for attribute '" + init.attrNames[i] + "' (class '" +
                              importedClassName + "' has no default value)");
                exit(EXIT_FAILURE);
              }
            }
          }
        }
        EmitKeywordArgs(runPosArgs, runKwPairs, lineno, funcNameExpr->columnStart, kwCallColLen);
        ssize_t packedOffset =
          (static_cast<ssize_t>(runPosArgs.size()) << 20) | static_cast<ssize_t>(runKwPairs.size());
        InstCall newObjKw = {.inst = Inst_DoCallKw,
                             .offset = packedOffset,
                             .lineno = expr->lineStart,
                             .colStart = expr->columnStart,
                             .colLen = kwCallColLen};
        AddInstruction(newObjKw);
        LOG_D << "Imported class initializer (runtime kw): " << funcName << " (class " << actualClassName << ") with "
              << runPosArgs.size() << " pos args, " << runKwPairs.size() << " kw args";
        return true;
      }

      if (isNamedInitializer) {
        // Case 3: Named initializer - Class(attr=val, attr2=val2)
        // Collect user-specified values
        std::unordered_map<std::string, ExprConstPtr> userValues;
        for (size_t i = 0; i < argsList.len; ++i) {
          ExprConstPtr pairExpr = argsList.values[i];
          if (IsKeywordArgPair(pairExpr)) {
            const auto &attrName = GetKeywordArgName(pairExpr);
            userValues[attrName] = GetKeywordArgValue(pairExpr);
          } else if (legacySugarTarget(pairExpr)) {
            // Legacy `name(list)` sugar: bind the named attribute to the
            // argument list. Bare calls whose callee is not an attribute are
            // plain positional values and have no slot in named mode -- keep
            // the pre-existing drop rather than inventing a binding.
            const auto &attrName = *pairExpr->expr.Call.function->expr.Name.identifier;
            userValues[attrName] = pairExpr->expr.Call.list;
          }
        }

        // Push by attribute order, fill unspecified with defaults
        for (size_t i = 0; i < info.attrNames.size(); ++i) {
          const std::string &attrName = info.attrNames[i];
          auto userValIter = userValues.find(attrName);
          if (userValIter != userValues.end()) {
            // User provided value - compile it
            CallExprHandler(userValIter->second);
          } else if (info.attrDefaults[i] != nullptr) {
            // Has default value
            if (info.attrDefaults[i]->type == ExprType_Literal) {
              // Literal default: push constant directly
              CallExprHandler(info.attrDefaults[i]);
            } else {
              // Non-literal default: push placeholder (will be filled by class bytecode execution)
              // The class bytecode has initialization instructions that will execute during NewObject
              int callColLen = expr->columnEnd - expr->columnStart;
              if (callColLen < 1) {
                callColLen = 1;
              }
              InstCall loadVoid = {.inst = Inst_LoadConst,
                                   .offset = -1,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = callColLen};
              AddInstruction(loadVoid);
            }
          } else {
            // No default expression. The attribute may still have a value:
            // (1) a constant default patched in from a cross-module parent
            // (inherited attrs carry nullptr defaults in this class's
            // ClassInfo, but the parent's literal initializer lands in the
            // child's constants table), or (2) the class's init bytecode,
            // which fills it at NewObject time (non-literal inherited
            // default copied from a cross-module parent).
            const auto &namedClassCode = codes_[info.classCodeIndex];
            auto namedSymIt = namedClassCode.symbolIndex.find(attrName);
            bool hasValue = false;
            if (namedSymIt != namedClassCode.symbolIndex.end()) {
              size_t namedSymIdx = static_cast<size_t>(namedSymIt->second);
              if (namedSymIdx < namedClassCode.constants.size() && namedClassCode.constants[namedSymIdx].type != End) {
                // Constant default (own or patched from the parent): copy it
                // into this pool and load it, mirroring the sequential path.
                const auto &namedConst = namedClassCode.constants[namedSymIdx];
                size_t currentConstIndex = constantPool(CurrentCodeIndex()).size();
                constantPool(CurrentCodeIndex()).emplace_back(namedConst);
                auto &copied = constantPool(CurrentCodeIndex()).back();
                if ((copied.type == ConstType_str || copied.type == ConstType_fstr) && copied.value.str != nullptr) {
                  copied.value.str = InternString(ConstantString(copied));
                }
                int callColLen = expr->columnEnd - expr->columnStart;
                if (callColLen < 1) {
                  callColLen = 1;
                }
                InstCall loadConst = {.inst = Inst_LoadConst,
                                      .offset = static_cast<ssize_t>(currentConstIndex),
                                      .lineno = lineno,
                                      .colStart = funcNameExpr->columnStart,
                                      .colLen = callColLen};
                AddInstruction(loadConst);
                hasValue = true;
              } else if (ClassInitStoresToSymbol(namedClassCode, namedSymIt->second)) {
                int callColLen = expr->columnEnd - expr->columnStart;
                if (callColLen < 1) {
                  callColLen = 1;
                }
                InstCall loadVoid = {.inst = Inst_LoadConst,
                                     .offset = -1,
                                     .lineno = lineno,
                                     .colStart = funcNameExpr->columnStart,
                                     .colLen = callColLen};
                AddInstruction(loadVoid);
                hasValue = true;
              }
            }
            if (!hasValue) {
              ReportError(parser_->filename(), lineno, expr->columnStart, callColLen,
                          "initializer must provide value for attribute '" + attrName + "' (class '" + actualClassName +
                            "' has no default value)");
              exit(EXIT_FAILURE);
            }
          }
        }

        InstCall newObj = {.inst = Inst_NewObject,
                           .offset = static_cast<ssize_t>(info.attrNames.size()),
                           .lineno = expr->lineStart,
                           .colStart = expr->columnStart,
                           .colLen = callColLen};
        AddInstruction(newObj);
        LOG_D << "Named initializer: " << funcName << " (class " << actualClassName << ") with "
              << info.attrNames.size() << " attributes";
        return true;
      } else {
        // Case 2 or 4: Sequential initializer - Class() or Class(val1, val2)
        // Imported class alias -- no local class info, push args as-is
        if (aliasToClass_.count(funcName) > 0) {
          // Compile-time validation against the imported class's initializer
          // table (SPEC 7.2 / 7.9.1): bare attributes (no initializer
          // anywhere) must be provided, and the argument count is capped at
          // the attribute count.
          auto initIter = importedClassInits_.find(funcName);
          if (initIter != importedClassInits_.end()) {
            const auto &init = initIter->second;
            std::string importedClassName = aliasToClass_[funcName];
            if (argsList.len > init.attrNames.size()) {
              ReportError(parser_->filename(), lineno, expr->columnStart, callColLen,
                          "too many arguments (" + std::to_string(argsList.len) + ") for class '" + importedClassName +
                            "' (max: " + std::to_string(init.attrNames.size()) + ")");
              exit(EXIT_FAILURE);
            }
            for (size_t i = argsList.len; i < init.attrNames.size(); ++i) {
              if (!init.hasDefault[i]) {
                ReportError(parser_->filename(), lineno, expr->columnStart, callColLen,
                            "initializer must provide value for attribute '" + init.attrNames[i] + "' (class '" +
                              importedClassName + "' has no default value)");
                exit(EXIT_FAILURE);
              }
            }
          }
          for (size_t i = 0; i < argsList.len; ++i) {
            CallExprHandler(argsList.values[i]);
          }
          int seqColLen = expr->columnEnd - expr->columnStart;
          if (seqColLen < 1) {
            seqColLen = 1;
          }
          InstCall newObj = {.inst = Inst_NewObject,
                             .offset = static_cast<ssize_t>(argsList.len),
                             .lineno = expr->lineStart,
                             .colStart = expr->columnStart,
                             .colLen = seqColLen};
          AddInstruction(newObj);
          LOG_D << "Imported class sequential init: " << funcName << " with " << argsList.len << " args";
          return true;
        }
        // Check args count <= attr count (allow fewer, fill with defaults)
        if (argsList.len > info.attrNames.size()) {
          ReportError(parser_->filename(), lineno, expr->columnStart, callColLen,
                      "too many arguments (" + std::to_string(argsList.len) + ") for class '" + actualClassName +
                        "' (max: " + std::to_string(info.attrNames.size()) + ")");
          exit(EXIT_FAILURE);
        }

        // Native class path: info.classCodeIndex == static_cast<size_t>(-1) sentinel.
        if (info.classCodeIndex == static_cast<size_t>(-1)) {
          // Native classes have no Code entry. Push args in attrNames order.
          for (size_t i = 0; i < info.attrNames.size(); ++i) {
            if (i < argsList.len) {
              CallExprHandler(argsList.values[i]);
            } else {
              // No user value -- push void (factory receives SlotVoid for unspecified attrs).
              InstCall loadVoid = {.inst = Inst_LoadConst,
                                   .offset = -1,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = callColLen};
              AddInstruction(loadVoid);
            }
          }
          InstCall newObj = {.inst = Inst_NewObject,
                             .offset = static_cast<ssize_t>(info.attrNames.size()),
                             .lineno = expr->lineStart,
                             .colStart = expr->columnStart,
                             .colLen = callColLen};
          AddInstruction(newObj);
          return true;
        }

        // IMPORTANT: Push arguments in SYMBOL order, not attribute order
        // Symbols include nested classes at the front, which need placeholders
        // For nested classes (found in parent scope via scope chain):
        // - Use the nested class's code index for classCode and symbols
        // - Use foundCodeIndex (parent) to find which nested classes belong to parent
        ssize_t classCodeIdx = -1;
        ssize_t parentCodeIdx = -1;  // Parent class code index (for nestedClassNames lookup)
        if (depth > 0 && scopeChainIndex != -1) {
          // This may be a nested class found in parent scope, or a false positive
          // from a method name added by AddSymbolTo (492dc33). Try forward search
          // first; if it fails, fall through to the backwards search below.
          parentCodeIdx = static_cast<ssize_t>(foundCodeIndex);
          for (size_t c = static_cast<size_t>(parentCodeIdx) + 1; c < codes().size(); ++c) {
            if (codes()[c].name == actualClassName && codes()[c].type == CodeClass) {
              classCodeIdx = static_cast<ssize_t>(c);
              break;
            }
          }
        }
        if (classCodeIdx == -1) {
          // Top-level class (or nested class whose symbol was shadowed by a
          // method name) -- search backwards for most recently compiled class.
          for (size_t c = codes().size(); c > 0; --c) {
            if (codes()[c - 1].name == actualClassName && codes()[c - 1].type == CodeClass) {
              classCodeIdx = static_cast<ssize_t>(c - 1);
              break;
            }
          }
        }
        if (classCodeIdx == -1) {
          ReportError(parser_->filename(), lineno, expr->columnStart, callColLen,
                      "class '" + actualClassName + "' code not found");
          exit(EXIT_FAILURE);
        }
        const auto &classCode = codes()[classCodeIdx];
        const auto &classSymbols = symbolPool(classCodeIdx);

        // Find nested class symbols in this class (for the class being instantiated)
        std::vector<std::string> nestedClassNamesInThisClass;
        const std::string classNameForLookup = codes()[classCodeIdx].name;

        // Look up the ClassInfo for the class being instantiated
        auto classInfoForNestedIter = classInfos_.find(classNameForLookup);
        if (classInfoForNestedIter != classInfos_.end()) {
          nestedClassNamesInThisClass = classInfoForNestedIter->second.nestedClassNames;
        } else {
          // Class not yet stored - infer from symbol pool
          for (const auto &sym : classSymbols) {
            for (size_t c = static_cast<size_t>(classCodeIdx) + 1; c < codes().size(); ++c) {
              if (codes()[c].name == sym && codes()[c].type == CodeClass) {
                nestedClassNamesInThisClass.emplace_back(sym);
                break;
              }
            }
          }
        }

        // Build a map: attrName -> (index in argsList, or default expr)
        std::unordered_map<std::string, std::pair<bool, ExprConstPtr>> attrValueMap;
        for (size_t i = 0; i < info.attrNames.size(); ++i) {
          if (i < argsList.len) {
            attrValueMap[info.attrNames[i]] = {true, argsList.values[i]};
          } else if (info.attrDefaults[i] != nullptr) {
            attrValueMap[info.attrNames[i]] = {false, info.attrDefaults[i]};
          } else {
            // No default expression -- skip map entry; will fall through to constants check below
          }
        }

        // Push values in SYMBOL order
        size_t argsPushed = 0;
        for (size_t symIdx = 0; symIdx < classSymbols.size(); ++symIdx) {
          const auto &sym = classSymbols[symIdx];

          // Skip method names -- methods are not initializer args
          if (codes_[classCodeIdx].classMethodNames.count(sym) > 0) {
            continue;
          }

          // Check if this symbol is a nested class
          bool isNestedClass = std::find(nestedClassNamesInThisClass.begin(), nestedClassNamesInThisClass.end(), sym) !=
                               nestedClassNamesInThisClass.end();

          int seqColLen = expr->columnEnd - expr->columnStart;
          if (seqColLen < 1) {
            seqColLen = 1;
          }
          if (isNestedClass) {
            // Nested class: push placeholder (class slot will be set by bytecode execution)
            InstCall loadVoid = {.inst = Inst_LoadConst,
                                 .offset = -1,
                                 .lineno = lineno,
                                 .colStart = funcNameExpr->columnStart,
                                 .colLen = seqColLen};
            AddInstruction(loadVoid);
            ++argsPushed;
            continue;
          }

          // Regular attribute
          auto iter = attrValueMap.find(sym);
          if (iter == attrValueMap.end()) {
            // Symbol not in attrValueMap - could be an inherited attribute or nested class
            // Check if this symbol has a constant at this position
            if (symIdx < classCode.constants.size() && classCode.constants[symIdx].type != End) {
              // Inherited attribute or attribute with default - load from constants
              const auto &classConst = classCode.constants[symIdx];
              size_t currentConstIndex = constantPool(CurrentCodeIndex()).size();
              constantPool(CurrentCodeIndex()).emplace_back(classConst);
              InstCall loadConst = {.inst = Inst_LoadConst,
                                    .offset = static_cast<ssize_t>(currentConstIndex),
                                    .lineno = lineno,
                                    .colStart = funcNameExpr->columnStart,
                                    .colLen = seqColLen};
              AddInstruction(loadConst);
            } else if (ClassInitStoresToSymbol(classCode, static_cast<ssize_t>(symIdx))) {
              // Attribute has no constant default, but the class's init
              // bytecode fills it at NewObject time (non-literal inherited
              // default copied from a cross-module parent). Push a placeholder.
              InstCall loadVoid = {.inst = Inst_LoadConst,
                                   .offset = -1,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = seqColLen};
              AddInstruction(loadVoid);
            } else {
              // No default - should have been provided by user or inherited constant
              ReportError(parser_->filename(), lineno, expr->columnStart, callColLen,
                          "initializer must provide value for attribute '" + sym + "' (class '" + actualClassName +
                            "' has no default value)");
              exit(EXIT_FAILURE);
            }
          } else if (iter->second.first) {
            // User provided value - compile it
            CallExprHandler(iter->second.second);
          } else if (iter->second.second != nullptr) {
            // Has default value
            if (iter->second.second->type == ExprType_Literal) {
              // Literal default: load from class constants, add to current pool
              ssize_t attrSymIndex = static_cast<ssize_t>(symIdx);
              if (attrSymIndex < static_cast<ssize_t>(classCode.constants.size())) {
                const auto &classConst = classCode.constants[attrSymIndex];
                if (classConst.type != End) {
                  // Add this constant to current pool and use its index
                  size_t currentConstIndex = constantPool(CurrentCodeIndex()).size();
                  constantPool(CurrentCodeIndex()).emplace_back(classConst);
                  InstCall loadConst = {.inst = Inst_LoadConst,
                                        .offset = static_cast<ssize_t>(currentConstIndex),
                                        .lineno = lineno,
                                        .colStart = funcNameExpr->columnStart,
                                        .colLen = seqColLen};
                  AddInstruction(loadConst);
                } else {
                  // Placeholder - load void
                  InstCall loadVoid = {.inst = Inst_LoadConst,
                                       .offset = -1,
                                       .lineno = lineno,
                                       .colStart = funcNameExpr->columnStart,
                                       .colLen = seqColLen};
                  AddInstruction(loadVoid);
                }
              } else {
                // Class constants not built yet -- the class is still being
                // compiled (self-construction from a member method). Compile
                // the literal default expression directly, matching what the
                // named-initializer path does for literal defaults.
                CallExprHandler(iter->second.second);
              }
            } else {
              // Non-literal default: push placeholder (will be filled by class bytecode execution)
              InstCall loadVoid = {.inst = Inst_LoadConst,
                                   .offset = -1,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = seqColLen};
              AddInstruction(loadVoid);
            }
          }
          // attrValueMap entries are either {true, arg} or {false, non-null
          // default} (see the map construction above), so no further case exists.

          ++argsPushed;
        }

        int seqColLen = expr->columnEnd - expr->columnStart;
        if (seqColLen < 1) {
          seqColLen = 1;
        }
        InstCall newObj = {.inst = Inst_NewObject,
                           .offset = static_cast<ssize_t>(argsPushed),
                           .lineno = expr->lineStart,
                           .colStart = expr->columnStart,
                           .colLen = seqColLen};
        AddInstruction(newObj);
        LOG_D << "Sequential initializer: " << funcName << " (class " << actualClassName << ") with " << argsList.len
              << " args, " << argsPushed << " total symbols";
        return true;
      }
    }

    // Not a class or alias - check local and global function calls
    // But skip symbols that were added for outer scope access (they're not local vars)
    if (localIndex != -1 && !IsOuterScopeSymbol(funcName)) {
      int callColLen = expr->columnEnd - expr->columnStart;
      if (callColLen < 1) {
        callColLen = 1;
      }
      InstType loadInst = UseDictAccess() ? Inst_LoadName : Inst_LoadLocal;
      InstCall loadFunc = {.inst = loadInst,
                           .offset = localIndex,
                           .lineno = lineno,
                           .colStart = funcNameExpr->columnStart,
                           .colLen = callColLen};
      AddInstruction(loadFunc);

      if (!hasKeywordArgs) {
        // No keyword args - standard positional call
        const auto &argsList = expr->expr.Call.list->expr.List;
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }
        InstCall call = {.inst = Inst_DoCall,
                         .offset = static_cast<ssize_t>(argsList.len),
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
        LOG_D << "Call local function: " << funcName << " with " << argsList.len << " args, inst: " << loadInst;
      } else {
        // Has keyword args - use DoCallKw (dynamic target, cannot de-kwargs at compile time)
        EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
        ssize_t packedOffset =
          (static_cast<ssize_t>(positionalArgs.size()) << 20) | static_cast<ssize_t>(keywordPairs.size());
        InstCall call = {.inst = Inst_DoCallKw,
                         .offset = packedOffset,
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
        LOG_D << "Call local function (kw): " << funcName << " with " << positionalArgs.size() << " pos args, "
              << keywordPairs.size() << " kw args, inst: " << loadInst;
      }
      return true;
    }

    // (4) Implicit this.method() call via pre-built class member sets.
    // Priority after local functions (3), before global functions (5).
    // Uses O(1) set lookup instead of scanning codes_.
    if (CurrentCode().type == CodeFunction) {
      size_t classIdx = CurrentCode().parentClassCodeIndex;
      if (classIdx > 0 && classIdx < codes_.size() && codes_[classIdx].type == CodeClass &&
          (codes_[classIdx].classMethodNames.count(funcName) || codes_[classIdx].classAttrNames.count(funcName))) {
        ssize_t thisIndex = FindSymbolIndex("this");
        if (thisIndex != -1) {
          int callColLen = expr->columnEnd - expr->columnStart;
          if (callColLen < 1) {
            callColLen = 1;
          }

          // Load 'this' object
          InstCall loadThis = {.inst = Inst_LoadLocal,
                               .offset = thisIndex,
                               .lineno = lineno,
                               .colStart = funcNameExpr->columnStart,
                               .colLen = callColLen};
          AddInstruction(loadThis);

          // Get method name index for CallMethodImm encoding
          ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
          Constant methodConst;
          methodConst.type = ConstType_str;
          methodConst.value.str = funcName.c_str();
          constantPool(CurrentCodeIndex()).emplace_back(methodConst);

          if (!hasKeywordArgs) {
            // No keyword args - push arguments and CallMethod
            const auto &argsList = expr->expr.Call.list->expr.List;
            for (size_t i = 0; i < argsList.len; ++i) {
              CallExprHandler(argsList.values[i]);
            }
            InstCall callMethod = {.inst = Inst_CallMethodImm,
                                   .offset = (static_cast<ssize_t>(argsList.len) << 24) | methodNameIndex,
                                   .lineno = expr->lineStart,
                                   .colStart = expr->columnStart,
                                   .colLen = callColLen};
            AddInstruction(callMethod);
            LOG_D << "Call method (implicit this): " << funcName << " with " << argsList.len << " args";
          } else {
            // Has keyword args - try de-kwargs if method code index is known
            auto methodIter = codes_[classIdx].methodTable.find(funcName);
            if (methodIter != codes_[classIdx].methodTable.end()) {
              // Known method - de-kwargs: reorder keyword args by parameter order
              size_t totalArgs = DeKwargsAndEmitArgs(methodIter->second, 1, positionalArgs, keywordPairs, funcName,
                                                     lineno, funcNameExpr->columnStart, callColLen);
              InstCall callMethod = {.inst = Inst_CallMethodImm,
                                     .offset = (static_cast<ssize_t>(totalArgs) << 24) | methodNameIndex,
                                     .lineno = expr->lineStart,
                                     .colStart = expr->columnStart,
                                     .colLen = callColLen};
              AddInstruction(callMethod);
              LOG_D << "Call method (implicit this, de-kwargs): " << funcName << " with " << totalArgs
                    << " reordered args";
            } else {
              // Method code index not known - use CallMethodKw for runtime resolution
              InstCall loadMethodName = {.inst = Inst_LoadConst,
                                         .offset = methodNameIndex,
                                         .lineno = lineno,
                                         .colStart = funcNameExpr->columnStart,
                                         .colLen = callColLen};
              AddInstruction(loadMethodName);
              EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
              ssize_t packedOffset =
                (static_cast<ssize_t>(positionalArgs.size()) << 20) | static_cast<ssize_t>(keywordPairs.size());
              InstCall callMethod = {.inst = Inst_CallMethodKw,
                                     .offset = packedOffset,
                                     .lineno = expr->lineStart,
                                     .colStart = expr->columnStart,
                                     .colLen = callColLen};
              AddInstruction(callMethod);
              LOG_D << "Call method (implicit this, kw): " << funcName << " with " << positionalArgs.size()
                    << " pos args, " << keywordPairs.size() << " kw args";
            }
          }
          return true;
        }
      }
    }

    // Recursive self-call optimization (fast path for non-method functions).
    // Performance: avoids LoadGlobal + DoCall slot indirection by using
    // CallDirect (direct jump to code index). Only applies when the
    // function calls itself by name (e.g., fibonacci(n-1)).
    // For class methods, recursive calls are already handled by (4) above.
    // Skip this optimization if keyword args are present (de-kwargs needed).
    if (CurrentCode().type == CodeFunction && funcName == CurrentCode().name && localIndex == -1 && !hasKeywordArgs) {
      const auto &argsList = expr->expr.Call.list->expr.List;
      if (argsList.len == 1 && argsList.values[0]->type == ExprType_Binary &&
          argsList.values[0]->expr.Binary.op == OpId_Sub &&
          argsList.values[0]->expr.Binary.left->type == ExprType_Name &&
          argsList.values[0]->expr.Binary.right->type == ExprType_Literal) {
        const auto &leftName = *argsList.values[0]->expr.Binary.left->expr.Name.identifier;
        const auto argLocalIndex = FindSymbolIndex(leftName);
        const auto &literal = argsList.values[0]->expr.Binary.right->expr.Literal;
        const auto constKind = static_cast<ConstType>(literal.kind);
        if (argLocalIndex >= 0 && argLocalIndex <= 0xFFFF &&
            (constKind == ConstType_int || constKind == ConstType_float)) {
          const auto &constValue = *literal.value;
          auto constIndex = FindConstantIndex(constValue, constKind);
          if (constIndex == -1) {
            constIndex = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size());
            Constant cons = {.type = static_cast<ConstType>(constKind)};
            if (constKind == ConstType_int) {
              cons.value.int_ = ParseIntLiteralOrDie(constValue, parser_->filename(), argsList.values[0]->lineStart,
                                                     argsList.values[0]->columnStart, 1);
            } else {
              cons.value.float_ = ParseFloatLiteralOrDie(constValue, parser_->filename(), argsList.values[0]->lineStart,
                                                         argsList.values[0]->columnStart, 1);
            }
            constantPool(CurrentCodeIndex()).emplace_back(cons);
          }
          if (constIndex <= 0xFFFF && CurrentCodeIndex() <= 0xFFFFFFFFULL) {
            const auto packedOffset = (static_cast<ssize_t>(CurrentCodeIndex()) << 32) |
                                      (static_cast<ssize_t>(argLocalIndex) << 16) | static_cast<ssize_t>(constIndex);
            int callColLen = expr->columnEnd - expr->columnStart;
            if (callColLen < 1) {
              callColLen = 1;
            }
            InstCall call = {.inst = Inst_CallDirectLocalConstSub,
                             .offset = packedOffset,
                             .lineno = expr->lineStart,
                             .colStart = funcNameExpr->columnStart,
                             .colLen = callColLen};
            AddInstruction(call);
            LOG_D << "Call direct self function with local-const arg: " << funcName;
            return true;
          }
        }
      }
      for (size_t i = 0; i < argsList.len; ++i) {
        CallExprHandler(argsList.values[i]);
      }
      const auto packedOffset = (static_cast<ssize_t>(CurrentCodeIndex()) << 32) | static_cast<ssize_t>(argsList.len);
      int callColLen = expr->columnEnd - expr->columnStart;
      if (callColLen < 1) {
        callColLen = 1;
      }
      InstCall call = {.inst = Inst_CallDirect,
                       .offset = packedOffset,
                       .lineno = expr->lineStart,
                       .colStart = expr->columnStart,
                       .colLen = callColLen};
      AddInstruction(call);
      LOG_D << "Call direct self function: " << funcName << " with " << argsList.len << " args";
      return true;
    }

    // Parent-function locals shadow module globals for calls too (LEGB, the
    // same rule CompileName's read path implements): a name found in an
    // enclosing function's pool is captured as an upvalue when it is a real
    // local of that scope. Without this, a module symbol of the same name -
    // including the phantom entry registered by the undefined-call fallback
    // below - silently wins over the enclosing binding. Pool entries that
    // are not real locals (attribute-name strings added for this.attr
    // compilation) fall through to the module lookup: capturing one would
    // read an unwritten frame slot (same guard as CompileName's capture).
    if (scopeChainIndex != -1 && depth > 0 && codes_[foundCodeIndex].localDeclNames.count(funcName) > 0) {
      ssize_t upvalIndex = UpvalueIndexForName(funcName);
      PropagateFreeVar(funcName, depth);
      int callColLen = expr->columnEnd - expr->columnStart;
      if (callColLen < 1) {
        callColLen = 1;
      }
      InstCall loadFunc = {.inst = Inst_LoadUpvalue,
                           .offset = upvalIndex,
                           .lineno = lineno,
                           .colStart = funcNameExpr->columnStart,
                           .colLen = callColLen};
      AddInstruction(loadFunc);

      if (!hasKeywordArgs) {
        const auto &argsList = expr->expr.Call.list->expr.List;
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }
        InstCall call = {.inst = Inst_DoCall,
                         .offset = static_cast<ssize_t>(argsList.len),
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
        LOG_D << "Call function from outer scope: " << funcName << " with " << argsList.len << " args (depth " << depth
              << ")";
      } else {
        EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
        ssize_t packedOffset =
          (static_cast<ssize_t>(positionalArgs.size()) << 20) | static_cast<ssize_t>(keywordPairs.size());
        InstCall call = {.inst = Inst_DoCallKw,
                         .offset = packedOffset,
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
        LOG_D << "Call function from outer scope (kw): " << funcName << " with " << positionalArgs.size()
              << " pos args, " << keywordPairs.size() << " kw args (depth " << depth << ")";
      }
      return true;
    }

    if (index != -1) {
      // This is a function - generate DoCall (classes and aliases already handled above)
      auto funcIter = funcNameToCodeIndex_.find(funcName);
      if (funcIter != funcNameToCodeIndex_.end()) {
        // Known function: use CallDirect (avoids LoadGlobal + slot indirection)
        const auto codeIndex = funcIter->second;
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        if (!hasKeywordArgs) {
          // No keyword args - push positional args directly
          const auto &argsList = expr->expr.Call.list->expr.List;
          for (size_t i = 0; i < argsList.len; ++i) {
            CallExprHandler(argsList.values[i]);
          }
          const auto packedOffset = (static_cast<ssize_t>(codeIndex) << 32) | static_cast<ssize_t>(argsList.len);
          InstCall call = {.inst = Inst_CallDirect,
                           .offset = packedOffset,
                           .lineno = expr->lineStart,
                           .colStart = expr->columnStart,
                           .colLen = callColLen};
          AddInstruction(call);
          LOG_D << "Call direct function: " << funcName << " (code " << codeIndex << ") with " << argsList.len
                << " args";
        } else {
          // Has keyword args - de-kwargs: reorder to match target parameter order
          size_t totalArgs = DeKwargsAndEmitArgs(codeIndex, 0, positionalArgs, keywordPairs, funcName, lineno,
                                                 funcNameExpr->columnStart, callColLen);
          const auto packedOffset = (static_cast<ssize_t>(codeIndex) << 32) | static_cast<ssize_t>(totalArgs);
          InstCall call = {.inst = Inst_CallDirect,
                           .offset = packedOffset,
                           .lineno = expr->lineStart,
                           .colStart = expr->columnStart,
                           .colLen = callColLen};
          AddInstruction(call);
          LOG_D << "Call direct function (de-kwargs): " << funcName << " (code " << codeIndex << ") with " << totalArgs
                << " reordered args";
        }
      } else {
        // Unknown function: use LoadGlobal + DoCall
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        InstCall loadFunc = {.inst = Inst_LoadGlobal,
                             .offset = index,
                             .lineno = lineno,
                             .colStart = funcNameExpr->columnStart,
                             .colLen = callColLen};
        AddInstruction(loadFunc);
        if (!hasKeywordArgs) {
          const auto &argsList = expr->expr.Call.list->expr.List;
          for (size_t i = 0; i < argsList.len; ++i) {
            CallExprHandler(argsList.values[i]);
          }
          InstCall call = {.inst = Inst_DoCall,
                           .offset = static_cast<ssize_t>(argsList.len),
                           .lineno = expr->lineStart,
                           .colStart = expr->columnStart,
                           .colLen = callColLen};
          AddInstruction(call);
          LOG_D << "Call function: " << funcName << " with " << argsList.len << " args";
        } else {
          // Has keyword args - use DoCallKw (dynamic target)
          EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
          ssize_t packedOffset =
            (static_cast<ssize_t>(positionalArgs.size()) << 20) | static_cast<ssize_t>(keywordPairs.size());
          InstCall call = {.inst = Inst_DoCallKw,
                           .offset = packedOffset,
                           .lineno = expr->lineStart,
                           .colStart = expr->columnStart,
                           .colLen = callColLen};
          AddInstruction(call);
          LOG_D << "Call function (kw): " << funcName << " with " << positionalArgs.size() << " pos args, "
                << keywordPairs.size() << " kw args";
        }
      }
      return true;
    } else {  // Call undefined function (or a non-real-local scope-chain hit:
              // the module lookup below keeps the legacy behavior for those)
      // Last-resort dynamic dispatch inside class methods (spec 7.5.7):
      // a bare callee that no scope binds must still reach the instance
      // method table -- a multi-inheritance sibling-branch method is
      // statically invisible to the enclosing class but present on the
      // runtime instance. The name is NOT in moduleTopLevelNames_ (no
      // module binding exists, now or later in the file), so the legacy
      // LoadGlobal below would NameError at runtime; dispatch through
      // `this` instead and let the instance method table decide.
      if (CurrentCode().type == CodeFunction && moduleTopLevelNames_.count(funcName) == 0) {
        ssize_t dynThisIndex = FindSymbolIndex("this");
        if (dynThisIndex != -1) {
          int callColLen = expr->columnEnd - expr->columnStart;
          if (callColLen < 1) {
            callColLen = 1;
          }
          InstCall loadThis = {.inst = Inst_LoadLocal,
                               .offset = dynThisIndex,
                               .lineno = lineno,
                               .colStart = funcNameExpr->columnStart,
                               .colLen = callColLen};
          AddInstruction(loadThis);
          ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
          Constant methodConst;
          methodConst.type = ConstType_str;
          methodConst.value.str = funcName.c_str();
          constantPool(CurrentCodeIndex()).emplace_back(methodConst);
          if (!hasKeywordArgs) {
            const auto &argsList = expr->expr.Call.list->expr.List;
            for (size_t i = 0; i < argsList.len; ++i) {
              CallExprHandler(argsList.values[i]);
            }
            InstCall callMethod = {.inst = Inst_CallMethodImm,
                                   .offset = (static_cast<ssize_t>(argsList.len) << 24) | methodNameIndex,
                                   .lineno = expr->lineStart,
                                   .colStart = expr->columnStart,
                                   .colLen = callColLen};
            AddInstruction(callMethod);
            LOG_D << "Call method (dynamic sibling dispatch): " << funcName << " with " << argsList.len << " args";
          } else {
            InstCall loadMethodName = {.inst = Inst_LoadConst,
                                       .offset = methodNameIndex,
                                       .lineno = lineno,
                                       .colStart = funcNameExpr->columnStart,
                                       .colLen = callColLen};
            AddInstruction(loadMethodName);
            EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
            ssize_t packedOffset =
              (static_cast<ssize_t>(positionalArgs.size()) << 20) | static_cast<ssize_t>(keywordPairs.size());
            InstCall callMethod = {.inst = Inst_CallMethodKw,
                                   .offset = packedOffset,
                                   .lineno = expr->lineStart,
                                   .colStart = expr->columnStart,
                                   .colLen = callColLen};
            AddInstruction(callMethod);
            LOG_D << "Call method (dynamic sibling dispatch, kw): " << funcName;
          }
          return true;
        }
      }
      int callColLen = expr->columnEnd - expr->columnStart;
      if (callColLen < 1) {
        callColLen = 1;
      }
      InstCall loadFunc = {.inst = Inst_LoadGlobal,
                           .offset = (index == -1 ? static_cast<ssize_t>(symbolPool(0).size()) : index),
                           .lineno = lineno,
                           .colStart = funcNameExpr->columnStart,
                           .colLen = callColLen};
      if (index == -1) {  // Not used before.
        AddGlobalSymbol(funcName);
      }
      LOG_D << "function name: " << funcName << ", index: " << loadFunc.offset;
      AddInstruction(loadFunc);

      if (hasKeywordArgs) {
        EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
        ssize_t packedOffset =
          (static_cast<ssize_t>(positionalArgs.size()) << 20) | static_cast<ssize_t>(keywordPairs.size());
        InstCall call = {.inst = Inst_DoCallKw,
                         .offset = packedOffset,
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
      } else {
        const auto &argsList = expr->expr.Call.list->expr.List;
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }
        InstCall call = {.inst = Inst_DoCall,
                         .offset = static_cast<ssize_t>(argsList.len),  // Set arguments size as offset.
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
      }
      return true;
    }
  }
  CallExprHandler(funcNameExpr);
  const auto &argsList = expr->expr.Call.list->expr.List;
  std::vector<ExprConstPtr> callablePosArgs;
  std::vector<std::pair<std::string, ExprConstPtr>> callableKwPairs;
  bool callableHasKw = false;
  for (size_t i = 0; i < argsList.len; ++i) {
    if (IsKeywordArgPair(argsList.values[i])) {
      callableKwPairs.emplace_back(GetKeywordArgName(argsList.values[i]), GetKeywordArgValue(argsList.values[i]));
    } else {
      callablePosArgs.emplace_back(argsList.values[i]);
    }
  }
  callableHasKw = !callableKwPairs.empty();
  int callColLen = expr->columnEnd - expr->columnStart;
  if (callColLen < 1) {
    callColLen = 1;
  }
  if (callableHasKw) {
    EmitKeywordArgs(callablePosArgs, callableKwPairs, expr->lineStart, expr->columnStart, callColLen);
    ssize_t packedOffset =
      (static_cast<ssize_t>(callablePosArgs.size()) << 20) | static_cast<ssize_t>(callableKwPairs.size());
    InstCall call = {.inst = Inst_DoCallKw,
                     .offset = packedOffset,
                     .lineno = expr->lineStart,
                     .colStart = expr->columnStart,
                     .colLen = callColLen};
    AddInstruction(call);
    LOG_D << "Call callable expression (kw) with " << callablePosArgs.size() << " pos + " << callableKwPairs.size()
          << " kw pairs";
  } else {
    for (size_t i = 0; i < argsList.len; ++i) {
      CallExprHandler(argsList.values[i]);
    }
    InstCall call = {.inst = Inst_DoCall,
                     .offset = static_cast<ssize_t>(argsList.len),
                     .lineno = expr->lineStart,
                     .colStart = expr->columnStart,
                     .colLen = callColLen};
    AddInstruction(call);
    LOG_D << "Call callable expression with " << argsList.len << " args";
  }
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
      PropagateFreeVar(name, depth);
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
    bool phantomModuleRef = CurrentCode().type == CodeFunction &&
                            CurrentCode().localDeclNames.count(name) == 0 &&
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
          // bare reads (spec 5.2.2): a for-in element binding, a declared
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
      // scope (e.g. `sum = sum + n` shadowing the builtin sum(), or `import
      // x/input` binding the name `input`), use LoadLocal so the user's bound
      // value is loaded instead of the intrinsic slot.
      if (CurrentCode().type == CodeModule && localIndex >= 0 && localIndex < intrinsicSize_ &&
          moduleScopeShadowedIntrinsics_.find(localIndex) == moduleScopeShadowedIntrinsics_.end()) {
        if (name == "recover" && finallyBodyDepth_ == 0) {
          // SPEC 13.6.1: recover() consumes (or misses) an in-flight panic -
          // outside a finally block the call is a silent programming error,
          // rejected here instead of returning a misleading void at runtime.
          ReportError(parser_->filename(), lineno, expr->columnStart,
                      "recover() is only allowed inside a finally block (SPEC 13.6.1)");
          exit(EXIT_FAILURE);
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

  // Check if name is a class member (implicit this.xxx) via O(1) set lookup.
  // Priority: local vars (above) > class members > scope chain > globals.
  if (CurrentCode().type == CodeFunction) {
    size_t classIdx = CurrentCode().parentClassCodeIndex;
    if (classIdx > 0 && classIdx < codes_.size() && codes_[classIdx].type == CodeClass &&
        (codes_[classIdx].classMethodNames.count(name) || codes_[classIdx].classAttrNames.count(name))) {
      ssize_t thisIndex = FindSymbolIndex("this");
      if (thisIndex != -1) {
        InstCall loadThis = {.inst = Inst_LoadLocal,
                             .offset = thisIndex,
                             .lineno = lineno,
                             .colStart = expr->columnStart,
                             .colLen = nameColLen};
        AddInstruction(loadThis);
        ssize_t attrIndex = AddSymbol(name);
        // Record flat attr index (classIdx already resolved above)
        {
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

  if (scopeIndex != -1 && depth > 0) {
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
        PropagateFreeVar("this", thisDepth);

        InstCall loadThis = {.inst = Inst_LoadUpvalue,
                             .offset = thisUpvalIndex,
                             .lineno = lineno,
                             .colStart = expr->columnStart,
                             .colLen = nameColLen};
        AddInstruction(loadThis);

        ssize_t attrIndex = AddSymbol(name);
        {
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
    // LoadAttr"). Bare attribute names resolve through the captured `this`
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
        PropagateFreeVar("this", thisDepth);

        InstCall loadThis = {.inst = Inst_LoadUpvalue,
                             .offset = thisUpvalIndex,
                             .lineno = lineno,
                             .colStart = expr->columnStart,
                             .colLen = nameColLen};
        AddInstruction(loadThis);

        ssize_t attrIndex = AddSymbol(name);
        {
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
      PropagateFreeVar(name, depth);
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

  // Then try global symbol pool (module level)
  auto globalIndex = FindGlobalSymbolIndex(name);
  if (globalIndex != -1) {
    // If this name is a known intrinsic, emit LoadIntrin so bare references
    // like isinstance(42, int) push the intrinsic type descriptor instead of
    // loading an uninitialized global variable.
    //
    // EXCEPTION: when the user has assigned or imported this name in module
    // scope (e.g. `sum = sum + n` shadowing the builtin sum(), or `import
    // x/input` binding the name `input`), use LoadGlobal so the user's bound
    // value is loaded instead of the intrinsic slot.
    if (globalIndex >= 0 && globalIndex < intrinsicSize_ &&
        moduleScopeShadowedIntrinsics_.find(globalIndex) == moduleScopeShadowedIntrinsics_.end()) {
      if (name == "recover" && finallyBodyDepth_ == 0) {
        // SPEC 13.6.1: recover() consumes (or misses) an in-flight panic -
        // outside a finally block the call is a silent programming error,
        // rejected here instead of returning a misleading void at runtime.
        ReportError(parser_->filename(), lineno, expr->columnStart,
                    "recover() is only allowed inside a finally block (SPEC 13.6.1)");
        exit(EXIT_FAILURE);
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
    Inst loadInst = UseDictAccess() ? Inst_LoadName : Inst_LoadGlobal;
    InstCall load = {
      .inst = loadInst, .offset = globalIndex, .lineno = lineno, .colStart = expr->columnStart, .colLen = nameColLen};
    LOG_D << "name: " << name << ", global index: " << load.offset;
    AddInstruction(load);
    MarkOuterNameRead(name);
    return true;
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

void Compiler::Init() {
  InitCompileHandlers();
  // AL_COMPILE_DEPTH: expression-compile recursion limit (see
  // kDefaultMaxExprDepth above); shared strict env resolver, typo-tolerant.
  maxExprDepth_ = static_cast<int>(ResolveEnvLimit("AL_COMPILE_DEPTH", kDefaultMaxExprDepth));
  codes_.reserve(256);
  codeStack_.emplace(codes_.size());
  outerScopeSymbolVec_.emplace_back();
  outerScopeSymbolIndex_.emplace_back();
  outerNamesReadStack_.emplace_back();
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

void Compiler::InitIntrinsicSymbols() {
  // Preset intrinsic symbols in global symbol pool for
  // bool/int/float/str/fstr/tensor, and so on.
  // Must match enum order in intrinsic.h (generated from literal_type.list + print)
  AddGlobalSymbol(lexer::ToStr(LiteralId_bool));
  AddGlobalSymbol(lexer::ToStr(LiteralId_int));
  AddGlobalSymbol(lexer::ToStr(LiteralId_float));
  AddGlobalSymbol(lexer::ToStr(LiteralId_str));
  AddGlobalSymbol(lexer::ToStr(LiteralId_fstr));
  AddGlobalSymbol(lexer::ToStr(LiteralId_bytes));
  AddGlobalSymbol(lexer::ToStr(LiteralId_list));
  AddGlobalSymbol(lexer::ToStr(LiteralId_set));
  AddGlobalSymbol(lexer::ToStr(LiteralId_dict));
  AddGlobalSymbol(lexer::ToStr(LiteralId_tensor));
  AddGlobalSymbol(lexer::ToStr(LiteralId_void));
  AddGlobalSymbol("print");
  AddGlobalSymbol("assert");
  AddGlobalSymbol("eval");
  AddGlobalSymbol("exec");
  AddGlobalSymbol("readLine");
  AddGlobalSymbol("type");
  AddGlobalSymbol("len");
  AddGlobalSymbol("range");
  AddGlobalSymbol("chr");
  AddGlobalSymbol("ord");
  AddGlobalSymbol("abs");
  AddGlobalSymbol("min");
  AddGlobalSymbol("max");
  AddGlobalSymbol("exit");
  AddGlobalSymbol("registerExitHandler");
  AddGlobalSymbol("input");
  AddGlobalSymbol("feedInput");
  AddGlobalSymbol("setRawMode");
  AddGlobalSymbol("readRaw");
  AddGlobalSymbol("waitGroup");
  AddGlobalSymbol("waitAll");
  AddGlobalSymbol("waitAny");
  AddGlobalSymbol("channel");
  AddGlobalSymbol("channelSelect");
  AddGlobalSymbol("panic");
  AddGlobalSymbol("recover");
  AddGlobalSymbol("mutex");
  AddGlobalSymbol("atomic");
  AddGlobalSymbol("coScope");
  AddGlobalSymbol("coroutines");
  AddGlobalSymbol("println");
  AddGlobalSymbol("eprint");
  AddGlobalSymbol("repr");
  AddGlobalSymbol("isinstance");
  AddGlobalSymbol("hasattr");
  AddGlobalSymbol("getattr");
  AddGlobalSymbol("setattr");
  AddGlobalSymbol("delattr");
  AddGlobalSymbol("hash");
  AddGlobalSymbol("id");
  AddGlobalSymbol("hex");
  AddGlobalSymbol("oct");
  AddGlobalSymbol("bin");
  AddGlobalSymbol("sorted");
  AddGlobalSymbol("reversed");
  AddGlobalSymbol("enumerate");
  AddGlobalSymbol("zip");
  AddGlobalSymbol("map");
  AddGlobalSymbol("filter");
  AddGlobalSymbol("sum");
  AddGlobalSymbol("iter");
  AddGlobalSymbol("next");
  AddGlobalSymbol("callable");
  AddGlobalSymbol("dir");
  AddGlobalSymbol("vars");
  // "open" stays in the pool as an index placeholder: InstLoadIntrin
  // switches on the symbol offset with the IntrinsicType enum, so removing
  // it would shift every later builtin. The call dispatch rejects it with
  // a guiding error (SPEC sec.12.3: file access lives in fs.open).
  AddGlobalSymbol("open");
  AddGlobalSymbol("format");
  AddGlobalSymbol("any");
  AddGlobalSymbol("all");
  intrinsicSize_ = symbolPool(0).size();
}

bool Compiler::CompileKwPair(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_KwPair) {
    return false;
  }
  // KwPair nodes should only appear inside argument lists, never as standalone expressions.
  // If reached here, it means a keyword arg pair was encountered outside a call context.
  ReportError(parser_->filename(), expr->lineStart, expr->columnStart,
              "keyword argument pair cannot be used as a standalone expression");
  exit(EXIT_FAILURE);
}

bool Compiler::CompileCo(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Co) {
    return false;
  }

  auto *callExpr = expr->expr.Co.call;
  if (callExpr == nullptr || callExpr->type != ExprType_Call) {
    ReportError(parser_->filename(), expr->lineStart, expr->columnStart, "'co' requires a function call");
    exit(EXIT_FAILURE);
  }

  // Keyword arguments in a co call: only the module-level-function shape can
  // resolve them statically (the callee's parameter names are known at
  // compile time). Every other shape (bare method, attribute/native call,
  // intrinsic wrapper) gets a guiding error instead of the generic
  // standalone-expression complaint the raw KwPair used to produce.
  const auto &coArgList = callExpr->expr.Call.list;
  bool coHasKwArgs = false;
  if (coArgList != nullptr && coArgList->type == ExprType_List) {
    for (size_t i = 0; i < coArgList->expr.List.len; ++i) {
      if (IsKeywordArgPair(coArgList->expr.List.values[i])) {
        coHasKwArgs = true;
        break;
      }
    }
  }

  // Method call: co obj.Method(args)
  if (callExpr->expr.Call.function->type == ExprType_Attribute) {
    const auto &attr = callExpr->expr.Call.function->expr.Attribute;
    const auto &attrName = *attr.attribute->expr.Name.identifier;
    if (coHasKwArgs) {
      ReportError(parser_->filename(), callExpr->lineStart, callExpr->columnStart,
                  "keyword arguments in a co call require a module-level function; '" + attrName +
                    "' is a method or module call");
      exit(EXIT_FAILURE);
    }

    // Native-module function call: co http.get(...) / co http.serve(...).
    // The callee is a SlotNativeFunc, which InstCo cannot start as a bytecode
    // coroutine; wrap it in a synthetic bytecode function that receives the
    // namespace object as a hidden first argument, loads the function
    // attribute and calls it. Same shape as the intrinsic wrapper (__co_intr_*)
    // so CoroBlock/retryPc work.
    if (attr.entity->type == ExprType_Name) {
      const auto &entityName = *attr.entity->expr.Name.identifier;
      auto nativeIter = nativeNamespaceImports_.find(entityName);
      if (nativeIter != nativeNamespaceImports_.end()) {
        int argc = 0;
        if (callExpr->expr.Call.list != nullptr) {
          if (callExpr->expr.Call.list->type == ExprType_List) {
            argc = static_cast<int>(callExpr->expr.Call.list->expr.List.len);
          } else {
            argc = 1;
          }
        }
        int colLen = callExpr->columnEnd - callExpr->columnStart;
        if (colLen < 1) {
          colLen = 1;
        }

        std::string wrapperName = "__co_mod_" + entityName + "_" + attrName + "_" + std::to_string(codes_.size());

        // Wrapper signature: (ns, arg0..argN-1). The namespace object is
        // passed as an explicit hidden first argument by the caller below
        // (attr.entity resolves through the normal expression path in the
        // enclosing scope), so the wrapper never needs to resolve a module
        // global at coroutine runtime.
        Code wrapperCode;
        wrapperCode.type = CodeFunction;
        wrapperCode.name = wrapperName;
        wrapperCode.sourceFile = filename_;
        wrapperCode.symbols.push_back("__co_mod_ns");
        wrapperCode.argNames.push_back("__co_mod_ns");
        for (int i = 0; i < argc; ++i) {
          std::string argName = "__co_mod_arg" + std::to_string(i);
          wrapperCode.symbols.push_back(argName);
          wrapperCode.argNames.push_back(argName);
        }
        // Attr name must live in wrapperCode.symbols so InstLoadAttr's
        // LocalSyms() offset resolves within this code entry.
        wrapperCode.symbols.push_back(attrName);
        const size_t attrSymOffset = static_cast<size_t>(argc) + 1;

        // LoadLocal 0: push namespace object
        wrapperCode.insts.push_back({.inst = Inst_LoadLocal,
                                     .offset = 0,
                                     .lineno = callExpr->lineStart,
                                     .colStart = callExpr->columnStart,
                                     .colLen = colLen});
        // LoadAttr <attrName>: push the native function
        wrapperCode.insts.push_back({.inst = Inst_LoadAttr,
                                     .offset = static_cast<ssize_t>(attrSymOffset),
                                     .lineno = callExpr->lineStart,
                                     .colStart = callExpr->columnStart,
                                     .colLen = colLen});
        // Load each arg (offset 1..N)
        for (int i = 0; i < argc; ++i) {
          wrapperCode.insts.push_back({.inst = Inst_LoadLocal,
                                       .offset = static_cast<ssize_t>(i + 1),
                                       .lineno = callExpr->lineStart,
                                       .colStart = callExpr->columnStart,
                                       .colLen = colLen});
        }
        wrapperCode.insts.push_back({.inst = Inst_DoCall,
                                     .offset = argc,
                                     .lineno = callExpr->lineStart,
                                     .colStart = callExpr->columnStart,
                                     .colLen = colLen});
        wrapperCode.insts.push_back({.inst = Inst_ReturnVal,
                                     .offset = 0,
                                     .lineno = callExpr->lineStart,
                                     .colStart = callExpr->columnStart,
                                     .colLen = colLen});

        size_t wrapperCodeIndex = codes_.size();
        AddInstruction({.inst = Inst_DefineFunc,
                        .offset = static_cast<ssize_t>(wrapperCodeIndex),
                        .lineno = callExpr->lineStart,
                        .colStart = callExpr->columnStart,
                        .colLen = colLen});
        codes_.emplace_back(std::move(wrapperCode));
        funcNameToCodeIndex_[wrapperName] = codes_.size() - 1;
        LOG_D << "Generated native-module coroutine wrapper: " << wrapperName;

        // Push namespace object, then args: stack = [func, ns, arg0..argN-1].
        CallExprHandler(attr.entity);
        if (callExpr->expr.Call.list != nullptr) {
          if (callExpr->expr.Call.list->type == ExprType_List) {
            for (size_t i = 0; i < static_cast<size_t>(argc); ++i) {
              CallExprHandler(callExpr->expr.Call.list->expr.List.values[i]);
            }
          } else {
            CallExprHandler(callExpr->expr.Call.list);
          }
        }

        // Inst_Co pops the function at offset = argc+1 (ns + N args).
        AddInstruction({.inst = Inst_Co,
                        .offset = static_cast<ssize_t>(argc + 1),
                        .lineno = callExpr->lineStart,
                        .colStart = callExpr->columnStart,
                        .colLen = colLen});
        return true;
      }
    }

    // Load the object
    CallExprHandler(attr.entity);

    // Load method name as string constant
    ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
    Constant methodConst;
    methodConst.type = ConstType_str;
    methodConst.value.str = attrName.c_str();
    constantPool(CurrentCodeIndex()).emplace_back(methodConst);
    int colLen = callExpr->columnEnd - callExpr->columnStart;
    if (colLen < 1) {
      colLen = 1;
    }
    InstCall loadMethodName = {.inst = Inst_LoadConst,
                               .offset = methodNameIndex,
                               .lineno = callExpr->lineStart,
                               .colStart = callExpr->columnStart,
                               .colLen = colLen};
    AddInstruction(loadMethodName);

    // Compile arguments
    int argc = 0;
    if (callExpr->expr.Call.list != nullptr) {
      if (callExpr->expr.Call.list->type == ExprType_List) {
        argc = static_cast<int>(callExpr->expr.Call.list->expr.List.len);
        for (size_t i = 0; i < static_cast<size_t>(argc); ++i) {
          CallExprHandler(callExpr->expr.Call.list->expr.List.values[i]);
        }
      } else {
        argc = 1;
        CallExprHandler(callExpr->expr.Call.list);
      }
    }

    // Emit Inst_Co (offset = argc, same encoding as function coroutine)
    InstCall inst = {.inst = Inst_Co,
                     .offset = static_cast<ssize_t>(argc),
                     .lineno = callExpr->lineStart,
                     .colStart = callExpr->columnStart,
                     .colLen = colLen};
    AddInstruction(inst);
    return true;
  }

  // Module-level function call: co func(args)
  // For intrinsic functions (e.g. co readLine()), generate a synthetic wrapper
  // function that calls the intrinsic, so InstCo creates a normal coroutine
  // with bytecode that can properly handle CoroBlock and retryPc.
  bool isIntrinsicCoro = false;
  if (callExpr->expr.Call.function->type == ExprType_Name) {
    const auto &funcName = *callExpr->expr.Call.function->expr.Name.identifier;
    auto symIndex = FindGlobalSymbolIndex(funcName);
    if (symIndex >= 0 && symIndex < intrinsicSize_) {
      if (coHasKwArgs) {
        ReportError(parser_->filename(), callExpr->lineStart, callExpr->columnStart,
                    "keyword arguments in a co call require a module-level function; '" + funcName +
                      "' is an intrinsic coroutine wrapper");
        exit(EXIT_FAILURE);
      }
      isIntrinsicCoro = true;

      // Count arguments
      int argc = 0;
      if (callExpr->expr.Call.list != nullptr) {
        if (callExpr->expr.Call.list->type == ExprType_List) {
          argc = static_cast<int>(callExpr->expr.Call.list->expr.List.len);
        } else {
          argc = 1;
        }
      }

      // Generate unique wrapper name
      std::string wrapperName = "__co_intr_" + funcName + "_" + std::to_string(codes_.size());

      // Create wrapper Code entry
      Code wrapperCode;
      wrapperCode.type = CodeFunction;
      wrapperCode.name = wrapperName;
      wrapperCode.sourceFile = filename_;

      // Symbols for args (so funcFrame.vars is big enough for InstCo to store args)
      for (int i = 0; i < argc; ++i) {
        std::string argName = "__co_intr_arg" + std::to_string(i);
        wrapperCode.symbols.push_back(argName);
        wrapperCode.argNames.push_back(argName);
      }

      int colLen = callExpr->columnEnd - callExpr->columnStart;
      if (colLen < 1) {
        colLen = 1;
      }

      // Bytecode: LoadIntrin <symIndex>, then for each arg: LoadLocal <i>,
      // then CallIntrin <argc>, then ReturnVal
      InstCall loadIntrin = {.inst = Inst_LoadIntrin,
                             .offset = symIndex,
                             .lineno = callExpr->lineStart,
                             .colStart = callExpr->columnStart,
                             .colLen = colLen};
      wrapperCode.insts.push_back(loadIntrin);

      for (int i = 0; i < argc; ++i) {
        InstCall loadArg = {.inst = Inst_LoadLocal,
                            .offset = i,
                            .lineno = callExpr->lineStart,
                            .colStart = callExpr->columnStart,
                            .colLen = colLen};
        wrapperCode.insts.push_back(loadArg);
      }

      InstCall callIntrin = {.inst = Inst_CallIntrin,
                             .offset = argc,
                             .lineno = callExpr->lineStart,
                             .colStart = callExpr->columnStart,
                             .colLen = colLen};
      wrapperCode.insts.push_back(callIntrin);

      InstCall ret = {.inst = Inst_ReturnVal,
                      .offset = 0,
                      .lineno = callExpr->lineStart,
                      .colStart = callExpr->columnStart,
                      .colLen = colLen};
      wrapperCode.insts.push_back(ret);

      // Emit DefineFunc before args so the function slot is on the stack
      size_t wrapperCodeIndex = codes_.size();
      InstCall defineFunc = {.inst = Inst_DefineFunc,
                             .offset = static_cast<ssize_t>(wrapperCodeIndex),
                             .lineno = callExpr->lineStart,
                             .colStart = callExpr->columnStart,
                             .colLen = colLen};
      AddInstruction(defineFunc);

      // Add wrapper code to codes_
      codes_.emplace_back(std::move(wrapperCode));
      funcNameToCodeIndex_[wrapperName] = codes_.size() - 1;

      LOG_D << "Generated intrinsic coroutine wrapper: " << wrapperName;
    }
  }

  // Check for bare-name class method call: co methodName(args) inside another method
  // Uses the same detection logic as CompileCall's isMethodCall (methodTable scan).
  bool isBareMethodCoro = false;
  if (!isIntrinsicCoro && callExpr->expr.Call.function->type == ExprType_Name) {
    const auto &bareFuncName = *callExpr->expr.Call.function->expr.Name.identifier;
    if (CurrentCode().type == CodeFunction) {
      size_t classIdx = CurrentCode().parentClassCodeIndex;
      if (classIdx > 0 && classIdx < codes_.size() && codes_[classIdx].type == CodeClass) {
        for (size_t ci = classIdx + 1; ci < codes_.size(); ++ci) {
          if (codes_[ci].type == CodeFunction && codes_[ci].parentClassCodeIndex == classIdx) {
            const auto &fullName = codes_[ci].name;
            size_t pos = fullName.find("::");
            if (pos != std::string::npos && pos + 2 < fullName.size() && fullName.substr(pos + 2) == bareFuncName) {
              isBareMethodCoro = true;
              break;
            }
          }
        }
        if (!isBareMethodCoro) {
          isBareMethodCoro = (codes_[classIdx].methodTable.count(bareFuncName) > 0);
        }
        if (!isBareMethodCoro) {
          for (const auto &baseName : codes_[classIdx].baseClassNames) {
            for (size_t j = codes_.size(); j > 0; --j) {
              size_t ci = j - 1;
              if (codes_[ci].type == CodeClass && codes_[ci].name == baseName) {
                if (codes_[ci].methodTable.count(bareFuncName) > 0) {
                  isBareMethodCoro = true;
                  break;
                }
                for (size_t k = ci + 1; k < codes_.size(); ++k) {
                  if (codes_[k].type == CodeFunction && codes_[k].parentClassCodeIndex == ci) {
                    const auto &fullName = codes_[k].name;
                    size_t pos = fullName.find("::");
                    if (pos != std::string::npos && pos + 2 < fullName.size() &&
                        fullName.substr(pos + 2) == bareFuncName) {
                      isBareMethodCoro = true;
                      break;
                    }
                  }
                }
                if (isBareMethodCoro) {
                  break;
                }
              }
            }
            if (isBareMethodCoro) {
              break;
            }
          }
        }
      }
    }
  }

  if (isBareMethodCoro) {
    const auto &bareFuncName = *callExpr->expr.Call.function->expr.Name.identifier;
    if (coHasKwArgs) {
      ReportError(parser_->filename(), callExpr->lineStart, callExpr->columnStart,
                  "keyword arguments in a co call require a module-level function; '" + bareFuncName +
                    "' is a method call");
      exit(EXIT_FAILURE);
    }
    // Bare-name method coroutine: co methodName(args)
    // Compile as method-call pattern: LoadLocal(this) + LoadConst("methodName") + args + Inst_Co
    ssize_t thisIndex = FindSymbolIndex("this");

    int colLen = callExpr->columnEnd - callExpr->columnStart;
    if (colLen < 1) {
      colLen = 1;
    }

    // Load 'this' object
    InstCall loadThis = {.inst = Inst_LoadLocal,
                         .offset = thisIndex,
                         .lineno = callExpr->lineStart,
                         .colStart = callExpr->columnStart,
                         .colLen = colLen};
    AddInstruction(loadThis);

    // Load method name as string constant
    ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
    Constant methodConst;
    methodConst.type = ConstType_str;
    methodConst.value.str = bareFuncName.c_str();
    constantPool(CurrentCodeIndex()).emplace_back(methodConst);
    InstCall loadMethodName = {.inst = Inst_LoadConst,
                               .offset = methodNameIndex,
                               .lineno = callExpr->lineStart,
                               .colStart = callExpr->columnStart,
                               .colLen = colLen};
    AddInstruction(loadMethodName);

    // Compile arguments
    int argc = 0;
    if (callExpr->expr.Call.list != nullptr) {
      if (callExpr->expr.Call.list->type == ExprType_List) {
        argc = static_cast<int>(callExpr->expr.Call.list->expr.List.len);
        for (size_t i = 0; i < static_cast<size_t>(argc); ++i) {
          CallExprHandler(callExpr->expr.Call.list->expr.List.values[i]);
        }
      } else {
        argc = 1;
        CallExprHandler(callExpr->expr.Call.list);
      }
    }

    // Emit Inst_Co (method path -- InstCo sees SlotString and binds this)
    InstCall inst = {.inst = Inst_Co,
                     .offset = static_cast<ssize_t>(argc),
                     .lineno = callExpr->lineStart,
                     .colStart = callExpr->columnStart,
                     .colLen = colLen};
    AddInstruction(inst);
    LOG_D << "bare-name method coroutine: this." << bareFuncName;
    return true;
  }

  // Compile the function expression (pushes function reference onto stack)
  // For intrinsic coroutines, DefineFunc already pushed the wrapper function slot
  if (!isIntrinsicCoro) {
    CallExprHandler(callExpr->expr.Call.function);
  }

  // Compile arguments
  int argc = 0;
  if (coHasKwArgs) {
    // Module-level function with keyword args: resolve the callee's Code and
    // reorder statically (same contract as a plain call's de-kwargs). The
    // guards above already rejected every non-function shape, so an unknown
    // callee name here means the function is not resolvable at compile time.
    if (callExpr->expr.Call.function->type != ExprType_Name) {
      ReportError(parser_->filename(), callExpr->lineStart, callExpr->columnStart,
                  "keyword arguments in a co call require a module-level function");
      exit(EXIT_FAILURE);
    }
    const auto &funcName = *callExpr->expr.Call.function->expr.Name.identifier;
    // The static de-kwargs below validates the arguments against the
    // module-level function of this name, while InstCo starts whatever value
    // the scope chain actually resolves at runtime. When the name resolves to
    // a local/parameter binding, an enclosing scope binding, or a reassigned
    // module slot, the validated Code and the spawned callee diverge - reject
    // the shape with a guiding error (the plain-call form keeps runtime
    // dispatch and stays legal).
    size_t shadowFoundCodeIndex;
    int shadowDepth = 0;
    const auto coShadowScopeIndex = FindSymbolInScopeChain(funcName, shadowFoundCodeIndex, shadowDepth);
    if (CurrentCode().type == CodeFunction) {
      const auto coLocalIndex = FindSymbolIndex(funcName);
      if (coLocalIndex != -1 && !IsOuterScopeSymbol(funcName)) {
        ReportError(parser_->filename(), callExpr->lineStart, callExpr->columnStart,
                    "keyword arguments in a co call require a module-level function; '" + funcName +
                      "' resolves to a local or parameter binding at the call site");
        exit(EXIT_FAILURE);
      }
      if (coShadowScopeIndex != -1 && shadowDepth > 0 &&
          codes_[shadowFoundCodeIndex].localDeclNames.count(funcName) > 0) {
        ReportError(parser_->filename(), callExpr->lineStart, callExpr->columnStart,
                    "keyword arguments in a co call require a module-level function; '" + funcName +
                      "' resolves to an enclosing scope binding at the call site");
        exit(EXIT_FAILURE);
      }
    }
    if (moduleFuncRebindNames_.count(funcName) > 0) {
      ReportError(parser_->filename(), callExpr->lineStart, callExpr->columnStart,
                  "keyword arguments in a co call require a module-level function; '" + funcName +
                    "' has been reassigned at module level before this call");
      exit(EXIT_FAILURE);
    }
    auto codeIter = funcNameToCodeIndex_.find(funcName);
    if (codeIter == funcNameToCodeIndex_.end()) {
      ReportError(parser_->filename(), callExpr->lineStart, callExpr->columnStart,
                  "keyword arguments in a co call require a module-level function; '" + funcName +
                    "' is not resolvable at compile time");
      exit(EXIT_FAILURE);
    }
    std::vector<ExprConstPtr> positionalArgs;
    std::vector<std::pair<std::string, ExprConstPtr>> keywordPairs;
    for (size_t i = 0; i < coArgList->expr.List.len; ++i) {
      ExprConstPtr elem = coArgList->expr.List.values[i];
      if (IsKeywordArgPair(elem)) {
        keywordPairs.emplace_back(GetKeywordArgName(elem), GetKeywordArgValue(elem));
      } else {
        positionalArgs.push_back(elem);
      }
    }
    int lineno = callExpr->lineStart;
    int colStart = callExpr->columnStart;
    int colLen = callExpr->columnEnd - callExpr->columnStart;
    if (colLen < 1) {
      colLen = 1;
    }
    argc = static_cast<int>(DeKwargsAndEmitArgs(codeIter->second, 0, positionalArgs, keywordPairs, funcName, lineno,
                                                colStart, colLen));
    InstCall inst = {.inst = Inst_Co,
                     .offset = static_cast<ssize_t>(argc),
                     .lineno = lineno,
                     .colStart = colStart,
                     .colLen = colLen};
    AddInstruction(inst);
    return true;
  }
  if (callExpr->expr.Call.list != nullptr) {
    if (callExpr->expr.Call.list->type == ExprType_List) {
      argc = static_cast<int>(callExpr->expr.Call.list->expr.List.len);
      for (size_t i = 0; i < static_cast<size_t>(argc); ++i) {
        CallExprHandler(callExpr->expr.Call.list->expr.List.values[i]);
      }
    } else {
      argc = 1;
      CallExprHandler(callExpr->expr.Call.list);
    }
  }

  // Emit Inst_Co
  int lineno = callExpr->lineStart;
  int colStart = callExpr->columnStart;
  int colLen = callExpr->columnEnd - callExpr->columnStart;
  if (colLen < 1) {
    colLen = 1;
  }
  InstCall inst = {
    .inst = Inst_Co, .offset = static_cast<ssize_t>(argc), .lineno = lineno, .colStart = colStart, .colLen = colLen};
  AddInstruction(inst);
  return true;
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
  BytecodeCache::Dump(codes_, filename_);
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
    if (!modCache.IsValid(modCachePath, modAlPath) || !modCache.Load(modCachePath, modCodes, modHeader)) {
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
            if (depCache.IsValid(depCachePath, depAlPath) && depCache.Load(depCachePath, depCodes, depHeader)) {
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
