# Guard (cycle-collector round reclamation): reference cycles dropped by a
# churn loop must be reclaimed by the trial-deletion rounds - RC leaves
# every cycle member at refcount >= 1, so the rounds are the only
# reclamation path. The guard spawns itself as a child with the GC stats
# trace on, runs the three cycle shapes (dict keyed by an object that
# points back at the dict, set member back-pointer, dict value
# self-reference) and the parent asserts the child's LAST sampled live
# count is back at O(1) and that at least two rounds ran. A poisoned
# round-safety check (a stale destroy-deferred flag surviving on
# round-released objects) condemns every cohort after the first round:
# the first round reclaims its island, every later round finds the island
# but frees nothing, and live climbs to six digits (130k+ at this scale)
# while rounds keep firing.
import os
import sys

childMode = os.getEnv("AL_CYCLE_RECLAIM_CHILD", "") == "1"

class Key {
  name = "k"
  back = void
}

function Churn(rounds) {
  i = 0
  while i < rounds {
    k = Key()
    d = {k: "v"}
    k.back = d
    assert(d.len == 1)

    k2 = Key()
    s = {k2, 2}
    k2.back = s
    assert(s.len == 2)

    m = {"a": 1}
    m["self"] = m
    assert(m.len == 2)
    i += 1
  }
  return rounds
}

if childMode {
  n = Churn(50000)
  os.setEnv("AL_RECLAIM_DONE", str(n))
  <: "PASS gc/cycle-reclaim churn\n"
} else {
  # The parent only waits on the child; keep its own watchdog quiet.
  os.setEnv("AL_VM_WATCHDOG", "off")
  os.setEnv("AL_MEM_DEBUG", "1")
  # The guard asserts round-driven island reclamation - trial-deletion
  # territory, which the RC-only process default never runs. Pin the
  # production collector.
  os.setEnv("AL_GC_MODE", "cycle")
  os.setEnv("AL_GC_STATS", "1")
  os.setEnv("AL_GC_THRESHOLD", "60000")
  os.setEnv("AL_CYCLE_RECLAIM_CHILD", "1")
  cmd = %"{sys.executable} {sys.argv[0]} 2>&1"
  text = os.popen(cmd, "r")
  assert(text.contains("PASS gc/cycle-reclaim churn"), %"child did not pass:\n{text}")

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
  # At least two collector rounds must have run (one candidate-driven, at
  # least one threshold-driven): the reclamation invariant is about the
  # SECOND and later rounds - the first always works.
  assert(rounds >= 2, %"expected at least 2 GC rounds, saw {rounds}")
  # Healthy rounds leave the live set at warmup scale; a poisoned safety
  # check retains every post-first cohort (six digits here).
  assert(lastLive >= 0 && lastLive <= 10000, %"live set after churn rounds must return to O(1), saw {lastLive}")
  print("cycle round reclaim guard complete")
}
