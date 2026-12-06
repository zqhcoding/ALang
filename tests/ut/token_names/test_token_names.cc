// Unit test for the lexer token-name table (lang/c/lexer/token.cc ToStr):
// the _tokensStr initializer list must carry exactly one label per TokenType
// enumerator. A missing comma between adjacent string literals concatenates
// them, the array ends up one entry short, and ToStr(TokenType_End) reads
// past the array; the guard pins the boundary labels so that shape fails
// loudly here instead of surfacing as garbage in diagnostics.

#include <cassert>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>

#include "lexer/token.h"

using lang::lexer::Token;
using lang::lexer::TokenType;
using lang::lexer::TokenType_End;
using lang::lexer::TokenType_InvalidString;
using lang::lexer::ToStr;

static void CheckNullToken() { assert(std::strcmp(ToStr(nullptr), "Token[null]") == 0); }

static void CheckEveryEnumHasLabel() {
  // End is the last enumerator; every value below it must stringify to a
  // distinct non-empty label (no gaps, no concatenated entries).
  std::set<std::string> seen;
  for (int v = 0; v <= static_cast<int>(TokenType_End); ++v) {
    Token t{};
    t.type = static_cast<TokenType>(v);
    const char *label = ToStr(&t);
    assert(label != nullptr);
    assert(std::strcmp(label, "Token[null]") != 0);
    assert(std::strlen(label) > 0);
    assert(seen.insert(label).second && "duplicate label in the token-name table");
  }
  assert(seen.size() == static_cast<size_t>(TokenType_End) + 1);
}

static void CheckBoundaryLabels() {
  Token end{};
  end.type = TokenType_End;
  assert(std::strcmp(ToStr(&end), "End") == 0);
  Token invalid{};
  invalid.type = TokenType_InvalidString;
  assert(std::strcmp(ToStr(&invalid), "InvalidStr") == 0);
}

int main() {
  CheckNullToken();
  CheckEveryEnumHasLabel();
  CheckBoundaryLabels();
  printf("token names UT passed\n");
  return 0;
}
