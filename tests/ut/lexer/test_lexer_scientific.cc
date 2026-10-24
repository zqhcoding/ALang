// Unit tests for scientific-notation float literal lexing (lang/c/lexer/
// literal.cc MatchExponent/MatchDecimal) — the token-boundary dimension that
// .al end-to-end tests cannot observe directly (exact token type, span, and
// fallback behavior).
//
// Assert style, aligned with tests/ut/log. FindLiteral is a pure function of
// the input string, so no lexer instance is needed.

#include "lexer/token.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

using namespace lang::lexer;

namespace {

// Lex the numeric prefix of `src` and return the token. FindLiteral never
// mutates the input; the trailing NUL is required by the matcher, which the
// std::string below guarantees via c_str().
Token Lex(const char *src) { return FindLiteral(src); }

void ExpectFloat(const char *src, const char *expectText, double expectValue, double tolerance = 0.0) {
  Token t = Lex(src);
  if (t.type != TokenType_Literal) {
    fprintf(stderr, "FAIL: '%s' type=%d (want TokenType_Literal)\n", src, static_cast<int>(t.type));
    assert(false);
  }
  if (t.data.lt != LiteralId_float) {
    fprintf(stderr, "FAIL: '%s' lt=%s (want float)\n", src, ToStr(t.data.lt));
    assert(false);
  }
  if (t.name != expectText) {
    fprintf(stderr, "FAIL: '%s' token text '%s' (want '%s')\n", src, t.name.c_str(), expectText);
    assert(false);
  }
  size_t parsed = 0;
  double v = 0.0;
  try {
    v = std::stod(t.name, &parsed);
  } catch (const std::exception &ex) {
    fprintf(stderr, "FAIL: '%s' stod threw: %s\n", src, ex.what());
    assert(false);
  }
  if (parsed != t.name.size()) {
    fprintf(stderr, "FAIL: '%s' stod consumed %zu of %zu\n", src, parsed, t.name.size());
    assert(false);
  }
  if (tolerance == 0.0) {
    if (v != expectValue) {
      fprintf(stderr, "FAIL: '%s' value %.17g (want %.17g)\n", src, v, expectValue);
      assert(false);
    }
  } else if (std::fabs(v - expectValue) > tolerance) {
    fprintf(stderr, "FAIL: '%s' value %.17g (want %.17g +- %g)\n", src, v, expectValue, tolerance);
    assert(false);
  }
}

void ExpectInt(const char *src, const char *expectText) {
  Token t = Lex(src);
  if (t.type != TokenType_Literal) {
    fprintf(stderr, "FAIL: '%s' type=%d (want TokenType_Literal)\n", src, static_cast<int>(t.type));
    assert(false);
  }
  if (t.data.lt != LiteralId_int) {
    fprintf(stderr, "FAIL: '%s' lt=%s (want int)\n", src, ToStr(t.data.lt));
    assert(false);
  }
  if (t.name != expectText) {
    fprintf(stderr, "FAIL: '%s' token text '%s' (want '%s')\n", src, t.name.c_str(), expectText);
    assert(false);
  }
}

void ExpectTokenLen(const char *src, size_t expectLen) {
  Token t = Lex(src);
  if (static_cast<size_t>(t.len) != expectLen) {
    fprintf(stderr, "FAIL: '%s' span len %zu (want %zu)\n", src, t.len, expectLen);
    assert(false);
  }
}

void TestBasicExponentForms() {
  // The original repro: 1e18 must be ONE float token, not int 1 + ident e18.
  ExpectFloat("1e18", "1e18", 1e18);
  ExpectFloat("1.5e-3", "1.5e-3", 0.0015);
  ExpectFloat("2E+3", "2E+3", 2000.0);
  ExpectFloat("5e0", "5e0", 5.0);
  ExpectFloat("0e0", "0e0", 0.0);
  ExpectFloat("1E18", "1E18", 1e18);
  ExpectFloat("123.456e78", "123.456e78", 1.23456e80);
  ExpectFloat("7e-2", "7e-2", 0.07);
  ExpectFloat("42e+1", "42e+1", 420.0);
  // Large negative exponent: subnormal-ish but in range.
  ExpectFloat("1e-300", "1e-300", 1e-300, 1e-315);
}

void TestExponentWithoutDot() {
  // Exponent presence makes the token float even with no dot.
  Token t = Lex("1e18");
  if (t.data.lt != LiteralId_float) {
    fprintf(stderr, "FAIL: 1e18 must be float without a dot\n");
    assert(false);
  }
}

void TestTrailingBehavior() {
  // Span must end exactly at the exponent tail: "1e18.toString()" keeps
  // the method call out of the literal.
  ExpectTokenLen("1e18.toString()", 4);
  ExpectTokenLen("1.5e-3)", 6);
  ExpectTokenLen("2E+3,", 4);
  // Whitespace terminates the literal.
  ExpectTokenLen("1e18 ", 4);
}

void TestIncompleteExponentRejected() {
  // Owner-approved strict rule (digit-identifier glue): an identifier
  // character glued to digits is ONE malformed literal, not an int plus a
  // bare-name statement. The earlier int+identifier fallback for incomplete
  // exponents is gone; these all produce TokenType_InvalidString with the
  // ready-made "invalid numeric literal" message (DigitIdentifierGlue,
  // lang/c/lexer/literal.cc). The span covers the digits plus the first
  // glued character.
  for (const char *src : {"1e", "1e+", "1e-", "1excel", "1E"}) {
    Token t = Lex(src);
    if (t.type != TokenType_InvalidString) {
      fprintf(stderr, "FAIL: '%s' type=%d (want TokenType_InvalidString)\n", src, static_cast<int>(t.type));
      assert(false);
    }
    if (t.name.find("invalid numeric literal") == std::string::npos) {
      fprintf(stderr, "FAIL: '%s' message '%s' (want invalid numeric literal)\n", src, t.name.c_str());
      assert(false);
    }
    ExpectTokenLen(src, 2);
  }
  // "e18" alone is an identifier, not a literal: FindLiteral returns End at
  // this position and the lexer dispatches to GetIdentifier.
  Token t = Lex("e18");
  if (t.type != TokenType_End) {
    fprintf(stderr, "FAIL: 'e18' must not lex as a literal (type=%d)\n", static_cast<int>(t.type));
    assert(false);
  }
}

void TestPlainFormsUnchanged() {
  // Pre-existing decimal behavior must be untouched.
  ExpectInt("42", "42");
  ExpectInt("0", "0");
  ExpectInt("007", "007");  // leading-zero validation is a compiler concern
  ExpectFloat("3.14", "3.14", 3.14);
  ExpectFloat("0.001", "0.001", 0.001);
}

void TestTrailingDotRejected() {
  // Owner-approved strict rule: digits followed by '.' whose
  // next char is not a digit is a compile error, not int + dangling '.'.
  // This changed two previously-pinned spans:
  //   "1.toString()" used to lex as int 1 + '.' + ident (runtime TypeError
  //   later; int literals have no methods anyway)
  //   "1." used to lex as int 1 + dangling '.'
  // Both now produce TokenType_InvalidString with the ready-made message.
  for (const char *src : {"1.toString()", "1.", "1.2.3"}) {
    Token t = Lex(src);
    if (t.type != TokenType_InvalidString) {
      fprintf(stderr, "FAIL: '%s' type=%d (want TokenType_InvalidString)\n", src, static_cast<int>(t.type));
      assert(false);
    }
    if (t.name.find("invalid float literal") == std::string::npos) {
      fprintf(stderr, "FAIL: '%s' message '%s' (want invalid float literal)\n", src, t.name.c_str());
      assert(false);
    }
  }
}

void TestHexUnaffected() {
  // Hex literals are matched before decimals; 'E' there is a hex digit.
  Token t = Lex("0x1E");
  if (t.type != TokenType_Literal || t.data.lt != LiteralId_int) {
    fprintf(stderr, "FAIL: 0x1E must stay a hex int (type=%d lt=%s)\n", static_cast<int>(t.type), ToStr(t.data.lt));
    assert(false);
  }
  if (t.name != "0x1E") {
    fprintf(stderr, "FAIL: hex token text '%s'\n", t.name.c_str());
    assert(false);
  }
}

void TestTypeAnnotationSuffix() {
  // ": float" style annotation after the literal must not be swallowed.
  ExpectTokenLen("1e18 : float", 4);
  ExpectTokenLen("3.14 : float", 4);
}

}  // namespace

int main() {
  TestBasicExponentForms();
  TestExponentWithoutDot();
  TestTrailingBehavior();
  TestIncompleteExponentRejected();
  TestPlainFormsUnchanged();
  TestTrailingDotRejected();
  TestHexUnaffected();
  TestTypeAnnotationSuffix();
  fprintf(stderr, "lexer scientific-notation UT passed\n");
  return 0;
}
