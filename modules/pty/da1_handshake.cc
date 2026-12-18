#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>

#include "da1_handshake.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <utility>

namespace {

const char kDa1Response[] = "\x1b[?6c";
// The ConPTY query this registry answers: ESC [ c (primary device attributes).
const char kDa1Query[3] = {'\x1b', '[', 'c'};

// Set PTY_DA1_DBG=1 to trace every response-write decision to stderr: which
// writer fired, what it saw, and what it skipped. Captures the second-response
// pollution timeline (which writer emitted the response ConPTY passed
// through).
const bool gDa1Dbg = std::getenv("PTY_DA1_DBG") != nullptr;

struct Da1Entry {
  HANDLE pipe = nullptr;  // registry-owned duplicate of the pty input pipe
  char tail[2] = {0, 0};  // trailing bytes of the previous output chunk
  int tailLen = 0;        // 0..2; carries a query split across two reads
  // ConPTY consumes only the first DA1 response; every later one passes
  // through into the child's console input buffer as raw keystroke bytes.
  // The entry answers at most once (see da1_handshake.h).
  bool answered = false;
};

std::mutex g_mutex;
std::map<void *, Da1Entry> g_entries;

}  // namespace

void Da1Register(void *key, void *pipeDup) {
  std::lock_guard<std::mutex> lock(g_mutex);
  Da1Entry &e = g_entries[key];
  e.pipe = static_cast<HANDLE>(pipeDup);
  e.tail[0] = 0;
  e.tail[1] = 0;
  e.tailLen = 0;
  e.answered = false;
  if (gDa1Dbg) {
    std::fprintf(stderr, "[DA1] register key=%p\n", key);
  }
}

void Da1Unregister(void *key) {
  HANDLE pipe = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_entries.find(key);
    if (it == g_entries.end()) {
      return;
    }
    pipe = it->second.pipe;
    g_entries.erase(it);
  }
  if (gDa1Dbg) {
    std::fprintf(stderr, "[DA1] unregister key=%p\n", key);
  }
  if (pipe != nullptr) {
    CloseHandle(pipe);
  }
}

bool Da1OnOutputChunk(void *key, const char *buf, int n) {
  if (key == nullptr || buf == nullptr || n <= 0) {
    return false;
  }
  std::unique_lock<std::mutex> lock(g_mutex);
  auto it = g_entries.find(key);
  if (it == g_entries.end()) {
    return false;
  }
  Da1Entry &e = it->second;

  // Seed the match length with the longest suffix of the previous chunk's
  // trailing bytes that is a prefix of the query.
  int matched = 0;
  for (int len = e.tailLen; len >= 1; --len) {
    bool prefix = true;
    for (int i = 0; i < len; ++i) {
      if (e.tail[e.tailLen - len + i] != kDa1Query[i]) {
        prefix = false;
        break;
      }
    }
    if (prefix) {
      matched = len;
      break;
    }
  }

  // Stream the chunk through the matcher. The 3-byte query cannot fit
  // inside the 2-byte tail alone, so every match consumes at least one
  // byte of this chunk and no query is counted twice across chunks.
  int hits = 0;
  for (int i = 0; i < n; ++i) {
    char c = buf[i];
    if (c == kDa1Query[matched]) {
      ++matched;
    } else if (c == kDa1Query[0]) {
      matched = 1;
    } else {
      matched = 0;
    }
    if (matched == 3) {
      ++hits;
      matched = 0;
    }
  }

  // Carry the last two bytes of the combined stream into the next chunk.
  int total = e.tailLen + n;
  char last[2] = {0, 0};
  int lastLen = 0;
  for (int j = total - 1; j >= 0 && lastLen < 2; --j) {
    char c = (j < e.tailLen) ? e.tail[j] : buf[j - e.tailLen];
    last[1 - lastLen] = c;
    ++lastLen;
  }
  e.tailLen = lastLen;
  if (lastLen == 2) {
    e.tail[0] = last[0];
    e.tail[1] = last[1];
  } else if (lastLen == 1) {
    e.tail[0] = last[1];
  }

  if (hits > 0) {
    // The pty answers at most once: ConPTY consumes the first response and
    // passes every later one through into the child's input buffer. Later
    // hits write nothing.
    const bool firstAnswer = !e.answered;
    e.answered = true;
    HANDLE pipe = nullptr;
    // The answer write stays OUTSIDE the registry mutex (backpressure: a
    // WriteFile into a full ConPTY input pipe must not pin the mutex every
    // user write parks on). Duplicate the handle under the lock; a
    // concurrent unregister may close the registry's copy as soon as the
    // entry is erased, and the raw value would then be reusable by an
    // unrelated object.
    if (firstAnswer && e.pipe != nullptr) {
      HANDLE dup = nullptr;
      if (DuplicateHandle(GetCurrentProcess(), static_cast<HANDLE>(e.pipe), GetCurrentProcess(), &dup, 0, FALSE,
                          DUPLICATE_SAME_ACCESS)) {
        pipe = dup;
      }
    }
    lock.unlock();
    if (pipe != nullptr) {
      DWORD written = 0;
      WriteFile(pipe, kDa1Response, sizeof(kDa1Response) - 1, &written, nullptr);
      CloseHandle(pipe);
    }
    if (gDa1Dbg) {
      std::fprintf(stderr, "[DA1] query key=%p hits=%d firstAnswer=%d wrote=%d\n", key, hits, (int)firstAnswer,
                   (int)(pipe != nullptr));
    }
  }
  return hits > 0;
}

#endif  // _WIN32
