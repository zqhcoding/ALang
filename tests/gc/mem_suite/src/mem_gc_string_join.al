#!al
# GC: join-based string construction churn — leak detection.
# Builds large strings via array join and concat, dropped each iteration.
# Distinct from mem_rc_string/mem_rc_large_string (which use +=): join paths
# create the joined GcString and may hold temporary child-string refs that
# must be released. A leaked temp string per iteration grows RSS unbounded.
# Workload is sized so the RSS plateau dominates the sampling window: the run
# outlives the startup ramp AND the phase-transition carve burst (the slab
# retires freed string-payload buffers until the next GC quorum, so the first
# churn phase after a workload shape change carves a bounded ~64MB burst --
# the deferred-pressure cap -- before its freelist covers the churn rate).
# The concat phase therefore runs 3x the join phase: a converging burst's
# plateau dominates the verdict's tail window, while a real per-iteration
# leak keeps climbing through it.

function BuildJoined(n) {
  i = 0
  while i < n {
    parts = []
    j = 0
    while j < 30 {
      parts.append("seg_" + str(j) + "_abcdefghij")
      j = j + 1
    }
    big = parts.join(",")
    assert(big.startsWith("seg_0_"))
    assert(big.len > 500)
    # nested join of joins
    outer = []
    k = 0
    while k < 5 {
      outer.append(parts.join("|"))
      k = k + 1
    }
    combined = outer.join("\n")
    assert(combined.len > 2000)
    i = i + 1
  }
}

function BuildConcat(n) {
  i = 0
  while i < n {
    s = ""
    j = 0
    while j < 60 {
      s = s + "abcdefghij"
      j = j + 1
    }
    assert(s.len == 600)
    s2 = s + s + s
    assert(s2.len == 1800)
    i = i + 1
  }
}

BuildJoined(100000)
BuildConcat(320000)
<: "done\n"