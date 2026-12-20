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

// Binary/unary operators, attribute access, subscript and slice
// expression compilation, extracted verbatim from compiler.cc.

#include "compiler/compiler.h"
#include "compiler_internal.h"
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
      // The chained-comparison trap: a relational operator whose left
      // operand is itself a relational comparison evaluates as (a < b) < c,
      // ordering a bool against the right operand, which yields unreliable
      // results. Reject the chain at compile time; the parenthesized form
      // reaches here too (the parser keeps no paren node). Equality chains
      // stay allowed.
      if (expr->expr.Binary.op == OpId_GreaterThan || expr->expr.Binary.op == OpId_LessThan ||
          expr->expr.Binary.op == OpId_GreaterEqual || expr->expr.Binary.op == OpId_LessEqual) {
        const ExprConstPtr &left = expr->expr.Binary.left;
        if (left->type == ExprType_Binary) {
          const OpId leftOp = left->expr.Binary.op;
          if (leftOp == OpId_GreaterThan || leftOp == OpId_LessThan || leftOp == OpId_GreaterEqual ||
              leftOp == OpId_LessEqual) {
            int cmpColLen = expr->columnEnd - expr->columnStart;
            if (cmpColLen < 1) {
              cmpColLen = 1;
            }
            frontend::RaiseFrontendFatal(parser_->filename(), expr->lineStart, expr->columnStart, cmpColLen,
                                         "chained comparison is not supported; combine comparisons with '&&'");
          }
        }
      }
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

bool Compiler::CompileTernary(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Ternary) {
    return false;
  }
  const auto lineno = expr->expr.Ternary.condition->lineStart;
  int terColLen = expr->columnEnd - expr->columnStart;
  if (terColLen < 1) {
    terColLen = 1;
  }

  // Lazy conditional: only the selected branch is evaluated.
  // cond -> JumpFalse -> else: falseBranch -> end
  //      -> trueBranch -> Jump -> end
  CallExprHandler(expr->expr.Ternary.condition);

  InstCall jumpFalse = {.inst = Inst_JumpFalse,
                        .offset = 0,
                        .lineno = lineno,
                        .colStart = expr->columnStart,
                        .colLen = terColLen};  // patched later
  size_t jumpFalseIndex = CurrentCode().insts.size();
  AddInstruction(jumpFalse);

  CallExprHandler(expr->expr.Ternary.trueExpr);

  InstCall jumpEnd = {.inst = Inst_Jump,
                      .offset = 0,
                      .lineno = lineno,
                      .colStart = expr->columnStart,
                      .colLen = terColLen};  // patched later
  size_t jumpEndIndex = CurrentCode().insts.size();
  AddInstruction(jumpEnd);

  // Patch jumpFalse: condition was false, evaluate the false branch here.
  CurrentCode().insts[jumpFalseIndex].offset = CurrentCode().insts.size();
  CallExprHandler(expr->expr.Ternary.falseExpr);

  // Patch jumpEnd: true branch result is already on the stack.
  CurrentCode().insts[jumpEndIndex].offset = CurrentCode().insts.size();

  LOG_D << "Ternary compiled with short-circuit";
  return true;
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

  // Fold the negated INT64_MIN literal: -9223372036854775808 (and the radix
  // forms of the same magnitude) is the standard spelling of INT64_MIN in
  // C-family languages. The magnitude does not fit int64's positive range, so
  // compiling the operand as a literal would reject it; negated it is exactly
  // representable.
  if (op == OpId_Sub && operand->type == ExprType_Literal && operand->expr.Literal.kind == LiteralId_int &&
      IsInt64MinMagnitudeLiteral(*operand->expr.Literal.value)) {
    int litColLen = expr->columnEnd - expr->columnStart;
    if (litColLen < 1) {
      litColLen = 1;
    }
    const std::string negated = "-9223372036854775808";
    const auto index = FindConstantIndex(negated, LiteralId_int);
    InstCall load = {.inst = Inst_LoadConst,
                     .offset = index != -1 ? index : static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                     .lineno = expr->lineStart,
                     .colStart = expr->columnStart,
                     .colLen = litColLen};
    if (index == -1) {
      Constant cons = {.type = static_cast<ConstType>(LiteralId_int)};
      // Set the value directly: ParseIntLiteralOrDie strips the sign and
      // parses the magnitude, which is out of int64's positive range. The
      // folded value is INT64_MIN - the one negated magnitude that fits.
      cons.value.int_ = -9223372036854775807LL - 1;
      constantPool(CurrentCodeIndex()).emplace_back(cons);
    }
    AddInstruction(load);
    return true;
  }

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
    case OpId_Weak: {
      // The parser emits the weak marker only on bare class-body attribute
      // declarations (consumed by the class compiler); anywhere else it is
      // a stray modifier.
      frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, unaryColLen,
                                   "the weak modifier is only valid on a bare class attribute declaration");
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
        frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, 1, privErrorMsg);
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
        frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, 1,
                                     "'this' not defined in current context");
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
          // Accessor-body same-name bypass first: the property's own
          // getter/setter reads its backing slot directly.
          if (_classIdx > 0 && _classIdx < codes_.size() && codes_[_classIdx].type == CodeClass &&
              CompileAccessorSelfAccess(_classIdx, attrName, false, lineno, expr->columnStart, attrColLen)) {
            return true;
          }
          if (_classIdx > 0 && _classIdx < codes_.size() && codes_[_classIdx].type == CodeClass &&
              FlatAttrRegistrationAllowed(_classIdx, attrName)) {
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
          if (FlatAttrRegistrationAllowed(CurrentCode().parentClassCodeIndex, attrName)) {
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

}  // namespace compiler
}  // namespace lang
