#include "jit/jit_stats.h"

#include <cstdlib>
#include <cstdio>
#include <vector>
#include <algorithm>

namespace lang {
namespace jit {

JitStats &JitStatsInstance() {
  static JitStats instance;
  return instance;
}

void JitStatsInitFromEnv() {
  JitStats &stats = JitStatsInstance();
  if (stats.enabled.load(std::memory_order_relaxed)) {
    return;
  }
  const char *v = std::getenv("AL_JITSTATS");
  if (v == nullptr || v[0] == '\0' || v[0] == '0') {
    return;
  }
  stats.enabled.store(true, std::memory_order_relaxed);
  std::atexit(JitStatsPrint);
}

void JitStatsPrint() {
  JitStats &stats = JitStatsInstance();
  if (!stats.enabled.load(std::memory_order_relaxed)) {
    return;
  }
  std::printf(
    "[JITSTATS] recordStarts=%llu aborts=%llu(ban=%llu) whitelistRejects=%llu "
    "untraceableInserts=%llu compileOk=%llu compileFail=%llu traceEntries=%llu "
    "guardExits=%llu healthyExits=%llu tickYields=%llu evictions=%llu orphanFrees=%llu\n",
    static_cast<unsigned long long>(stats.recordStarts.load()),
    static_cast<unsigned long long>(stats.recordAborts.load()),
    static_cast<unsigned long long>(stats.recordAbortsBan.load()),
    static_cast<unsigned long long>(stats.whitelistRejects.load()),
    static_cast<unsigned long long>(stats.untraceableInserts.load()),
    static_cast<unsigned long long>(stats.compileOk.load()), static_cast<unsigned long long>(stats.compileFail.load()),
    static_cast<unsigned long long>(stats.traceEntries.load()),
    static_cast<unsigned long long>(stats.guardExits.load()),
    static_cast<unsigned long long>(stats.healthyExits.load()),
    static_cast<unsigned long long>(stats.tickYields.load()), static_cast<unsigned long long>(stats.evictions.load()),
    static_cast<unsigned long long>(stats.orphanFrees.load()));

  // Top abort reasons (up to 16, descending).
  {
    std::vector<std::pair<std::string, uint64_t>> reasons;
    {
      std::lock_guard<std::mutex> lock(stats.reasonMutex);
      reasons.assign(stats.reasons.begin(), stats.reasons.end());
    }
    std::sort(reasons.begin(), reasons.end(),
              [](const std::pair<std::string, uint64_t> &a, const std::pair<std::string, uint64_t> &b) {
                return a.second > b.second;
              });
    std::printf("[JITSTATS] abort reasons:");
    size_t printed = 0;
    for (const auto &entry : reasons) {
      if (printed >= 16) {
        break;
      }
      std::printf(" %s=%llu", entry.first.c_str(), static_cast<unsigned long long>(entry.second));
      printed++;
    }
    std::printf("\n");
  }

  // Per-loop table (up to 24 rows, descending by aborts).
  {
    std::vector<std::pair<uint64_t, JitStats::PerLoop>> loops;
    {
      std::lock_guard<std::mutex> lock(stats.loopMutex);
      loops.assign(stats.loops.begin(), stats.loops.end());
    }
    std::sort(loops.begin(), loops.end(),
              [](const std::pair<uint64_t, JitStats::PerLoop> &a, const std::pair<uint64_t, JitStats::PerLoop> &b) {
                return a.second.aborts > b.second.aborts;
              });
    std::printf("[JITSTATS] loops (key=code:pc starts/aborts(ban)/whitelist/compileOk/compileFail/entries):\n");
    size_t printed = 0;
    for (const auto &entry : loops) {
      if (printed >= 24) {
        break;
      }
      std::printf(
        "[JITSTATS]   %u:%u %llu/%llu(%llu)/%llu/%llu/%llu/%llu\n", static_cast<unsigned>(entry.first >> 32),
        static_cast<unsigned>(entry.first & 0xFFFFFFFFULL), static_cast<unsigned long long>(entry.second.starts),
        static_cast<unsigned long long>(entry.second.aborts), static_cast<unsigned long long>(entry.second.banAborts),
        static_cast<unsigned long long>(entry.second.whitelistRejects),
        static_cast<unsigned long long>(entry.second.compileOk),
        static_cast<unsigned long long>(entry.second.compileFail),
        static_cast<unsigned long long>(entry.second.entries));
      printed++;
    }
  }
  std::fflush(stdout);
}

}  // namespace jit
}  // namespace lang
