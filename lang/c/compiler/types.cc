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

// Type annotations and inference: canonical annotation-name helpers,
// CompileTypeDecl, InferredType::matches, InferTypeFromExpr and
// ValidateTypeAnnotation, extracted verbatim from compiler.cc.

#include "compiler/compiler.h"
#include "compiler_internal.h"
#include "common/spell.h"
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

// The canonical annotation type names. 'string' is a
// legal alias of 'str'; class names and unknown spellings are rejected with a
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

// Case variants of supported names ('Int', 'String', 'TENSOR', ...) are not
// legal: the out-param 'guide' carries the canonical spelling so callers can
// emit ''Int' is incorrect, use 'int'' instead of the generic unsupported
// error (same guiding-error convention as snake_case method names).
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
  static const char *const kSupported[] = {"int",  "float", "bool", "str",    "string", "bytes",
                                           "list", "set",   "dict", "tensor", "void"};
  return al::AppendSuggestion(
    "'" + name +
      "' is not a supported annotation type (supported: int, float, bool, str, string, bytes, list, "
      "set, dict, tensor, void)",
    al::SuggestName(name, al::CandidatesFrom(kSupported)));
}

std::string AnnotationNameError(const std::string &name, const std::string &guide) {
  if (!guide.empty()) {
    return "'" + name + "' is incorrect, use '" + guide + "'";
  }
  return AnnotationTypeError(name);
}

// Map a canonical builtin annotation name onto its ConstType for parameter
// type validation. Returns false for names that are not builtin
// annotations (the caller treats those as user-class annotations).
bool BuiltinAnnotationType(const std::string &name, ConstType &out) {
  if (name == "int") {
    out = ConstType_int;
  } else if (name == "float") {
    out = ConstType_float;
  } else if (name == "bool") {
    out = ConstType_bool;
  } else if (name == "str" || name == "string") {
    out = ConstType_str;
  } else if (name == "bytes") {
    out = ConstType_bytes;
  } else if (name == "list") {
    out = ConstType_list;
  } else if (name == "set") {
    out = ConstType_set;
  } else if (name == "dict") {
    out = ConstType_dict;
  } else if (name == "tensor") {
    out = ConstType_tensor;
  } else if (name == "void") {
    out = ConstType_void;
  } else {
    return false;
  }
  return true;
}

// Record one parameter's annotation onto the Code (parallel argTypes /
// argClassTypes sized to argNames). Builtin names map onto ConstType; a
// PascalCase identifier that is not a builtin annotation is a user-class
// annotation (runtime MRO validation); anything else gets the guiding
// annotation error. Called after the parameter name was appended to
// argNames.
void RecordParamAnnotation(Code *code, ExprConstPtr ann, const std::string &filename) {
  const size_t paramIndex = code->argNames.size() - 1;
  code->argTypes.resize(code->argNames.size(), End);
  code->argClassTypes.resize(code->argNames.size());
  code->argAnnotations.resize(code->argNames.size());
  if (ann == nullptr) {
    return;
  }
  std::string base;
  if (ann->type == ExprType_Name && ann->expr.Name.identifier != nullptr) {
    base = *ann->expr.Name.identifier;
  } else if (ann->type == ExprType_TypeAnnotated && ann->expr.TypeAnnotated.baseType != nullptr &&
             ann->expr.TypeAnnotated.baseType->type == ExprType_Name &&
             ann->expr.TypeAnnotated.baseType->expr.Name.identifier != nullptr) {
    base = *ann->expr.TypeAnnotated.baseType->expr.Name.identifier;
  }
  if (base.empty()) {
    return;
  }
  std::string canonical, guide;
  ConstType resolved = End;
  if (LegalAnnotationName(base, canonical, guide) && BuiltinAnnotationType(canonical, resolved)) {
    // Builtin base: resolve the full annotation tree (parameterized element
    // types, list[int] / dict[str, int] / list[list[str]]) for the runtime
    // element-level check. Nested param names are validated inside the
    // resolve; an offending name reports the same guiding error the plain
    // base path above produces.
    TypeAnnotation full;
    bool nestedLegal = true;
    std::string nestedGuide, nestedBad;
    ResolveTypeAnnotation(ann, full, nestedLegal, nestedGuide, nestedBad);
    if (!nestedLegal) {
      frontend::RaiseFrontendFatal(filename, ann->lineStart, ann->columnStart, 1,
                                   AnnotationNameError(nestedBad, nestedGuide));
    }
    code->argAnnotations[paramIndex] = std::move(full);
    code->argTypes[paramIndex] = resolved;
    return;
  }
  if (!base.empty() && isupper(static_cast<unsigned char>(base[0]))) {
    code->argClassTypes[paramIndex] = base;
    return;
  }
  frontend::RaiseFrontendFatal(filename, ann->lineStart, ann->columnStart, 1, AnnotationNameError(base, guide));
}

// Recursively validates every name in an annotation type expression tree --
// base names and parameter names at any nesting depth (list[list[foo]],
// dict[str, list[Int]]). Offending names fill 'badName'/'guide' for the
// guiding error; '*' wildcards and non-name nodes are accepted.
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

// Resolves an annotation type expression ('int', 'str', 'list[str]', ...) into
// the runtime variable type and the structured annotation. Every name in the
// tree is legality-checked first (ValidateTypeExprNames) -- unknown base names
// resolve to End (no runtime constraint) and set baseLegal=false -- callers
// report the guiding error (case variants carry the canonical 'guide';
// 'badName' names the offending base type or parameter at any depth). Nested
// parameterized params build structured annotations (paramAnnotations) so
// matching enforces inner element types too; only '*' and canonical names are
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
    frontend::RaiseFrontendFatal(parser_->filename(), lineno, name->columnStart, 1,
                                 "type declaration requires a variable name.");
  }
  const auto &varName = *name->expr.Name.identifier;
  LOG_D << "type declaration: " << varName;
  // Add to symbol pool (similar to assignment, but no value stored).
  const auto index = FindSymbolIndex(varName);
  if (index != -1) {
    frontend::RaiseFrontendFatal(parser_->filename(), lineno, name->columnStart, 1,
                                 "variable '" + varName + "' already declared.");
  }
  const auto symIndex = AddSymbol(varName);
  CurrentCode().localDeclNames.insert(varName);
  NoteModuleFuncRebind(varName);
  RegisterBlockOwned(symIndex);
  if (stmt->stmt.TypeDecl.isConst) {
    // A const type declaration never carries an initializer (the initializing
    // forms `const x = v` / `const x : T = v` parse as assignments), and every
    // later write to a const name is a compile error - the binding could never
    // receive a value. Reject the dead form with guidance.
    frontend::RaiseFrontendFatal(parser_->filename(), lineno, name->columnStart, 1,
                                 "a const declaration requires an initializer; write 'const x : T = value', "
                                 "or drop const to assign the value later");
  }
  if (CurrentCode().type == CodeFunction && OuterNameWasRead(varName)) {
    frontend::RaiseFrontendFatal(parser_->filename(), lineno, name->columnStart,
                                 name->columnEnd > name->columnStart ? name->columnEnd - name->columnStart : 1,
                                 "type declaration of '" + varName + "' creates a local, but an outer '" + varName +
                                   "' was read earlier in this scope; declare 'extern " + varName +
                                   "' to write the outer variable");
  }
  LOG_D << "symbol index: " << symIndex;

  // Extract type from annotation and store in varTypes + varAnnotations
  ConstType varType = End;
  TypeAnnotation ann;
  const auto &typeNameExpr = stmt->stmt.TypeDecl.typeName;
  bool baseLegal = true;
  std::string guide, badName;
  varType = ResolveTypeAnnotation(typeNameExpr, ann, baseLegal, guide, badName);
  RecordTypeExpr(typeNameExpr);
  if (!baseLegal) {
    frontend::RaiseFrontendFatal(parser_->filename(), typeNameExpr->lineStart, typeNameExpr->columnStart, 1,
                                 AnnotationNameError(badName, guide));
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
      // ANNOTATION -- a concrete element type demands concrete elements.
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
      // Per-element params -- the annotation match checks each element
      // against its positional/sole annotation parameter.
      for (size_t i = 0; i < expr->expr.List.len; ++i) {
        result.params.push_back(InferTypeFromExpr(expr->expr.List.values[i]));
      }
      break;
    }
    case ExprType_Dict: {
      result.kind = InferredType::Dict;
      // params[0] = key type, params[1] = value type -- each concrete when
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
      const OpId op = expr->expr.Binary.op;
      auto l = InferTypeFromExpr(expr->expr.Binary.left);
      auto r = InferTypeFromExpr(expr->expr.Binary.right);
      // A string on either side of '+' makes the whole expression a string
      // (f-strings are lexed into "text" + fstr(expr) + ... concatenations).
      if (op == OpId_Add && (l.kind == InferredType::String || r.kind == InferredType::String)) {
        result.kind = InferredType::String;
        break;
      }
      // List + list concatenates (list concat), independent of the element
      // annotations.
      if (op == OpId_Add && l.kind == InferredType::List && r.kind == InferredType::List) {
        result.kind = InferredType::List;
        break;
      }
      if (l.kind == InferredType::Unknown || r.kind == InferredType::Unknown) {
        break;  // stay Unknown - the annotation check skips Unknown operands
      }
      const bool lNum = (l.kind == InferredType::Int || l.kind == InferredType::Float);
      const bool rNum = (r.kind == InferredType::Float || r.kind == InferredType::Int);
      const bool bothInt = (l.kind == InferredType::Int && r.kind == InferredType::Int);
      switch (op) {
        case OpId_Equal:
        case OpId_NotEqual:
        case OpId_GreaterThan:
        case OpId_LessThan:
        case OpId_GreaterEqual:
        case OpId_LessEqual:
        case OpId_LogicalOr:
        case OpId_LogicalAnd:
          result.kind = InferredType::Bool;
          break;
        case OpId_ShiftLeft:
        case OpId_ShiftRight:
        case OpId_BitwiseAnd:
        case OpId_BitwiseOr:
        case OpId_BitwiseXor:
          if (bothInt) {
            result.kind = InferredType::Int;
          }
          break;
        case OpId_Add:
        case OpId_Sub:
        case OpId_Mul:
          if (bothInt) {
            result.kind = InferredType::Int;
          } else if (lNum && rNum) {
            result.kind = InferredType::Float;
          }
          break;
        case OpId_Div:
          // Division is always true division in ALang (int / int -> float,
          // SPEC 4.1.4) - the result is a float for any numeric operand pair.
          if (lNum && rNum) {
            result.kind = InferredType::Float;
          }
          break;
        case OpId_Mod:
          if (bothInt) {
            result.kind = InferredType::Int;
          } else if (lNum && rNum) {
            result.kind = InferredType::Float;
          }
          break;
        default:
          break;  // assignment ops and non-arithmetic shapes stay Unknown
      }
      break;
    }
    case ExprType_Unary: {
      const OpId op = expr->expr.Unary.op;
      auto inner = InferTypeFromExpr(expr->expr.Unary.operand);
      if (op == OpId_LogicalNot) {
        // not / ! always produces a bool regardless of operand type.
        result.kind = InferredType::Bool;
      } else if (op == OpId_Sub) {
        // Unary minus: numeric operand keeps its numeric kind (-5 is an int,
        // -5.0 a float) - previously Unknown, which skipped the annotation
        // check for the literal `x : float = -5` form.
        if (inner.kind == InferredType::Int || inner.kind == InferredType::Float) {
          result.kind = inner.kind;
        }
      } else if (op == OpId_Tilde) {
        // Bitwise-not is int-only; the list-reverse spelling keeps List.
        if (inner.kind == InferredType::Int) {
          result.kind = InferredType::Int;
        } else if (inner.kind == InferredType::List) {
          result.kind = InferredType::List;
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
// "[int, str, *]" -- parameter kind list for parametric mismatch messages.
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

// Rendered inferred type for diagnostics and the tooling records.
std::string InferredTypeString(const InferredType &inferred) {
  switch (inferred.kind) {
    case InferredType::Int:
      return "int";
    case InferredType::Float:
      return "float";
    case InferredType::Bool:
      return "bool";
    case InferredType::String:
      return "str";
    case InferredType::Bytes:
      return "bytes";
    case InferredType::List: {
      std::string s = "list";
      if (!inferred.params.empty()) {
        s += ParamKindsString(inferred.params);
      }
      return s;
    }
    case InferredType::Set: {
      std::string s = "set";
      if (!inferred.params.empty()) {
        s += ParamKindsString(inferred.params);
      }
      return s;
    }
    case InferredType::Dict: {
      std::string s = "dict";
      if (!inferred.params.empty()) {
        s += ParamKindsString(inferred.params);
      }
      return s;
    }
    default:
      return "unknown";
  }
}
}  // namespace

void Compiler::RecordInferredType(const parser::ExprNode *target, ExprConstPtr value, bool annotated) {
  if (!recordTypes_ || target == nullptr || value == nullptr || annotated) {
    return;
  }
  InferredType inferred = InferTypeFromExpr(value);
  if (inferred.kind == InferredType::Unknown) {
    return;
  }
  recordedTypes_.push_back({target, InferredTypeString(inferred)});
}

void Compiler::RecordToken(int line, int colStart, int colEnd, SemanticTokenKind kind) {
  if (!recordTypes_ || line < 1 || colStart < 0) {
    return;
  }
  int len = colEnd - colStart;
  if (len < 1) {
    len = 1;
  }
  recordedTokens_.push_back(TokenRecord{line, colStart, colStart + len, kind});
}

// Records every name in an annotation tree ('int', 'list[str]',
// 'dict[str, list[int]]') as a semantic type token. Wildcard params carry no
// name and are skipped.
void Compiler::RecordTypeExpr(const parser::ExprNode *typeExpr) {
  if (!recordTypes_ || typeExpr == nullptr) {
    return;
  }
  if (typeExpr->type == ExprType_Name) {
    RecordToken(typeExpr->lineStart, typeExpr->columnStart, typeExpr->columnEnd, SemanticTokenKind::Type);
  } else if (typeExpr->type == ExprType_TypeAnnotated) {
    const auto &annotated = typeExpr->expr.TypeAnnotated;
    RecordTypeExpr(annotated.baseType);
    for (size_t i = 0; i < annotated.paramsLen; ++i) {
      RecordTypeExpr(annotated.params[i]);
    }
  }
}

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
    std::string inferredStr = InferredTypeString(inferred);

    frontend::RaiseFrontendFatal(
      parser_->filename(), valueExpr->lineStart, valueExpr->columnStart, 1,
      "type mismatch for variable '" + varName + "': expected '" + annStr + "' but inferred '" + inferredStr + "'.");
  }
}

// True when the expression node itself is a bare-name read of 'name'.
static bool ExprNodeIsNameRead(ExprConstPtr e, const std::string &name) {
  return e != nullptr && e->type == ExprType_Name && e->expr.Name.identifier != nullptr &&
         *e->expr.Name.identifier == name;
}

// Walk an expression tree and report a bare-name read of 'name' in the
// ENCLOSING scope. Nested function bodies (AnonFunc) are separate scopes:
// their reads resolve through upvalues/captures and are deliberately NOT
// reported, so a self-referencing closure RHS does not look like a direct
// read. Attribute names (obj.total) are labels, not variable reads - only
// the entity is descended into; the same applies to kw-pair labels and
// type annotations.
[[maybe_unused]] bool ExprDirectlyReadsName(ExprConstPtr e, const std::string &name) {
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

}  // namespace compiler
}  // namespace lang
