// Unit test for the parser nesting-depth limit and the shared
// env-limit resolver (AL_PARSE_DEPTH / AL_RECURSION_LIMIT):
//  - exact boundary semantics (999/1000/1001 nested parens at default 1000)
//  - policy: with SetExitOnParseError(false) the limit throws
//    std::runtime_error (eval/debug.printExpr path), it never exits
//  - message carries the effective limit
//  - ResolveEnvLimit: valid / invalid / empty / over-cap values

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

#include "common/env_limits.h"
#include "parser/parser.h"

using lang::ResolveEnvLimit;

namespace {

std::string NestedParens(int depth) {
  return "x = " + std::string(depth, '(') + "1" + std::string(depth, ')') + "\n";
}

// Parse `source`; returns the thrown error message, or "" when parsing
// succeeded. Uses the embedded-eval policy (throw, never exit).
std::string ParseErrorOf(const std::string &source) {
  lang::lexer::Lexer lexer(source.c_str(), "<ut-parse-depth>");
  lang::parser::Parser parser(&lexer);
  parser.SetExitOnParseError(false);
  try {
    parser.ParseCode();
  } catch (const std::runtime_error &e) {
    return e.what();
  }
  return "";
}

void TestBoundary() {
  // Default limit is 1000 expression levels. Each paren level costs one
  // ParseExpr frame and the innermost literal one more, so 999 parens pass
  // (depth 1000) and 1000 parens throw (depth 1001).
  assert(ParseErrorOf(NestedParens(998)).empty());
  assert(ParseErrorOf(NestedParens(999)).empty());
  const std::string err = ParseErrorOf(NestedParens(1000));
  assert(!err.empty());
  assert(err.find("nesting too deep") != std::string::npos);
  assert(err.find("(limit 1000)") != std::string::npos);
  // Flat code is unaffected.
  assert(ParseErrorOf("x = 1 + 2 * 3\n").empty());
}

void TestStatementNesting() {
  // Statement bodies recurse through ParseStmts (stmtDepth_): 100-deep if
  // chains parse, 1200-deep hits the limit (1000 statement levels).
  std::string ok;
  for (int i = 0; i < 100; ++i) {
    ok += "if true { ";
  }
  ok += "x = 1";
  for (int i = 0; i < 100; ++i) {
    ok += " }";
  }
  ok += "\n";
  assert(ParseErrorOf(ok).empty());

  std::string deep;
  for (int i = 0; i < 1200; ++i) {
    deep += "if true { ";
  }
  deep += "x = 1";
  for (int i = 0; i < 1200; ++i) {
    deep += " }";
  }
  deep += "\n";
  const std::string err = ParseErrorOf(deep);
  assert(err.find("nesting too deep") != std::string::npos);
}

void TestResolveEnvLimit() {
  // Unset / empty -> default.
  setenv("AL_UT_LIMIT", "", 1);
  assert(ResolveEnvLimit("AL_UT_LIMIT", 777) == 777);
  unsetenv("AL_UT_LIMIT");
  assert(ResolveEnvLimit("AL_UT_LIMIT", 777) == 777);
  // Valid values pass through.
  setenv("AL_UT_LIMIT", "42", 1);
  assert(ResolveEnvLimit("AL_UT_LIMIT", 777) == 42);
  // Invalid: garbage, zero, negative, trailing junk, over cap -> default.
  setenv("AL_UT_LIMIT", "abc", 1);
  assert(ResolveEnvLimit("AL_UT_LIMIT", 777) == 777);
  setenv("AL_UT_LIMIT", "0", 1);
  assert(ResolveEnvLimit("AL_UT_LIMIT", 777) == 777);
  setenv("AL_UT_LIMIT", "-5", 1);
  assert(ResolveEnvLimit("AL_UT_LIMIT", 777) == 777);
  setenv("AL_UT_LIMIT", "12x", 1);
  assert(ResolveEnvLimit("AL_UT_LIMIT", 777) == 777);
  setenv("AL_UT_LIMIT", "1000001", 1);
  assert(ResolveEnvLimit("AL_UT_LIMIT", 777) == 777);
  unsetenv("AL_UT_LIMIT");
}

}  // namespace

int main() {
  TestBoundary();
  TestStatementNesting();
  TestResolveEnvLimit();
  printf("parser depth UT passed\n");
  return 0;
}
