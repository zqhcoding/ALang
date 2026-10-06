// Unit tests for the ConPTY DA1 handshake registry (modules/pty/da1_handshake.cc).
//
// Background: ConPTY does not deliver pty input to the child until the
// terminal host answers its device-attributes query. The historical
// implementation answered blindly (10 x 100ms burst after spawn); under load
// every answer landed outside that window and the child never received any
// input. These tests pin the replacement: a DA1 query (ESC[c) observed in the
// pty OUTPUT stream - including a query split across two read chunks - is
// answered once (ESC[?6c) on the pty input pipe, and the blind burst is
// stopped once the query-driven answer is out.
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

#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

static int g_failures = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            g_failures++;                                               \
        }                                                               \
    } while (0)

static const char kDa1Response[] = "\x1b[?6c";

// A registered pipe pair keyed by a unique stack address per case.
struct Fixture {
    HANDLE readEnd = nullptr;
    std::shared_ptr<std::atomic<bool>> cancel;
    void *key = nullptr;

    explicit Fixture(int id) {
        SECURITY_ATTRIBUTES sa;
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = FALSE;
        sa.lpSecurityDescriptor = nullptr;
        HANDLE writeEnd = nullptr;
        CHECK(CreatePipe(&readEnd, &writeEnd, &sa, 0));
        cancel = std::make_shared<std::atomic<bool>>(false);
        key = &id;  // unique per case (each case has its own stack slot)
        Da1Register(key, writeEnd, cancel);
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
    CHECK(!Da1BurstTick(key));
    Da1CancelBurst(key);
    Da1Unregister(key);  // double unregister must not crash either
    CHECK(true);
}

static void TestTwoQueriesTwoAnswers() {
    Fixture fx(6);
    const char chunk[] = "\x1b[cA\x1b[c";
    CHECK(Da1OnOutputChunk(fx.key, chunk, (int)sizeof(chunk) - 1));
    std::string got = DrainReadable(fx.readEnd);
    CHECK(got.size() == 10);  // ESC [ ? 6 c -> 5 bytes per answer
    CHECK(got == std::string(kDa1Response) + kDa1Response);
}

static void TestAnswerStopsTheBurst() {
    Fixture fx(7);
    CHECK(Da1OnOutputChunk(fx.key, "\x1b[c", 3));
    CHECK(fx.cancel->load());
    DrainReadable(fx.readEnd);
    CHECK(!Da1BurstTick(fx.key));  // burst worker must stop after the answer
    CHECK(DrainReadable(fx.readEnd).empty());
}

static void TestBurstTickWritesWhileArmed() {
    Fixture fx(8);
    CHECK(!fx.cancel->load());
    CHECK(Da1BurstTick(fx.key));
    CHECK(DrainReadable(fx.readEnd) == kDa1Response);
    CHECK(Da1BurstTick(fx.key));  // the burst repeats until cancelled
    CHECK(DrainReadable(fx.readEnd) == kDa1Response);
}

static void TestCancelBurstStopsTicks() {
    Fixture fx(9);
    Da1CancelBurst(fx.key);
    CHECK(fx.cancel->load());
    CHECK(!Da1BurstTick(fx.key));
    CHECK(DrainReadable(fx.readEnd).empty());
    // Query-driven answering stays armed after a burst cancel (user input
    // flowing must not disable answering of later child queries).
    CHECK(Da1OnOutputChunk(fx.key, "\x1b[c", 3));
    CHECK(DrainReadable(fx.readEnd) == kDa1Response);
}

static void TestTailDoesNotDoubleCount() {
    // The 3-byte query cannot fit inside the 2-byte tail, so a match found
    // must consume at least one byte of the new chunk - a chunk boundary
    // must never turn one query into two answers.
    Fixture fx(10);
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
    TestTwoQueriesTwoAnswers();
    TestAnswerStopsTheBurst();
    TestBurstTickWritesWhileArmed();
    TestCancelBurstStopsTicks();
    TestTailDoesNotDoubleCount();
    if (g_failures == 0) {
        std::printf("PASS: pty_da1 handshake registry (%d cases)\n", 11);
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
