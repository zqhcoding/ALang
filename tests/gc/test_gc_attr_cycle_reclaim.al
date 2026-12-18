#!al
# Guard (attrs-bit candidacy, late-write cycle shape): the cycle collector
# skips candidacy for instances whose attributes never held a back-edge-
# capable value (the monotonic attrsEverHeldGc bit at every attr-write
# site). A MISSED write site would silently leave a bit clear on instances
# that DO form cycles through late attr writes - the classic shape is
# `a = Node(); b = Node(); a.next = b; b.next = a` where the cycle edges
# are written AFTER construction via the attribute-store paths (flat-attr store,
# IC store, StoreAttrImm). This guard churns that exact shape: if any
# attr-write site misses NoteAttrValue, the island members stay
# uncandidated, the rounds reclaim nothing, and the child's live count
# climbs to six digits instead of returning to O(1).
import os
import sys

childMode = os.getEnv("AL_ATTR_CYCLE_CHILD", "") == "1"

class Node {
  next = void
}

function Churn(rounds) {
  i = 0
  while i < rounds {
    a = Node()
    b = Node()
    # Late attr writes (construction-time values are null/void; the cycle
    # edges exist only after these two stores).
    a.next = b
    b.next = a
    assert(a.next == b && b.next == a)
    i += 1
  }
  return rounds
}

if childMode {
  n = Churn(60000)
  os.setEnv("AL_ATTR_CYCLE_DONE", str(n))
  <: "PASS gc/attr-cycle churn\n"
} else {
  os.setEnv("AL_VM_WATCHDOG", "off")
  os.setEnv("AL_MEM_DEBUG", "1")
  # The guard asserts island reclamation - trial-deletion territory, which
  # the RC-only process default never runs. Pin the production collector.
  os.setEnv("AL_GC_MODE", "cycle")
  os.setEnv("AL_GC_STATS", "1")
  os.setEnv("AL_GC_THRESHOLD", "60000")
  os.setEnv("AL_ATTR_CYCLE_CHILD", "1")
  cmd = %"{sys.executable} {sys.argv[0]} 2>&1"
  text = os.popen(cmd, "r")
  assert(text.contains("PASS gc/attr-cycle churn"), %"child did not pass:\n{text}")

  lastLive = -1
  rounds = 0
  for ln : text.split("\n") {
    if ln.contains("[GCSTATS] live=") {
      rounds += 1
      head = ln.split(" ")[1]
      lastLive = int(head.replace("live=", ""))
    }
  }
  print(%"rounds={rounds} lastLive={lastLive}")
  # Round COUNT is timing-sensitive (a JIT-compiled main-coroutine churn
  # loop reaches its next safepoint arrival only at loop exit, so all the
  # churn's rounds coalesce into one) - the invariant under test is the
  # RECLAMATION, not the round cadence. Two live Nodes per cohort are
  # reclaimed island-wise; a missed NoteAttrValue site leaves every cohort
  # pinned at rc>=1 and live climbs with the cohort count (six digits at
  # this scale, with the single coalesced round freeing nothing).
  # lastLive == -1 means no [GCSTATS] line was captured at all - the churn's
  # coalesced round always prints one at its loop-exit arrival, so a missing
  # line is itself a broken-collection signal.
  assert(lastLive >= 0, %"no GC stats captured from the child")
  assert(lastLive <= 10000, %"live set after attr-cycle churn must return to O(1), saw {lastLive}")
  print("attr-cycle late-write candidacy guard complete")
}
