#ifndef __JIT_JIT_STATS_H__
#define __JIT_JIT_STATS_H__

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

namespace lang {
namespace jit {

// Process-global [JITSTATS] counters for the trace-recording pipeline
// (enabled by AL_JITSTATS=1, printed at process exit). Diagnostics only:
// every counter is a relaxed atomic and nothing in the VM branches on the
// values. When the feature is disabled (the default), all hooks are a single
// relaxed load on a never-taken branch.
struct JitStats {
  std::atomic<bool> enabled{false};

  std::atomic<uint64_t> recordStarts{0};
  std::atomic<uint64_t> recordAborts{0};
  std::atomic<uint64_t> recordAbortsBan{0};
  std::atomic<uint64_t> whitelistRejects{0};
  std::atomic<uint64_t> untraceableInserts{0};
  std::atomic<uint64_t> compileOk{0};
  std::atomic<uint64_t> compileFail{0};
  std::atomic<uint64_t> traceEntries{0};
  std::atomic<uint64_t> guardExits{0};
  std::atomic<uint64_t> healthyExits{0};
  std::atomic<uint64_t> tickYields{0};
  std::atomic<uint64_t> evictions{0};
  std::atomic<uint64_t> orphanFrees{0};

  // Per-loop-key breakdown. loopKey = (codeIndex << 32) | loopStartPc.
  struct PerLoop {
    uint64_t starts{0};
    uint64_t aborts{0};
    uint64_t banAborts{0};
    uint64_t whitelistRejects{0};
    uint64_t compileOk{0};
    uint64_t compileFail{0};
    uint64_t entries{0};
  };
  std::mutex loopMutex;
  std::unordered_map<uint64_t, PerLoop> loops;

  // Abort reason histogram (reason string -> count). Aborts are rare
  // (throttled by the hot-counter threshold), so a mutex-protected map is
  // fine here.
  std::mutex reasonMutex;
  std::unordered_map<std::string, uint64_t> reasons;

  void LoopBump(uint64_t key, int field) {
    std::lock_guard<std::mutex> lock(loopMutex);
    PerLoop &pl = loops[key];
    switch (field) {
      case 0:
        pl.starts++;
        break;
      case 1:
        pl.aborts++;
        break;
      case 2:
        pl.banAborts++;
        break;
      case 3:
        pl.whitelistRejects++;
        break;
      case 4:
        pl.compileOk++;
        break;
      case 5:
        pl.compileFail++;
        break;
      case 6:
        pl.entries++;
        break;
      default:
        break;
    }
  }

  void ReasonBump(const char *reason) {
    if (reason == nullptr) {
      reason = "unspecified";
    }
    std::lock_guard<std::mutex> lock(reasonMutex);
    reasons[reason]++;
  }
};

JitStats &JitStatsInstance();

inline bool JitStatsEnabled() { return JitStatsInstance().enabled.load(std::memory_order_relaxed); }

// Reads AL_JITSTATS and, when set, flips the enable flag and registers the
// at-exit printer. Called once from the VM constructor.
void JitStatsInitFromEnv();

// [JITSTATS] dump (stdout): aggregate counters, top abort reasons, per-loop
// table. Called via atexit when enabled.
void JitStatsPrint();

}  // namespace jit
}  // namespace lang

#endif  // __JIT_JIT_STATS_H__
