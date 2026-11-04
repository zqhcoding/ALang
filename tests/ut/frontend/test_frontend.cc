// two CJK codepoints then ! Unit tests for the reusable frontend facade (lang/c/frontend/):
// two CJK codepoints then ! ParseText/ParseFile diagnostics with recovery, token access, AST
// two CJK codepoints then ! availability, and the single-live-outcome pool contract. Links the
// two CJK codepoints then ! language archive (needs lexer+parser+compiler).

#include "lsp/frontend.h"
#include "lsp/position.h"

#include <cassert>
#include <cstdio>
#include <string>

using namespace lang::frontend;

namespace {

void TestCleanParse() {
  ParseOutcome out = ParseText("x = 1\ny = x + 2\n", "<ut-clean>");
  assert(out.module != nullptr);
  assert(!out.HasErrors());
  assert(out.sink.diags().empty());
  assert(out.tokens != nullptr && out.tokens->size() >= 8);
  assert(out.name() == "<ut-clean>");
  out.Close();
}

void TestRecoveryCollectsMultiple() {
  // two CJK codepoints then ! Two independent statement errors (stray closers cannot start an
  // two CJK codepoints then ! expression, so each fails locally): recovery reports both and still
  // two CJK codepoints then ! yields an AST for the surviving statements.
  ParseOutcome out = ParseText("a = 1\nx = )\nb = 2\ny = }\nc = 3\n", "<ut-multi>");
  assert(out.sink.diags().size() == 2);
  assert(out.HasErrors());
  // two CJK codepoints then ! The parse still produced a module (partial AST is the recovery
  // two CJK codepoints then ! contract for the language server).
  assert(out.module != nullptr);
  out.Close();
}

void TestNoRecoveryStopsAtFirst() {
  ParseOptions options;
  options.recovery = false;
  ParseOutcome out = ParseText("a = 1\nx = )\nb = 2\ny = }\nc = 3\n", "<ut-single>", options);
  assert(out.sink.diags().size() == 1);
  out.Close();
}

void TestLexerErrorSingleDiagnostic() {
  // two CJK codepoints then ! Lexer-level defects abort the scan at the first error (lexer recovery
  // two CJK codepoints then ! is out of M1 scope); the outcome still carries the one diagnostic.
  ParseOutcome out = ParseText("x = 1\ny = $\n", "<ut-lex>");
  assert(out.sink.diags().size() == 1);
  assert(out.sink.diags()[0].message.find("unrecognized character") != std::string::npos);
  assert(out.sink.diags()[0].line == 2);
  out.Close();
}

void TestDiagnosticCap() {
  std::string text;
  for (int i = 0; i < 80; ++i) {
    text += "v" + std::to_string(i) + " = )\n";
  }
  ParseOutcome out = ParseText(text, "<ut-cap>");
  assert(out.sink.diags().size() == kMaxDiagnostics);
  assert(out.sink.truncated());
  out.Close();
}

void TestPoolContract() {
  // two CJK codepoints then ! Two outcomes must not be alive at once; the second parse after Close
  // two CJK codepoints then ! works and the first is inert afterwards.
  ParseOutcome a = ParseText("x = 1\n", "<ut-pool-a>");
  assert(a.module != nullptr);
  a.Close();
  ParseOutcome b = ParseText("y = 2\n", "<ut-pool-b>");
  assert(b.module != nullptr);
  b.Close();
}

void TestSemanticPass() {
  ParseOptions options;
  options.semantic = true;
  // two CJK codepoints then ! Clean parse + type mismatch -> compiler diagnostic recorded.
  ParseOutcome out = ParseText("x : int = 5\nx = \"str\"\n", "<ut-sema>", options);
  assert(out.sink.diags().size() == 1);
  assert(out.sink.diags()[0].message.find("type mismatch") != std::string::npos);
  out.Close();
  // two CJK codepoints then ! Semantic pass is skipped when the parse already failed.
  ParseOutcome bad = ParseText("x = 1 +\nx = \"s\"\n", "<ut-sema-bad>", options);
  assert(bad.sink.diags().size() == 1);
  bad.Close();
}

void TestParseFileMissing() {
  ParseOutcome out = ParseFile("/nonexistent/definitely/missing.al");
  assert(out.module == nullptr);
  assert(out.sink.diags().size() == 1);
  assert(out.sink.diags()[0].message.find("fail to open file") != std::string::npos);
  out.Close();
}

// two CJK codepoints then ! ---- position encoding -----------------------------------------------------

void TestLineTable() {
  const std::string text = "abc\r\ndef\nghi";
  LineTable lines(text);
  assert(lines.LineCount() == 3);
  assert(lines.LineStart(0) == 0);
  assert(lines.LineStart(1) == 5);
  assert(lines.LineStart(2) == 9);
  // two CJK codepoints then ! '\r' belongs to the terminator, not the content.
  assert(lines.LineText(0) == "abc");
  assert(lines.LineText(1) == "def");
  assert(lines.LineText(2) == "ghi");
  assert(lines.LineOfByteOffset(0) == 0);
  assert(lines.LineOfByteOffset(4) == 0);
  assert(lines.LineOfByteOffset(5) == 1);
  assert(lines.LineOfByteOffset(12) == 2);
}

void TestUtf8PassThrough() {
  // two CJK codepoints then ! utf-8 encoding: byte columns are character columns.
  const std::string line = "x = \"hello\"";
  assert(ByteColToCharCol(line, 4, CharEncoding::Utf8) == 4);
  assert(CharColToByteCol(line, 4, CharEncoding::Utf8) == 4);
}

void TestUtf16Conversion() {
  // two CJK codepoints then ! ASCII prefix + CJK: each CJK codepoint is 3 UTF-8 bytes but 1 UTF-16
  // two CJK codepoints then ! unit.
  const std::string line = "\xe4\xbd\xa0\xe5\xa5\xbd!";  // two CJK codepoints then !
  // two CJK codepoints then ! Byte col 6 = end of the second codepoint.
  assert(ByteColToCharCol(line, 6, CharEncoding::Utf16) == 2);
  assert(ByteColToCharCol(line, 3, CharEncoding::Utf16) == 1);
  assert(ByteColToCharCol(line, 7, CharEncoding::Utf16) == 3);
  assert(CharColToByteCol(line, 2, CharEncoding::Utf16) == 6);
  assert(CharColToByteCol(line, 1, CharEncoding::Utf16) == 3);
  assert(LineCharLength(line, CharEncoding::Utf16) == 3);
  assert(LineCharLength(line, CharEncoding::Utf8) == 7);
}

void TestUtf16Astral() {
  // two CJK codepoints then ! U+1F600 is 4 UTF-8 bytes and 2 UTF-16 units (surrogate pair).
  const std::string line = "\xf0\x9f\x98\x80x";  // two CJK codepoints then ! emoji + 'x'
  assert(ByteColToCharCol(line, 4, CharEncoding::Utf16) == 2);
  assert(ByteColToCharCol(line, 5, CharEncoding::Utf16) == 3);
  assert(CharColToByteCol(line, 2, CharEncoding::Utf16) == 4);
  assert(CharColToByteCol(line, 3, CharEncoding::Utf16) == 5);
}

void TestInvalidBytesTolerated() {
  const std::string line =
    "a\xff"
    "b";  // two CJK codepoints then ! one invalid byte
  assert(ByteColToCharCol(line, 2, CharEncoding::Utf16) == 2);
  assert(ByteColToCharCol(line, 3, CharEncoding::Utf16) == 3);
  assert(CharColToByteCol(line, 2, CharEncoding::Utf16) == 2);
}

void TestClamping() {
  const std::string line = "abc";
  assert(ByteColToCharCol(line, 100, CharEncoding::Utf16) == 3);
  assert(CharColToByteCol(line, 100, CharEncoding::Utf16) == 3);
}

}  // namespace

int main() {
  TestCleanParse();
  TestRecoveryCollectsMultiple();
  TestNoRecoveryStopsAtFirst();
  TestLexerErrorSingleDiagnostic();
  TestDiagnosticCap();
  TestPoolContract();
  TestSemanticPass();
  TestParseFileMissing();
  TestLineTable();
  TestUtf8PassThrough();
  TestUtf16Conversion();
  TestUtf16Astral();
  TestInvalidBytesTolerated();
  TestClamping();
  fprintf(stderr, "frontend UT passed\n");
  return 0;
}
