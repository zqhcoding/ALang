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

#include <unordered_set>

#include "common/common.h"
#include "common/logger.h"
#include "token.h"

namespace lang {
namespace lexer {
// Out-of-band error channel for numeric-literal scanning.
// MatchDecimal cannot ReportError directly (no filename/line context), so it
// records the defect here and FindLiteral turns it into an
// TokenType_InvalidString token carrying the ready-made message.
struct NumericLitError {
  enum class Kind {
    None,                 // valid scan
    TrailingDot,          // digits '.' without a digit after ("5.", "1.2.3")
    NumericSeparator,     // '_' inside digits ("1_000")
    RadixPrefixNoDigits,  // "0x"/"0o"/"0b" with no digit of the base after the prefix
    DigitIdentifierGlue   // "123abc", "1e", "0x1G"
  };
  Kind kind{Kind::None};
  int spanLen{0};  // source span (bytes) to quote in the message
  // Base name for RadixPrefixNoDigits messages ("hexadecimal" / "octal" /
  // "binary"); FindLiteral renders it into the guiding error.
  const char *radixName{"hexadecimal"};
};

#define TYPE(T) #T,
const char *_typesStr[] = {
#include "literal_type.list"
  "End",
};
#undef TYPE

const char *ToStr(LtId ltid) {
  if (ltid < 0 || ltid >= LiteralId_End) {
    return "<invalid>";
  }
  return _typesStr[ltid];
}

std::unordered_set<char> _decimal = {
  '0', '1', '2', '3', '4', '5', '6', '7', '8', '9',
};
std::unordered_set<char> _hexadecimal = {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a',
                                         'b', 'c', 'd', 'e', 'f', 'A', 'B', 'C', 'D', 'E', 'F'};

std::unordered_set<char> _alphabets = {
  '0', '1', '2', '3', '4', '5', '6', '7', '8', '9',
};

namespace {
// The glued literal-type suffix (`5:int`) is a numeric-literal spelling of a
// scalar conversion. Only the scalar conversions that actually compile are
// matchable: int/float/bool/str. Container/void names (list, set, dict,
// tensor, void) and bytes/fstr are NOT suffix-matchable - they used to
// produce garbage constants (a "5"-shaped list constant fails far away with
// "unexpected constant type") and now fall through to the plain-number +
// annotation parse, whose errors point at the real spot.
constexpr const char *kGluedSuffixTypes[] = {"int", "float", "bool", "str"};

bool IsIdentifierChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

size_t StartsWithLiteralType(const char *literal, size_t *count) {
  for (size_t i = 0; i < LiteralId_End; ++i) {
    bool allowed = false;
    for (const char *typeName : kGluedSuffixTypes) {
      if (strcmp(_typesStr[i], typeName) == 0) {
        allowed = true;
        break;
      }
    }
    if (!allowed) {
      continue;
    }
    size_t len = strlen(_typesStr[i]);
    if (strncmp(literal, _typesStr[i], len) == 0 && !IsIdentifierChar(literal[len])) {
      // Full-word match: the type name must end at a non-identifier char
      // (or end of input). A bare prefix match used to swallow identifier
      // continuations - "5:strconv" claimed "str", "{1:intValue}" claimed
      // "int" and re-lexed the dict as a block, and a ternary's
      // "c ? 1 :intVar" hijacked the colon.
      *count = len;
      return i;
    }
  }
  *count = 0;
  return 0;
}

LtId MatchLiteralType(const char *start, size_t *matchCount) {
  char c = start[0];
  if (c != ':') {
    // No literal type, set int type in default.
    return LiteralId_int;
  }
  int pos = 1;  // ':'
  // Start to match literal type string.
  size_t count;
  auto matchIndex = StartsWithLiteralType(start + pos, &count);
  if (count == 0 || matchIndex >= LiteralId_End) {
    return LiteralId_End;
  }
  pos += count;
  *matchCount = pos;
  return (LtId)matchIndex;
}

int MatchBoolean(const char *start) {
  // Match "true" or "false" as a complete word, not as a prefix of a longer
  // identifier (e.g., "trueCmd" must NOT match the boolean literal "true").
  if (strncmp(start, "true", 4) == 0) {
    char nextChar = start[4];
    if (!((nextChar >= 'a' && nextChar <= 'z') || (nextChar >= 'A' && nextChar <= 'Z') ||
          (nextChar >= '0' && nextChar <= '9') || nextChar == '_')) {
      return 4;
    }
  }
  if (strncmp(start, "false", 5) == 0) {
    char nextChar = start[5];
    if (!((nextChar >= 'a' && nextChar <= 'z') || (nextChar >= 'A' && nextChar <= 'Z') ||
          (nextChar >= '0' && nextChar <= '9') || nextChar == '_')) {
      return 5;
    }
  }
  return 0;
}

bool IsHexDigit(char c) { return _hexadecimal.find(c) != _hexadecimal.end(); }

bool IsOctalDigit(char c) { return c >= '0' && c <= '7'; }

bool IsBinaryDigit(char c) { return c == '0' || c == '1'; }

bool IsDecimalDigit(char c) { return c >= '0' && c <= '9'; }

// Matches a radix-prefixed integer literal at start: "0" followed by the base
// prefix (x/X hex, o/O octal, b/B binary), then at least one digit of that
// base. Returns the consumed length (0 = this is not the radix's literal).
// A bare prefix ("0x" with no digit after it) is a compile error, not a
// decimal "0": returning 0 without recording the defect would fall through to
// MatchDecimal, which lexes the leading "0" as decimal zero and leaves the
// prefix glued to an identifier - a silent value corruption ("x = 0x" used to
// assign 0, exit 0).
int MatchRadix(const char *start, char prefixLower, char prefixUpper, bool (*isDigit)(char), const char *radixName,
               NumericLitError *err) {
  if (start[0] != '0' || (start[1] != prefixLower && start[1] != prefixUpper)) {
    return 0;
  }
  int pos = 2;
  if (!isDigit(start[pos])) {
    if (err != nullptr) {
      err->kind = NumericLitError::Kind::RadixPrefixNoDigits;
      err->spanLen = pos;
      err->radixName = radixName;
    }
    return 0;
  }
  while (isDigit(start[pos])) {
    ++pos;
  }
  return pos;
}

// Matches a float exponent suffix starting at s: 'e' or 'E', an optional
// '+'/'-', then at least one digit. Returns the number of bytes consumed
// (0 = no valid exponent at this position). Anything else (e.g. the 'e' in
// "1excel") must not be consumed so the token falls back to int + identifier.
int MatchExponent(const char *s) {
  int pos = 0;
  if (s[pos] != 'e' && s[pos] != 'E') {
    return 0;
  }
  ++pos;
  if (s[pos] == '+' || s[pos] == '-') {
    ++pos;
  }
  if (s[pos] < '0' || s[pos] > '9') {
    return 0;
  }
  while (s[pos] >= '0' && s[pos] <= '9') {
    ++pos;
  }
  return pos;
}

int MatchDecimal(const char *start, NumericLitError *err) {
  int pos = 0;
  bool has_dot = false;
  while (start[pos] != '\0') {
    char c = start[pos];
    if (c >= '0' && c <= '9') {
      ++pos;
    } else if (c == '.' && !has_dot) {
      // First dot encountered - could be decimal point
      // Check if next char is digit (to distinguish from method call)
      if (start[pos + 1] >= '0' && start[pos + 1] <= '9') {
        has_dot = true;
        ++pos;
      } else {
        // Digits followed by '.' whose next char is not a digit: the language
        // has no trailing-dot float form, so "5." is a compile error, not an
        // int plus a dangling '.' separator that the parser would drop with
        // only a warning while the program keeps running with silently
        // different semantics (also covers "5.toString" -- int
        // literals have no attributes/methods anyway).
        if (err != nullptr) {
          err->kind = NumericLitError::Kind::TrailingDot;
          err->spanLen = pos + 1;  // include the dot in the reported span
        }
        return pos;
      }
    } else if (c == '_' && pos > 0) {
      // Digits followed by '_': the classic numeric-separator typo ("1_000")
      // used to lex as int 1 + identifier "_000" and explode later as a
      // misleading runtime NameError ("not defined symbol: '_000'"). SPEC
      // '_' is an identifier character, numeric literals have
      // no separators -- reject here with a guiding message
      // (message-quality precedent).
      if (err != nullptr) {
        err->kind = NumericLitError::Kind::NumericSeparator;
        err->spanLen = pos + 1;
      }
      return pos;
    } else if ((c == 'e' || c == 'E') && pos > 0) {
      // Scientific-notation exponent: only consumed when well-formed
      // (e.g. 1e18, 1.5e-3, 2E+3). The exponent ends the numeric literal.
      // The pos > 0 guard keeps identifiers ("e18") out of the numeric path.
      int expLen = MatchExponent(start + pos);
      if (expLen > 0) {
        return pos + expLen;
      }
      // Not a valid exponent ("1e", "1e+", "1excel"): a letter glued to the
      // digits. The language defines no such literal form - reject the glued
      // span instead of splitting it into a truncated number plus a
      // bare-name statement ("x = 1e" used to assign 1, exit 0).
      if (err != nullptr) {
        err->kind = NumericLitError::Kind::DigitIdentifierGlue;
        err->spanLen = pos + 1;
      }
      return pos;
    } else {
      // Second dot after a float ("1.2.3") is the same trailing-dot defect.
      if (c == '.' && err != nullptr) {
        err->kind = NumericLitError::Kind::TrailingDot;
        err->spanLen = pos + 1;
        return pos;
      }
      // Digit-identifier glue ("123abc"): an identifier character directly
      // after the numeric span means the source glued a number to a name.
      // Re-lexing used to split it into a decimal literal plus a bare-name
      // statement, silently assigning the truncated value ("x = 123abc" gave
      // 123, exit 0). Radix prefixes (0x/0o/0b) are matched before this
      // point, so only decimal glue reaches here; such tails are malformed
      // literals, not two tokens.
      // pos > 0: an identifier-leading token ("x18") reaches here with no
      // digits consumed and must stay a plain identifier.
      if (pos > 0 && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) && err != nullptr) {
        err->kind = NumericLitError::Kind::DigitIdentifierGlue;
        err->spanLen = pos + 1;
      }
      return pos;
    }
  }
  return pos;
}

const char *MatchString(const char *start, char *startChar) {
  int pos = 0;
  char c = start[pos];
  if (c == '\0') {
    return nullptr;
  }
  if (c == '\'' || c == '\"') {
    *startChar = c;
    ++pos;
    while (start[pos] != '\0' && start[pos] != c) {
      if (start[pos] == '\\' && start[pos + 1] != '\0') {
        pos += 2;
        continue;
      }
      ++pos;
    }
    if (start[pos] == c) {  // Found a string.
      return start + pos;
    }
  }
  return nullptr;
}

const char *MatchFString(const char *start, char *startChar) {
  int pos = 0;
  char c = start[pos];
  if (c == '\0') {
    return nullptr;
  }
  // Check for % prefix (primary) or f prefix
  if ((c == '%' || c == 'f') && (start[pos + 1] == '\'' || start[pos + 1] == '\"')) {
    *startChar = start[pos + 1];
    pos += 2;  // Skip f and opening quote
    int braceDepth = 0;
    while (start[pos] != '\0') {
      // Handle escaped quotes - skip escaped character
      if (start[pos] == '\\' && start[pos + 1] == *startChar) {
        pos += 2;  // Skip \ and escaped quote
        continue;
      }
      char ch = start[pos];
      // Only a quote at brace depth 0 ends the f-string; inside an
      // interpolation expression (depth > 0) quotes belong to the
      // embedded expression (e.g. {"dim": true}).
      if (braceDepth == 0 && ch == *startChar) {
        return start + pos;
      }
      // Track brace nesting: {{ and }} are escaped literals (skip them).
      if (ch == '{') {
        if (start[pos + 1] == '{') {
          pos += 2;
          continue;
        }
        ++braceDepth;
      } else if (ch == '}') {
        if (start[pos + 1] == '}') {
          pos += 2;
          continue;
        }
        if (braceDepth > 0) {
          --braceDepth;
        }
      }
      ++pos;
    }
    // Reached end of line without closing quote -> multi-line f-string
  }
  return nullptr;
}

const char *MatchBytes(const char *start, char *startChar) {
  int pos = 0;
  char c = start[pos];
  if (c == '\0') {
    return nullptr;
  }
  // b'...' or b"..." - byte string literal.
  if (c == 'b' && (start[pos + 1] == '\'' || start[pos + 1] == '\"')) {
    *startChar = start[pos + 1];
    pos += 2;  // Skip b and opening quote
    while (start[pos] != '\0' && start[pos] != *startChar) {
      // Handle escaped quotes - skip escaped character
      if (start[pos] == '\\' && start[pos + 1] != '\0') {
        pos += 2;  // Skip \ and escaped character
        continue;
      }
      ++pos;
    }
    if (start[pos] == *startChar) {  // Found a byte string.
      return start + pos;
    }
  }
  return nullptr;
}
}  // namespace

Token FindLiteral(const char *start) {
  // Boolean
  int pos = MatchBoolean(start);
  if (pos != 0) {
    Token token{.type = TokenType_Literal};
    token.data.lt = LiteralId_bool;
    token.start = start;
    token.len = pos;
    token.name.assign(start, pos);
    return token;
  }
  // Radix-prefixed integers: hex 0x/0X, octal 0o/0O, binary 0b/0B.
  NumericLitError numericErr;
  int radixPos = MatchRadix(start, 'x', 'X', IsHexDigit, "hexadecimal", &numericErr);
  if (radixPos == 0 && numericErr.kind == NumericLitError::Kind::None) {
    radixPos = MatchRadix(start, 'o', 'O', IsOctalDigit, "octal", &numericErr);
  }
  if (radixPos == 0 && numericErr.kind == NumericLitError::Kind::None) {
    radixPos = MatchRadix(start, 'b', 'B', IsBinaryDigit, "binary", &numericErr);
  }
  if (numericErr.kind == NumericLitError::Kind::RadixPrefixNoDigits) {
    Token token{.type = TokenType_InvalidString};
    token.start = start;
    token.len = numericErr.spanLen;
    token.name = "invalid numeric literal '" + std::string(start, numericErr.spanLen) + "': expected " +
                 numericErr.radixName + " digits after the prefix";
    return token;
  }
  if (radixPos != 0) {
    // Glue family on the radix tail: an identifier character right after the
    // digits is a malformed literal, not a number plus a bare-name statement
    // ("x = 0x1G" used to assign 1 and silently drop the G). A decimal digit
    // outside the base ("0o18", "0b129") is the same defect - pull the whole
    // glued span into the reported token instead of splitting it.
    int tail = radixPos;
    for (;;) {
      const char t = start[tail];
      if (IsDecimalDigit(t) || (t >= 'a' && t <= 'z') || (t >= 'A' && t <= 'Z') || t == '_') {
        ++tail;
      } else {
        break;
      }
    }
    if (tail > radixPos) {
      Token token{.type = TokenType_InvalidString};
      token.start = start;
      token.len = tail;
      token.name = "invalid numeric literal '" + std::string(start, tail) + "'";
      return token;
    }
    Token token{.type = TokenType_Literal};
    size_t count = 0;
    LtId li = MatchLiteralType(start + radixPos, &count);
    if (li == LiteralId_End) {
      count = 0;
      li = LiteralId_int;
    }
    token.data.lt = li;
    token.gluedTypeSuffix = count > 0;
    token.start = start;
    token.len = radixPos + count;
    token.name.assign(start, radixPos);
    return token;
  }
  // Decimal digital (including floats)
  pos = MatchDecimal(start, &numericErr);
  if (numericErr.kind == NumericLitError::Kind::NumericSeparator) {
    Token token{.type = TokenType_InvalidString};
    token.start = start;
    token.len = numericErr.spanLen;
    token.name = "invalid character '_' in numeric literal (numeric separators are not supported)";
    return token;
  }
  if (numericErr.kind == NumericLitError::Kind::DigitIdentifierGlue) {
    Token token{.type = TokenType_InvalidString};
    token.start = start;
    token.len = numericErr.spanLen;
    token.name = "invalid numeric literal '" + std::string(start, numericErr.spanLen) + "'";
    return token;
  }
  if (numericErr.kind != NumericLitError::Kind::None) {
    Token token{.type = TokenType_InvalidString};
    token.start = start;
    token.len = numericErr.spanLen;
    token.name = "invalid float literal '" + std::string(start, numericErr.spanLen) + "'";
    return token;
  }
  if (pos != 0) {
    Token token{.type = TokenType_Literal};
    size_t count = 0;
    LtId li = MatchLiteralType(start + pos, &count);
    if (li == LiteralId_End) {
      // ':' present but no valid type annotation after it - treat as plain number
      // (e.g., slice syntax like arr[0:end] where ':' is a slice separator, not type annotation)
      count = 0;
      li = LiteralId_int;
    }
    // Check if it contains a dot or an exponent - then it's a float
    // (1e18, 1.5e-3 ...). Safe to scan for 'e'/'E': hex literals were
    // handled above, so an 'e' in this span can only be an exponent tail.
    bool has_dot_or_exp = false;
    for (int i = 0; i < pos; ++i) {
      if (start[i] == '.' || start[i] == 'e' || start[i] == 'E') {
        has_dot_or_exp = true;
        break;
      }
    }
    if (has_dot_or_exp && li == LiteralId_int) {
      li = LiteralId_float;
    }
    token.data.lt = li;
    token.gluedTypeSuffix = count > 0;
    token.start = start;
    token.len = pos + count;
    token.name.assign(start, pos);
    return token;
  }
  // Byte string wrapped by b'...' or b"..."
  static char startByteStr;
  startByteStr = '\0';
  const char *matchByteEnd = MatchBytes(start, &startByteStr);
  if (matchByteEnd != nullptr) {
    Token token{.type = TokenType_Literal};
    token.data.lt = LiteralId_bytes;
    const auto strStart = start + 2;              // Skip b prefix and opening quote
    const auto strLen = matchByteEnd - strStart;  // No closing quote
    token.start = strStart;
    token.len = strLen;
    token.name.assign(strStart, strLen);
    return token;
  }
  // Byte string across multiple lines
  if (startByteStr != '\0') {
    Token token{.type = TokenType_ContinuousString};
    token.data.str = &startByteStr;
    const auto strStart = start + 2;  // Skip prefix and opening quote
    token.start = strStart;
    token.len = strlen(strStart);
    token.name.assign(strStart);
    return token;
  }
  // F-String wrapped by %'...', %"...", f'...' or f"..."
  static char startFStr;
  startFStr = '\0';
  const char *matchEnd = MatchFString(start, &startFStr);
  if (matchEnd != nullptr) {
    Token token{.type = TokenType_Literal};
    token.data.lt = LiteralId_fstr;
    const auto strStart = start + 2;          // Skip prefix (% or f) and opening quote
    const auto strLen = matchEnd - strStart;  // No closing quote
    token.start = strStart;
    token.len = strLen;
    token.name.assign(strStart, strLen);
    return token;
  }
  // F-string across multiple lines
  if (startFStr != '\0') {
    Token token{.type = TokenType_ContinuousString};
    token.data.str = &startFStr;
    const auto strStart = start + 2;  // Skip prefix and opening quote
    token.start = strStart;
    token.len = strlen(strStart);
    token.name.assign(strStart);
    return token;
  }
  // String wrapped by ' or "
  static char startStr;
  startStr = '\0';
  const char *matchEnd2 = MatchString(start, &startStr);
  if (matchEnd2 != nullptr) {
    Token token{.type = TokenType_Literal};
    token.data.lt = LiteralId_str;
    const auto strStart = start + 1;           // No ' or ".
    const auto strLen = matchEnd2 - strStart;  // No ' or ".
    token.start = strStart;
    token.len = strLen;
    token.name.assign(strStart, strLen);
    return token;
  } else if (startStr != '\0') {  // String across multiple lines.
    Token token{.type = TokenType_ContinuousString};
    token.data.str = &startStr;
    const auto strStart = start + 1;  // No ' or ".
    token.start = strStart;
    token.len = strlen(strStart);
    token.name.assign(strStart);
    return token;
  } else {
#ifdef DEBUG
    LOG_D << "match nothing, " << start;
#endif
  }
  return Token{.type = TokenType_End, .start = start, .len = 0};
}
}  // namespace lexer
}  // namespace lang
