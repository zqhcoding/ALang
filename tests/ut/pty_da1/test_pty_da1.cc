// Unit tests for the ConPTY DA1 handshake registry (modules/pty/da1_handshake.cc).
//
// Contract: a DA1 query (ESC[c) observed in the pty OUTPUT stream - including
// a query split across two read chunks - is answered exactly once (ESC[?6c)
// on the pty input pipe. ConPTY consumes only the first response and passes
// every later one through into the child's console input buffer as raw
// keystroke bytes, so a second answer is always pollution; the registry
// answers at most once per pty. The blind startup burst this module used to
// run is removed (its post-parser writes were the pollution source); there
// is no burst API anymore.
//
// Each case registers a fresh anonymous pipe pair as the "pty input pipe":
// the registry writes through the write end, the test asserts on the bytes
// readable from the read end. Windows-only (ConPTY layer does not exist on
// POSIX; on other platforms this binary is a no-op skip).
#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>

#include "../../../modules/pty/da1_handshake.h"

#include <cstdio>
#include <cstring>
#include <string>

static int g_failures = 0;

#define CHECK(cond)                                               \
  do {                                                            \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      g_failures++;                                               \
    }                                                             \
  } while (0)

static const char kDa1Response[] = "\x1b[?6c";

// A registered pipe pair keyed by a unique stack address per case.
struct Fixture {
  HANDLE readEnd = nullptr;
  void *key = nullptr;

  explicit Fixture(int id) {
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = FALSE;
    sa.lpSecurityDescriptor = nullptr;
    HANDLE writeEnd = nullptr;
    CHECK(CreatePipe(&readEnd, &writeEnd, &sa, 0));
    key = &id;  // unique per case (each case has its own stack slot)
    Da1Register(key, writeEnd);
  }
  ~Fixture() { Da1Unregister(key); }
};

// Drains whatever the registry wrote; returns the bytes as a std::string.
static std::string DrainReadable(HANDLE readEnd) {
  std::string out;
  DWORD avail = 0;
  while (PeekNamedPipe(readEnd, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
    char buf[256];
    DWORD n = 0;
    if (!ReadFile(readEnd, buf, static_cast<DWORD>(sizeof(buf)), &n, nullptr) || n == 0) {
      break;
    }
    out.append(buf, n);
    if (out.size() > 4096) {
      break;  // defensive: never loop forever on a runaway writer
    }
  }
  return out;
}

static void TestFullQueryInSingleChunk() {
  Fixture fx(1);
  const char chunk[] = "xx\x1b[cy";
  bool answered = Da1OnOutputChunk(fx.key, chunk, (int)sizeof(chunk) - 1);
  CHECK(answered);
  CHECK(DrainReadable(fx.readEnd) == kDa1Response);
}

static void TestNoQueryNoWrite() {
  Fixture fx(2);
  CHECK(!Da1OnOutputChunk(fx.key, "hello world", 11));
  CHECK(DrainReadable(fx.readEnd).empty());
}

static void TestQuerySplitOneByteTail() {
  Fixture fx(3);
  CHECK(!Da1OnOutputChunk(fx.key, "abc\x1b", 4));
  CHECK(DrainReadable(fx.readEnd).empty());
  CHECK(Da1OnOutputChunk(fx.key, "[c", 2));
  CHECK(DrainReadable(fx.readEnd) == kDa1Response);
}

static void TestQuerySplitTwoByteTail() {
  Fixture fx(4);
  CHECK(!Da1OnOutputChunk(fx.key, "abc\x1b[", 5));
  CHECK(DrainReadable(fx.readEnd).empty());
  CHECK(Da1OnOutputChunk(fx.key, "cdef", 4));
  CHECK(DrainReadable(fx.readEnd) == kDa1Response);
}

static void TestResponseEchoIsNotAQuery() {
  // An accepted answer may be echoed back through the output stream; it
  // must not re-trigger another answer (no feedback loop).
  Fixture fx(5);
  CHECK(!Da1OnOutputChunk(fx.key, "\x1b[?6c", 4));
  CHECK(DrainReadable(fx.readEnd).empty());
}

static void TestUnregisteredKeyIsSafe() {
  int unused = 0;
  void *key = &unused;
  CHECK(!Da1OnOutputChunk(key, "\x1b[c", 3));
  Da1Unregister(key);  // double unregister must not crash either
  CHECK(true);
}

static void TestTwoQueriesOneAnswer() {
  // Two query hits in one chunk: ConPTY consumes only the first response;
  // the registry answers exactly once (a second answer would pass through
  // into the child's input buffer as raw bytes).
  Fixture fx(6);
  const char chunk[] = "\x1b[cA\x1b[c";
  CHECK(Da1OnOutputChunk(fx.key, chunk, (int)sizeof(chunk) - 1));
  std::string got = DrainReadable(fx.readEnd);
  CHECK(got == kDa1Response);  // exactly one 5-byte answer
}

static void TestSecondQuerySuppressed() {
  // A later query hit (a re-emit, or a child query) must not produce a
  // second response: it would pass through ConPTY's consumed handshake gate.
  Fixture fx(7);
  CHECK(Da1OnOutputChunk(fx.key, "\x1b[c", 3));
  CHECK(DrainReadable(fx.readEnd) == kDa1Response);
  CHECK(Da1OnOutputChunk(fx.key, "xx\x1b[cyy", 7));
  CHECK(DrainReadable(fx.readEnd).empty());
}

static void TestTailDoesNotDoubleCount() {
  // The 3-byte query cannot fit inside the 2-byte tail, so a match found
  // must consume at least one byte of the new chunk - a chunk boundary
  // must never turn one query into two answers.
  Fixture fx(8);
  CHECK(!Da1OnOutputChunk(fx.key, "\x1b[", 2));
  CHECK(Da1OnOutputChunk(fx.key, "c", 1));
  CHECK(DrainReadable(fx.readEnd) == kDa1Response);  // exactly one answer
}

int main() {
  TestFullQueryInSingleChunk();
  TestNoQueryNoWrite();
  TestQuerySplitOneByteTail();
  TestQuerySplitTwoByteTail();
  TestResponseEchoIsNotAQuery();
  TestUnregisteredKeyIsSafe();
  TestTwoQueriesOneAnswer();
  TestSecondQuerySuppressed();
  TestTailDoesNotDoubleCount();
  if (g_failures == 0) {
    std::printf("PASS: pty_da1 handshake registry (%d cases)\n", 9);
    return 0;
  }
  std::printf("FAILED: pty_da1 handshake registry, %d check(s) failed\n", g_failures);
  return 1;
}

#else  // !_WIN32

#include <cstdio>
int main() {
  std::printf("SKIP (windows-only): pty_da1\n");
  return 0;
}

#endif  // _WIN32
