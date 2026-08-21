#!al
# GC: join-based string construction churn — leak detection.
# Builds large strings via array join and concat, dropped each iteration.
# Distinct from mem_rc_string/mem_rc_large_string (which use +=): join paths
# create the joined GcString and may hold temporary child-string refs that
# must be released. A leaked temp string per iteration grows RSS unbounded.
# Workload is sized (~1s) so the run outlives the startup ramp: the RSS
# plateau dominates the sampling window and allocator arena steps during
# startup cannot be misread as a steady leak by the slope-based verdict.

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
BuildConcat(80000)
<: "done\n"