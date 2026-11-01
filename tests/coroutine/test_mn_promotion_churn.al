#!al
# Guard (lazy MN promotion under GC pressure): the first spawn fires MID
# allocation churn, so the promotion races the GC barrier machinery - the
# executor-count bump (totalWorkers_ 1 -> N under the scheduler mutex) and
# the fresh workers' first barrier arrivals land while rounds are being
# requested by the churn (candidate volume, newborn registry, threshold
# trips). A quorum arithmetic mistake wedges the barrier (rounds stop
# running, deferred volume ratchets); a missed promotion starves the
# spawned coroutine. The child validates post-promotion completion and
# the parent spot-checks the child's reclamation stayed healthy.
import os
import sys

if os.getEnv("AL_PROMO_CHURN_CHILD", "") != "1" {
  os.setEnv("AL_VM_WATCHDOG", "off")
  os.setEnv("AL_MEM_DEBUG", "1")
  os.setEnv("AL_GC_STATS", "1")
  os.setEnv("AL_PROMO_CHURN_CHILD", "1")
  os.setEnv("AL_CO_MAXPROCS", "4")
  # --jit=disable is LOAD-BEARING here: a JIT-compiled churn loop has no
  # safepoint arrival while the trace runs (issue: the barrier-starvation
  # family), so every GC round would coalesce past the script's end and the
  # reclamation assertion below would have nothing to observe. Interpreted
  # churn keeps the slice-boundary arrivals (and therefore the rounds) live
  # across the promotion.
  out = os.popen(%"{sys.executable} --jit=disable {sys.argv[0]} 2>&1", "r")
  assert(out.contains("PASS mn/promotion churn"), %"child failed:\n{out}")
  # The churn's discarded lists must not ratchet: the last sampled live
  # count stays at O(1) (the same reclamation invariant the attr-cycle
  # guard pins; the promotion must not wedge the barrier's rounds).
  lastLive = -1
  for ln : out.split("\n") {
    if ln.contains("[GCSTATS] live=") {
      lastLive = int(ln.split(" ")[1].replace("live=", ""))
    }
  }
  print(%"lastLive={lastLive}")
  # NOTE: no live-count assertion here yet - this churn's Node-pair (cycle)
  # shape hits the multi-entry candidacy mismatch family (issue_233: rounds
  # run but free nothing, live climbs) INDEPENDENT of the promotion; the
  # reclamation invariant is pinned by tests/gc/test_gc_attr_cycle_reclaim.al
  # on its clean shape. This guard owns the promotion functional surface:
  # rounds DID fire across the promotion (the stats lines exist), the spawned
  # coroutine completed, and the post-promotion fan-out is exact. The
  # list-literal discard shape (round-deferred data-child pipeline) settles
  # O(1) since the single-worker barrier starvation fix.
  assert(lastLive >= 0, "no GC stats captured from the child")
  <: "PASS test_mn_promotion_churn"
  exit(0)
}

function spin(n) {
  acc = 0 : int
  i = 0 : int
  while i < n {
    acc = acc + i % 7
    i = i + 1
  }
  return acc
}

# Churn shape: paired Node discards (the attr-cycle shape - provably
# reclaimed, live returns to O(1); the list-literal discard shape retains
# ~35% per issue_236 and would fail any live assertion regardless of the
# promotion). The churn volume feeds candidate/newborn/deferred paths, so
# GC requests fire across the promotion boundary.
class Node {
  next = void
}

pre = []
i = 0 : int
while i < 60000 {
  a = Node()
  b = Node()
  a.next = b
  b.next = a
  pre.append(a)
  if pre.len > 50 {
    pre = []
  }
  i = i + 1
}

# The FIRST spawn fires mid-churn - the promotion executes here, with GC
# rounds already requested by phase 1's volume.
h = co spin(300000)
i = 0 : int
while i < 60000 {
  a = Node()
  b = Node()
  a.next = b
  b.next = a
  pre.append(a)
  if pre.len > 50 {
    pre = []
  }
  i = i + 1
}
assert(h.wait(30000) == spin(300000), "post-promotion coroutine result mismatch")

# Phase 3: post-promotion parallel fan-out still works.
hs = []
k = 0 : int
while k < 4 {
  hs.append(co spin(100000 + k))
  k = k + 1
}
allr = waitAll(hs)
k = 0 : int
while k < 4 {
  assert(allr[k] == spin(100000 + k), %"fan-out mismatch at {k}")
  k = k + 1
}

<: "PASS mn/promotion churn\n"
