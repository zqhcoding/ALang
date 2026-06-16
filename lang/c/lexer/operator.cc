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

#include "common/common.h"
#include "token.h"

namespace lang {
namespace lexer {
NameToOpId _operators[] = {
  {"==", OpId_Equal},      {"!=", OpId_NotEqual},   {"!", OpId_LogicalNot},    {"<=", OpId_LessEqual},   {">=", OpId_GreaterEqual},
  {"||", OpId_LogicalOr},  {"&&", OpId_LogicalAnd}, {"not", OpId_LogicalNot}, {">>=", OpId_ShiftRightAssign},
  {">>", OpId_ShiftRight}, {"<<=", OpId_ShiftLeftAssign}, {"<<", OpId_ShiftLeft},
  {">:", OpId_StdCin},     {"<:", OpId_StdCout},     {"<", OpId_LessThan},
  {">", OpId_GreaterThan}, {"+=", OpId_AddAssign},  {"-=", OpId_SubAssign},   {"*=", OpId_MulAssign},
  {"/=", OpId_DivAssign},  {"%=", OpId_ModAssign},  {"&=", OpId_AndAssign},
  {"|=", OpId_OrAssign},   {"^=", OpId_XorAssign},  {"=", OpId_Assign},
  {"|", OpId_BitwiseOr},   {"^", OpId_BitwiseXor},   {"&", OpId_BitwiseAnd},
  {"+", OpId_Add},         {"-", OpId_Sub},          {"*", OpId_Mul},
  {"/", OpId_Div},         {"%", OpId_Mod},          {"~", OpId_Tilde},
};

Token TraverseOpTable(const char *start) {
  auto pos = FindNameIndex<NameToOpId>(start, _operators, sizeof(_operators) / sizeof(NameToOpId));
  if (pos != -1) {
    const auto &op = _operators[pos];
    size_t opLen = strlen(op.name);

    // For keyword-based operators like "not", ensure the next character is not alphanumeric
    // This prevents matching "not" as prefix of "not1", "nothing", etc.
    if (op.name[0] >= 'a' && op.name[0] <= 'z') {
      // Keyword operator - check that next char is not alphanumeric
      char nextChar = start[opLen];
      if ((nextChar >= 'a' && nextChar <= 'z') || (nextChar >= 'A' && nextChar <= 'Z') ||
          (nextChar >= '0' && nextChar <= '9') || nextChar == '_') {
        // This is part of an identifier, not an operator
        return Token{.type = TokenType_End};
      }
    }

    auto t = Token{.type = TokenType_Operator};
    t.data.op = op.id;
    t.start = start;
    t.len = opLen;
    t.name.assign(op.name, opLen);
    return t;
  }
  return Token{.type = TokenType_End};
}

#define OPERATOR(T) #T,
const char *_operatorsStr[] = {
#include "operator.list"
  "End",
};
#undef OPERATOR

const char *ToStr(OpId opid) {
  if (opid < 0 || opid >= OpId_End) {
    return "<invalid>";
  }
  return _operatorsStr[opid];
}
}  // namespace lexer
}  // namespace lang