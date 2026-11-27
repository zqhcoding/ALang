#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>

#include "da1_handshake.h"

#include <map>
#include <mutex>
#include <utility>

namespace {

const char kDa1Response[] = "\x1b[?6c";
// The ConPTY query this registry answers: ESC [ c (primary device attributes).
const char kDa1Query[3] = {'\x1b', '[', 'c'};

struct Da1Entry {
  std::shared_ptr<std::atomic<bool>> cancel;  // stops the startup burst
  HANDLE pipe = nullptr;                      // registry-owned duplicate of the pty input pipe
  char tail[2] = {0, 0};                      // trailing bytes of the previous output chunk
  int tailLen = 0;                            // 0..2; carries a query split across two reads
};

std::mutex g_mutex;
std::map<void *, Da1Entry> g_entries;

}  // namespace

void Da1Register(void *key, void *pipeDup, std::shared_ptr<std::atomic<bool>> cancel) {
  std::lock_guard<std::mutex> lock(g_mutex);
  Da1Entry &e = g_entries[key];
  e.cancel = std::move(cancel);
  e.pipe = static_cast<HANDLE>(pipeDup);
  e.tail[0] = 0;
  e.tail[1] = 0;
  e.tailLen = 0;
}

void Da1Unregister(void *key) {
  HANDLE pipe = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_entries.find(key);
    if (it == g_entries.end()) {
      return;
    }
    if (it->second.cancel) {
      it->second.cancel->store(true, std::memory_order_relaxed);
    }
    pipe = it->second.pipe;
    g_entries.erase(it);
  }
  if (pipe != nullptr) {
    CloseHandle(pipe);
  }
}

void Da1CancelBurst(void *key) {
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_entries.find(key);
  if (it != g_entries.end() && it->second.cancel) {
    it->second.cancel->store(true, std::memory_order_relaxed);
  }
}

bool Da1BurstTick(void *key) {
  HANDLE pipe = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_entries.find(key);
    if (it == g_entries.end() || !it->second.cancel) {
      return false;
    }
    if (it->second.cancel->load(std::memory_order_relaxed)) {
      return false;
    }
    // Duplicate under the registry lock: the unregister path closes the
    // registry's handle right after removing the entry, and Windows recycles
    // handle values immediately, so writing through the raw value outside
    // the lock can land in an unrelated object. The private duplicate stays
    // valid until we close it ourselves; only the copy (non-blocking) runs
    // under the lock, never the WriteFile.
    if (it->second.pipe != nullptr) {
      HANDLE dup = nullptr;
      if (DuplicateHandle(GetCurrentProcess(), static_cast<HANDLE>(it->second.pipe), GetCurrentProcess(), &dup, 0,
                          FALSE, DUPLICATE_SAME_ACCESS)) {
        pipe = dup;
      }
    }
  }
  // The write stays OUTSIDE the registry mutex: a WriteFile into ConPTY's
  // input pipe can block on backpressure (the child has not started reading
  // console input yet), and holding the registry mutex across that wait
  // would freeze every user write parking on the same mutex. User writes
  // cancel the burst under the mutex before writing keystrokes, so a burst
  // response that races user data is bounded to this one in-flight write.
  if (pipe != nullptr) {
    DWORD written = 0;
    WriteFile(pipe, kDa1Response, sizeof(kDa1Response) - 1, &written, nullptr);
    CloseHandle(pipe);
  }
  return true;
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
    HANDLE pipe = nullptr;
    // The answer writes stay OUTSIDE the registry mutex (same backpressure
    // deadlock as Da1BurstTick): a WriteFile into a full ConPTY input pipe
    // must not pin the mutex every user write parks on. Duplicate the
    // handle under the lock; a concurrent unregister may close the
    // registry's copy as soon as the entry is erased, and the raw value
    // would then be reusable by an unrelated object.
    if (e.pipe != nullptr) {
      HANDLE dup = nullptr;
      if (DuplicateHandle(GetCurrentProcess(), static_cast<HANDLE>(e.pipe), GetCurrentProcess(), &dup, 0, FALSE,
                          DUPLICATE_SAME_ACCESS)) {
        pipe = dup;
      }
    }
    if (e.cancel != nullptr) {
      // The deterministic answer is out: remaining blind burst writes
      // would only risk landing next to user keystrokes inside ConPTY's
      // input parser.
      e.cancel->store(true, std::memory_order_relaxed);
    }
    lock.unlock();
    if (pipe != nullptr) {
      for (int i = 0; i < hits; ++i) {
        DWORD written = 0;
        WriteFile(pipe, kDa1Response, sizeof(kDa1Response) - 1, &written, nullptr);
      }
      CloseHandle(pipe);
    }
  }
  return hits > 0;
}

#endif  // _WIN32
