// Unit tests for the als JSON-RPC layer (lang/lsp/jsonrpc.cc): framing,
// message parsing, and serialization. Framed IO is exercised through a
// real file descriptor (a temp file), which is what stdio boils down to.

#include "lsp/formatter.h"
#include "lsp/jsonrpc.h"

using namespace lang::lsp;

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <io.h>
#define ALS_OPEN_READ(path) _open(path, 0x8000 /*_O_RDONLY*/)
#else
#include <fcntl.h>
#include <unistd.h>
#define ALS_OPEN_READ(path) open(path, O_RDONLY)
#endif

using namespace lang::lsp::jsonrpc;

namespace {

std::string TempPath(const char *tag) {
  static int seq = 0;
  ++seq;
#ifdef _WIN32
  return std::string("als_ut_") + tag + "_" + std::to_string(seq) + ".tmp";
#else
  return std::string("/tmp/als_ut_") + tag + "_" + std::to_string(seq) + ".tmp";
#endif
}

// Serialize a text through WriteText into a file, then parse it back with
// ReadMessage from the same path, returning the parsed Message.
Message RoundTrip(const std::string &text) {
  const std::string path = TempPath("frame");
  FILE *f = fopen(path.c_str(), "wb");
  assert(f != nullptr);
  const bool wrote = WriteText(fileno(f), text);
  assert(wrote);
  fclose(f);

  const int fd = ALS_OPEN_READ(path.c_str());
  assert(fd >= 0);
  Message msg;
  std::string err;
  const bool ok = ReadMessage(fd, &msg, &err);
#ifdef _WIN32
  _close(fd);
#else
  close(fd);
#endif
  remove(path.c_str());
  assert(ok);
  assert(err.empty());
  return msg;
}

void TestFramingRoundTrip() {
  Message msg = RoundTrip("{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"initialize\",\"params\":{\"x\":1}}");
  assert(msg.isValid);
  assert(msg.hasId);
  assert(msg.id == 7);
  assert(msg.method == "initialize");
  assert(msg.params != nullptr);
  assert(GetIntField(msg.params.get(), "x", 0) == 1);
}

void TestNotificationNoId() {
  Message msg = RoundTrip("{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{}}");
  assert(msg.isValid);
  assert(!msg.hasId);
  assert(msg.method == "textDocument/didOpen");
}

void TestMalformedJson() {
  const std::string path = TempPath("bad");
  FILE *f = fopen(path.c_str(), "wb");
  assert(f != nullptr);
  const bool wrote = WriteText(fileno(f), "{not json");
  assert(wrote);
  fclose(f);
  const int fd = ALS_OPEN_READ(path.c_str());
  assert(fd >= 0);
  Message msg;
  std::string err;
  const bool ok = ReadMessage(fd, &msg, &err);
#ifdef _WIN32
  _close(fd);
#else
  close(fd);
#endif
  remove(path.c_str());
  assert(!ok);
  assert(!err.empty());
}

void TestBuilders() {
  const std::string resp = MakeResponseText(3, nullptr);
  assert(resp.find("\"id\":3") != std::string::npos);
  assert(resp.find("\"result\"") != std::string::npos);
  assert(resp.find("\"jsonrpc\":\"2.0\"") != std::string::npos);

  const std::string errResp = MakeErrorResponseText(9, -32601, "nope");
  assert(errResp.find("-32601") != std::string::npos);
  assert(errResp.find("nope") != std::string::npos);

  const std::string note = MakeNotificationText("textDocument/publishDiagnostics", nullptr);
  assert(note.find("publishDiagnostics") != std::string::npos);
  assert(note.find("\"id\"") == std::string::npos);
}

void TestAccessors() {
  JsonPtr tree = ParseJson("{\"s\":\"str\",\"i\":42,\"b\":true,\"nested\":{\"k\":\"v\"}}", nullptr);
  assert(tree != nullptr);
  const char *s = GetStringField(tree.get(), "s");
  assert(s != nullptr && std::strcmp(s, "str") == 0);
  assert(GetIntField(tree.get(), "i", 0) == 42);
  assert(GetBoolField(tree.get(), "b", false));
  assert(GetStringField(tree.get(), "missing", "fb") != nullptr);
  assert(std::strcmp(GetStringField(tree.get(), "missing", "fb"), "fb") == 0);
  const cJSON *nested = GetObjectField(tree.get(), "nested");
  assert(nested != nullptr);
  const char *v = GetStringField(nested, "k");
  assert(v != nullptr && std::strcmp(v, "v") == 0);
}

}  // namespace

std::vector<FormatToken> Lex(const std::string &text) {
  std::vector<FormatToken> tokens;
  std::string err;
  const bool ok = LexForFormat(text, "<formatter-ut>", &tokens, &err);
  if (!ok) {
    fprintf(stderr, "FAIL: LexForFormat failed: %s\n", err.c_str());
    assert(false);
  }
  return tokens;
}

std::string Format(const std::string &text) {
  const std::vector<FormatToken> tokens = Lex(text);
  return FormatDocument(text, tokens);
}

void ExpectFormat(const char *name, const std::string &input, const std::string &want) {
  const std::string got = Format(input);
  if (got != want) {
    fprintf(stderr, "FAIL: %s\n  input:    %s\n  want:     %s\n  got:      %s\n", name, input.c_str(), want.c_str(),
            got.c_str());
    assert(false);
  }
  // Red line: idempotency.
  const std::string again = Format(got);
  if (again != got) {
    fprintf(stderr, "FAIL: %s not idempotent\n  first:  %s\n  second: %s\n", name, got.c_str(), again.c_str());
    assert(false);
  }
}

void TestBasicIndentAndBraces() {
  ExpectFormat("indent", "function add(a, b) {\nreturn a + b\n}\n", "function add(a, b) {\n    return a + b\n}\n");
  ExpectFormat("nested", "if x {\nif y {\nz = 1\n}\n}\n", "if x {\n    if y {\n        z = 1\n    }\n}\n");
}

void TestSingleLineBlockPreserved() { ExpectFormat("single-line block", "if x { return 1 }\n", "if x { return 1 }\n"); }

void TestSpacingRules() {
  ExpectFormat("comma", "function f(a,b) {\n}\n", "function f(a, b) {\n}\n");
  ExpectFormat("binary op", "x=1+2\n", "x = 1 + 2\n");
  ExpectFormat("unary minus", "x = -1\n", "x = -1\n");
  ExpectFormat("call parens", "y = f(1,2)\n", "y = f(1, 2)\n");
  ExpectFormat("attribute", "y = a.b\n", "y = a.b\n");
  ExpectFormat("slice compact", "y = s[1:3]\n", "y = s[1:3]\n");
  ExpectFormat("annotation spaced", "x : int = 5\n", "x : int = 5\n");
  ExpectFormat("ternary spaced", "y = a ? b : c\n", "y = a ? b : c\n");
}

void TestCommentsPreserved() {
  ExpectFormat("line comment", "# header\nx = 1\n", "# header\nx = 1\n");
  ExpectFormat("trailing comment", "x = 1 # note\n", "x = 1 # note\n");
  ExpectFormat("block comment", "/* multi\nline */\nx = 1\n", "/* multi\nline */\nx = 1\n");
  // Comment content is byte-preserved (red line).
  const std::string messy = "x = 1                            # far away\n";
  const std::string out = Format(messy);
  if (out.find("# far away") == std::string::npos) {
    fprintf(stderr, "FAIL: comment content lost: %s\n", out.c_str());
    assert(false);
  }
}

void TestBlankLinesPreserved() {
  ExpectFormat("blank line", "x = 1\n\ny = 2\n", "x = 1\n\ny = 2\n");
  ExpectFormat("two blank lines", "x = 1\n\n\ny = 2\n", "x = 1\n\n\ny = 2\n");
}

void TestStringFidelity() {
  // Original slices: quotes and escapes are never re-encoded.
  ExpectFormat("double quotes", "x = \"a b\"\n", "x = \"a b\"\n");
  ExpectFormat("single quotes stay", "x = 'abc'\n", "x = 'abc'\n");
  ExpectFormat("escapes stay", "x = \"a\\tb\"\n", "x = \"a\\tb\"\n");
  ExpectFormat("f-string stays", "x = %\"hi {name}\"\n", "x = %\"hi {name}\"\n");
}

void TestElseStyle() {
  ExpectFormat("else on brace line", "if x {\ny = 1\n} else {\nz = 2\n}\n",
               "if x {\n    y = 1\n} else {\n    z = 2\n}\n");
  ExpectFormat("elif chain", "if x {\ny = 1\n} elif z {\nw = 2\n}\n", "if x {\n    y = 1\n} elif z {\n    w = 2\n}\n");
}

void TestNoLongLineRewrap() {
  const std::string longLine = "x = \"" + std::string(200, 'a') + "\"\n";
  ExpectFormat("long line untouched", longLine, longLine);
}

void TestRangeFormatting() {
  const std::string text = "x = 1\ny = s[  1:3 ]\nz = 3\n";
  const std::vector<FormatToken> tokens = Lex(text);
  const std::string got = FormatLineRange(text, tokens, 2, 2);
  if (got != "y = s[1:3]\n") {
    fprintf(stderr, "FAIL: range format got '%s'\n", got.c_str());
    assert(false);
  }
}

void TestDeclinesBrokenInput() {
  std::vector<FormatToken> tokens;
  std::string err;
  if (LexForFormat("x = \"unterminated\n", "<formatter-ut>", &tokens, &err)) {
    fprintf(stderr, "FAIL: broken input must be declined\n");
    assert(false);
  }
}
int main() {
  TestFramingRoundTrip();
  TestNotificationNoId();
  TestMalformedJson();
  TestBuilders();
  TestAccessors();
  TestBasicIndentAndBraces();
  TestSingleLineBlockPreserved();
  TestSpacingRules();
  TestCommentsPreserved();
  TestBlankLinesPreserved();
  TestStringFidelity();
  TestElseStyle();
  TestNoLongLineRewrap();
  TestRangeFormatting();
  TestDeclinesBrokenInput();
  fprintf(stderr, "lsp jsonrpc + formatter UT passed\n");
  return 0;
}
