// Unit tests for the cross-chunk stream-head UTF-8 BOM strip state machine
// (lang/c/vm/stdin_bom.h, VM::StripStdinBomCrossChunk).
//
// Windows byte-mode pipes deliver ReadFile completions with only the bytes
// buffered at that moment, so the 3-byte BOM (EF BB BF) can arrive split across
// reads; a per-chunk prefix test cannot reassemble it and the BOM leaks into
// the first line. This tests the pure decision matrix directly: full BOM,
// every split shape, non-BOM fake prefixes, mid-stream BOMs (must survive),
// and EOF flushing. The header is self-contained, so no language runtime is
// linked (same build contract as tests/ut/lexer). Hex escapes are kept in
// their own literals and concatenated at runtime: MSVC consumes every hex
// digit after \x, so contiguous escapes must not touch plain hex characters.

#include "vm/stdin_bom.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

namespace {

// Escape-only literals (BOM bytes and a leading fake-BOM EF), safe cross-ABI.
const std::string kBom3 = "\xEF\xBB\xBF";
const std::string kBom2 = "\xEF\xBB";
const std::string kBom1 = "\xEF";
const std::string kEfFake = "\xEF";

// Hex-encode `s` so binary inputs (EF BB BF / 0xEF) print unambiguously.
std::string Hex(const std::string &s) {
  std::string out;
  out.reserve(s.size() * 2);
  static const char kDigits[] = "0123456789ABCDEF";
  for (unsigned char c : s) {
    out.push_back(kDigits[c >> 4]);
    out.push_back(kDigits[c & 0xF]);
  }
  return out;
}

// Feed `chunks` through a fresh state, concatenating the non-empty outputs
// exactly as the caller pushes them, and require the joined stream equals
// `expect`. Optionally supply `expectFeeds`, the exact per-chunk non-empty
// outputs (validates split/re-emit boundaries, not just the join).
void FeedAndAssert(const std::vector<std::string> &chunks, const std::string &expect,
                   const std::vector<std::string> &expectFeeds = {}) {
  lang::vm::StdinBomStreamState state;
  std::string joined;
  std::vector<std::string> feeds;
  for (const std::string &c : chunks) {
    std::string chunk = c;
    state.Strip(chunk);
    if (!chunk.empty()) {
      joined += chunk;
      feeds.push_back(chunk);
    }
  }
  if (joined != expect) {
    fprintf(stderr, "FAIL: join '%s' (want '%s')\n", Hex(joined).c_str(), Hex(expect).c_str());
    assert(false);
  }
  if (!expectFeeds.empty() && feeds != expectFeeds) {
    fprintf(stderr, "FAIL: feed boundaries differ from expectations (%zu vs %zu feeds)\n", feeds.size(),
            expectFeeds.size());
    assert(false);
  }
}

// EOF semantics: a prefix held when the stream ends must be flushed as data
// (FlushPending) so the caller can push it before the EOF sentinel.
void TestEofFlush() {
  {
    lang::vm::StdinBomStreamState state;
    std::string chunk = kBom2;
    state.Strip(chunk);
    if (!chunk.empty()) {
      fprintf(stderr, "FAIL: 2-byte BOM prefix must be held (got '%s')\n", Hex(chunk).c_str());
      assert(false);
    }
    std::string out;
    if (!state.FlushPending(out)) {
      fprintf(stderr, "FAIL: EOF with held prefix must flush\n");
      assert(false);
    }
    if (out != kBom2) {
      fprintf(stderr, "FAIL: EOF flush '%s' (want 'EFBB')\n", Hex(out).c_str());
      assert(false);
    }
    // A subsequent flush / strip after EOF flushes nothing and passes through.
    std::string empty;
    if (state.FlushPending(empty)) {
      fprintf(stderr, "FAIL: second EOF flush must be empty\n");
      assert(false);
    }
    std::string tail = "rest";
    state.Strip(tail);
    if (tail != "rest") {
      fprintf(stderr, "FAIL: post-EOF strip must pass through '%s'\n", Hex(tail).c_str());
      assert(false);
    }
  }
  {
    // No prefix held: EOF flush is a no-op (no spurious data emitted).
    lang::vm::StdinBomStreamState state;
    std::string out;
    if (state.FlushPending(out)) {
      fprintf(stderr, "FAIL: EOF flush with empty head must be a no-op\n");
      assert(false);
    }
  }
  {
    // A 1-byte EF prefix at EOF flushes the byte back as data.
    lang::vm::StdinBomStreamState state;
    std::string chunk = kBom1;
    state.Strip(chunk);
    std::string out;
    state.FlushPending(out);
    if (out != kBom1) {
      fprintf(stderr, "FAIL: EOF flush '%s' (want 'EF')\n", Hex(out).c_str());
      assert(false);
    }
  }
}

void TestBomWholeChunk() {
  FeedAndAssert({kBom3 + "l1\n"}, "l1\n");
  FeedAndAssert({kBom3 + "bom-line\ntail"}, "bom-line\ntail");
  // BOM-only stream: strips to nothing (the caller skips the pushed-empty),
  // which is the .NET preamble-then-close shape that must not become EOF.
  FeedAndAssert({kBom3}, "");
  FeedAndAssert({kBom3, ""}, "");
}

void TestBomSplitReads() {
  // The observed Windows suite failure: ReadFile 2 bytes, then the rest.
  FeedAndAssert({kBom2, std::string("\xBF") + "bom-line\ntail"}, "bom-line\ntail");
  // 1+2, 2+1, 3-way, and byte-at-a-time splits.
  FeedAndAssert({kBom1, std::string("\xBB\xBF") + "bom-line\ntail"}, "bom-line\ntail");
  FeedAndAssert({std::string("\xEF\xBB"), std::string("\xBF") + "bom-line\ntail"}, "bom-line\ntail");
  FeedAndAssert({kBom1, "\xBB", std::string("\xBF") + "bom\n"}, "bom\n");
  FeedAndAssert({kBom1, "\xBB", "\xBF", "bom\n"}, "bom\n");
  // BOM bytes glued onto data frames with an empty poll chunk in between.
  FeedAndAssert({kBom1, "", "\xBB", std::string("\xBF") + "bom\n"}, "bom\n");
}

void TestNoBom() {
  FeedAndAssert({"hello\n"}, "hello\n");
  // Mid-stream splits must pass through byte-identically (no rebuffering).
  FeedAndAssert({"he", "llo\n"}, "hello\n");
  FeedAndAssert({kEfFake + "\x42"}, kEfFake + "\x42");  // EF then non-BOM 0x42
}

void TestFakeBomLeading0xEF() {
  // First byte EF but no BOM: every byte is real data.
  FeedAndAssert({kEfFake + "hi\n"}, kEfFake + "hi\n");
  FeedAndAssert({kEfFake + "\xBB\x41x\n"}, kEfFake + "\xBB\x41x\n");
  // 1-byte EF prefix held, then rejected: re-emitted before the data.
  FeedAndAssert({kBom1, "b\n"}, kEfFake + "b\n", {kEfFake + "b\n"});
  // 2-byte EF BB prefix held, then rejected.
  FeedAndAssert({kBom2, "X\n"}, kEfFake + "\xBBX\n", {kEfFake + "\xBBX\n"});
  // Held prefix becomes several EF bytes: re-emitted exactly once.
  FeedAndAssert({kBom1, kEfFake + std::string("\xEF") + "b\n"}, kEfFake + kEfFake + kEfFake + "b\n");
}

void TestMidStreamBomSurvives() {
  // Only the stream head BOM is stripped; a later BOM mid-stream is data.
  FeedAndAssert({kBom3 + "a\n" + kBom3 + "b\n"}, "a\n" + kBom3 + "b\n");
  // Once decided (no BOM), later EF-heavy chunks pass through untouched.
  FeedAndAssert({"x", kBom3 + "b\n"}, "x" + kBom3 + "b\n");
  // Once a real BOM is consumed, later chunks with BOM prefixes pass raw.
  FeedAndAssert({kBom3, kBom3 + "b\n"}, kBom3 + "b\n");
}

}  // namespace

int main() {
  TestBomWholeChunk();
  TestBomSplitReads();
  TestNoBom();
  TestFakeBomLeading0xEF();
  TestMidStreamBomSurvives();
  TestEofFlush();
  fprintf(stderr, "stdin_bom UT passed\n");
  return 0;
}
