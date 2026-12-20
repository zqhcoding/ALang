#ifndef __PARSER_COMPILER_COMPILER_INTERNAL_H__
#define __PARSER_COMPILER_COMPILER_INTERNAL_H__

// Shared statics for the compiler.cc module split: literal parsing helpers
// used by the call/name/assign modules, and kwargs/class-init statics shared
// between the containers and call modules.

#include <cerrno>
#include <cmath>
#include <string>

#include "common/common.h"
#include "common/diagnostic.h"
#include "compiler/compiler.h"

namespace lang {
namespace compiler {

using ExprConstPtr = lang::parser::ExprConstPtr;

// True when the literal text is a valid integer literal whose value is exactly
// 2^63 - the magnitude of INT64_MIN. Such a literal is out of int64's positive
// range on its own, but as the direct operand of unary minus it folds to
// INT64_MIN (the C-family spelling), so it is admitted only there.
inline bool IsInt64MinMagnitudeLiteral(const std::string &value) {
  size_t digitStart = (!value.empty() && (value[0] == '-' || value[0] == '+')) ? 1 : 0;
  int base = 10;
  size_t digitsBegin = digitStart;
  if (value.size() >= digitStart + 2 && value[digitStart] == '0') {
    const char radixChar = value[digitStart + 1];
    if (radixChar == 'x' || radixChar == 'X') {
      base = 16;
      digitsBegin = digitStart + 2;
    } else if (radixChar == 'o' || radixChar == 'O') {
      base = 8;
      digitsBegin = digitStart + 2;
    } else if (radixChar == 'b' || radixChar == 'B') {
      base = 2;
      digitsBegin = digitStart + 2;
    }
  }
  try {
    return std::stoull(value.substr(digitsBegin), nullptr, base) == 9223372036854775808ULL;
  } catch (...) {
    return false;
  }
}

inline int64_t ParseIntLiteralOrDie(const std::string &value, const std::string &filename, int line, int col,
                                    int colLen) {
  size_t digitStart = (!value.empty() && (value[0] == '-' || value[0] == '+')) ? 1 : 0;
  // Radix-prefixed literals (0x/0X hex, 0o/0O octal, 0b/0B binary) parse in
  // their own base with the prefix stripped. The prefix must be handled here:
  // the base-0 decimal path would stop at the prefix letter and silently
  // yield 0 ("0o17" -> 0).
  int base = 10;
  size_t digitsBegin = digitStart;
  if (value.size() >= digitStart + 2 && value[digitStart] == '0') {
    const char radixChar = value[digitStart + 1];
    if (radixChar == 'x' || radixChar == 'X') {
      base = 16;
      digitsBegin = digitStart + 2;
    } else if (radixChar == 'o' || radixChar == 'O') {
      base = 8;
      digitsBegin = digitStart + 2;
    } else if (radixChar == 'b' || radixChar == 'B') {
      base = 2;
      digitsBegin = digitStart + 2;
    }
  }
  if (base == 10 && value.size() >= digitStart + 2 && value[digitStart] == '0' && value[digitStart + 1] >= '0' &&
      value[digitStart + 1] <= '9') {
    frontend::RaiseFrontendFatal(filename, line, col, colLen,
                                 "invalid integer literal '" + value +
                                   "': leading zeros are not allowed "
                                   "(decimal literals have no octal form; use 0x, 0o or 0b prefixed literals)");
  }
  try {
    return ParseInt64Literal(value.substr(digitsBegin), base);
  } catch (const std::out_of_range &ex) {
    frontend::RaiseFrontendFatal(filename, line, col, colLen, ex.what());
  } catch (const std::invalid_argument &ex) {
    frontend::RaiseFrontendFatal(filename, line, col, colLen, ex.what());
  }
}

// Convert a float literal token to a double with a proper compile-error on
// failure. strtod (unlike std::stod, which throws std::out_of_range for ANY
// ERANGE result) distinguishes the two ERANGE cases: overflow to +/-HUGE_VAL
// is a compile error, while underflow to a subnormal or zero is a
// representable -- if lossy -- value that C/C++/Python all accept (1e-310,
// 5e-324, 1e-400 -> 0.0). std::stod used to reject those subnormals at
// compile time.
inline double ParseFloatLiteralOrDie(const std::string &value, const std::string &filename, int line, int col,
                                     int colLen) {
  // Decimal literals have no octal form -- leading zeros are a
  // compile error for ints AND floats ("007e5" must not silently parse as
  // 7e5 just because the token is a float; 0.5/0e5 keep their single zero).
  size_t digitStart = (!value.empty() && (value[0] == '-' || value[0] == '+')) ? 1 : 0;
  if (value.size() >= digitStart + 2 && value[digitStart] == '0' && value[digitStart + 1] >= '0' &&
      value[digitStart + 1] <= '9') {
    frontend::RaiseFrontendFatal(filename, line, col, colLen,
                                 "invalid float literal '" + value +
                                   "': leading zeros are not allowed "
                                   "(decimal literals have no octal form; use decimal or 0x hex)");
  }
  errno = 0;
  char *end = nullptr;
  double result = strtod(value.c_str(), &end);
  if (end == value.c_str()) {
    frontend::RaiseFrontendFatal(filename, line, col, colLen, "invalid float literal '" + value + "'");
  }
  if (errno == ERANGE && (result == HUGE_VAL || result == -HUGE_VAL)) {
    frontend::RaiseFrontendFatal(filename, line, col, colLen,
                                 "invalid float literal '" + value + "': magnitude out of double range");
  }
  return result;
}

}  // namespace compiler
}  // namespace lang

namespace lang {
namespace compiler {

bool IsKeywordArgPair(lang::parser::ExprConstPtr elem);
const std::string &GetKeywordArgName(lang::parser::ExprConstPtr pair);
lang::parser::ExprConstPtr GetKeywordArgValue(lang::parser::ExprConstPtr pair);
bool ClassInitStoresToSymbol(const Code &classCode, ssize_t symIdx);
bool ExprDirectlyReadsName(ExprConstPtr e, const std::string &name);
ConstType ResolveTypeAnnotation(ExprConstPtr typeExpr, TypeAnnotation &ann, bool &baseLegal, std::string &guide,
                                std::string &badName);
std::string AnnotationNameError(const std::string &name, const std::string &guide);
// Canonical builtin annotation name -> ConstType (parameter validation).
bool BuiltinAnnotationType(const std::string &name, ConstType &out);
// Record one parameter annotation onto the Code (call after argNames grows).
void RecordParamAnnotation(Code *code, ExprConstPtr ann, const std::string &filename);
bool LegalAnnotationName(const std::string &name, std::string &canonical, std::string &guide);
bool IsCanonicalAnnotationName(const std::string &name, std::string &canonical);
std::string AnnotationTypeString(const TypeAnnotation &annotation);
void ValidateTypeExprNames(const TypeAnnotation &annotation, const std::string &entityName, const std::string &filename,
                           int line, int col, int colLen);

}  // namespace compiler
}  // namespace lang
#endif  // __PARSER_COMPILER_COMPILER_INTERNAL_H__
