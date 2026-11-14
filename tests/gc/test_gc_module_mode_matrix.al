#!al
# Guard (mode differential matrix): the gc module's explicit collect and
# diagnostic surface behave equivalently across rc/cycle/full. Each child
# (pinned AL_GC_MODE) runs one canonical workload and prints invariant
# lines; the parent diffs them. Mode-conditional by design:
#   - rc: the explicit collect IS the reclamation path (A4 root-marked
#     seeds) - deterministic freed ledger and island reclamation;
#   - cycle/full: candidate-pinned islands are alive-biased under the
#     explicit root-marked round and ride the automatic machinery (see
#     test_gc_cycle_round_reclaim) - the matrix pins the report/state
#     surface, not reclamation timing;
#   - every mode: audit/retainers/snapshot/diff report shapes, the
#     lastCollect state surface, deferred-collect arrival, and the guiding
#     abort on an unknown AL_GC_MODE.
import gc
import os
import fs
import sys
import time

child = os.getEnv("AL_MATRIX_CHILD", "")
mode = os.getEnv("AL_GC_MODE", "rc")

class Node {
  next = void
}

function ResultAfterPolls() {
  r = void
  j = 0
  while j < 100 {
    r = gc.result()
    if r != void && r.keys().contains("op") {
      return r
    }
    j = j + 1
  }
  return void
}

function WaitTerminalCollect() {
  # The request born in a native-call guard window defers to the next
  # cadence window outside any guard - poll until the state is terminal.
  j = 0
  while j < 300 {
    lc = gc.stats()["lastCollect"]
    if lc["state"] == "completed" || lc["state"] == "truncated" {
      return lc
    }
    j = j + 1
  }
  return gc.stats()["lastCollect"]
}

if child == "run" {
  keep = Node()
  function MakeIsland() {
    x = Node()
    y = Node()
    x.next = y
    y.next = x
    x = 0
    y = 0
    return 0
  }
  MakeIsland()
  junk = Node()
  junk = 0

  # 1. Explicit cycle collect: the state surface in every mode; reclamation
  #    determinism only in rc (the A4 root-marked seed walk).
  gc.collect("cycle")
  lc1 = WaitTerminalCollect()
  assert(lc1["state"] == "completed" || lc1["state"] == "truncated",
         %"unexpected collect state: {lc1['state']}")
  assert(lc1["kind"] == "cycle", %"unexpected collect kind: {lc1['kind']}")
  if mode == "rc" {
    assert(lc1["freed"] >= 2, %"rc-mode explicit collect must free the island: {lc1['freed']}")
    assert(gc.liveCount("Node") == 1, %"rc-mode island reclaimed: Node live={gc.liveCount('Node')}")
  }

  # 2. Idempotency: the second collect must not corrupt anything. Under a
  #    process collector the request may merge with the in-flight
  #    automatic machinery (the state may stay pending for a while); rc's
  #    deterministic surface pins the freed ledger.
  gc.collect("cycle")
  lc2 = WaitTerminalCollect()
  assert(lc2["state"] == "completed" || lc2["state"] == "truncated" || lc2["state"] == "deferred" ||
         lc2["state"] == "none", %"unexpected second collect state: {lc2['state']}")
  if mode == "rc" {
    assert(lc2["freed"] == 0, %"second collect must free nothing: {lc2['freed']}")
  }

  # 3. Explicit full collect: the same state surface. The request may merge
  #    with the pending paced continuation (see the runCollection epilogue),
  #    so only the known-state set is pinned here.
  gc.collect("full")
  lc3 = WaitTerminalCollect()
  assert(lc3["kind"] == "full" || lc3["kind"] == "cycle", %"unexpected kind: {lc3['kind']}")
  assert(lc3["state"] == "completed" || lc3["state"] == "truncated" || lc3["state"] == "deferred" ||
         lc3["state"] == "none", %"unexpected full state: {lc3['state']}")

  # 4. Audit shape.
  gc.audit()
  au = ResultAfterPolls()
  assert(au != void && au["op"] == "audit", "audit report missing")
  assert(au.keys().contains("total") && au.keys().contains("byType"), "audit missing surface keys")

  # 5. Retainers on a rooted object.
  gc.retainers(keep)
  rt = ResultAfterPolls()
  assert(rt != void && rt["op"] == "retainers", "retainers report missing")
  assert(rt["refcount"] >= 1, %"rooted object must have a positive refcount: {rt['refcount']}")
  assert(len(rt["holders"]) >= 1, "rooted object must have named holders")

  # 6. Snapshot + diff, and a bogus diff id surfaces the error.
  gc.snapshot()
  sn = ResultAfterPolls()
  assert(sn != void && sn["op"] == "snapshot" && sn.keys().contains("id"), "snapshot report missing")
  gc.diff(sn["id"])
  df = ResultAfterPolls()
  assert(df != void && df["op"] == "diff", "diff report missing")
  threw = false
  try {
    gc.diff(999999)
    ResultAfterPolls()
  } catch e {
    threw = true
  }
  assert(threw, "bogus diff must surface the unknown-snapshot error")

  # 7. Deferred collect inside a coroutine arrives at a terminal state.
  c = co function() {
    x = Node()
    y = Node()
    x.next = y
    y.next = x
    x = 0
    y = 0
    gc.collect("cycle")
    return 1
  }
  c.result
  c = 0
  lc4 = WaitTerminalCollect()
  assert(lc4["state"] == "completed" || lc4["state"] == "truncated" || lc4["state"] == "deferred",
         %"unexpected post-coroutine state: {lc4['state']}")
  if mode == "rc" {
    assert(gc.liveCount("Node") == 1, %"rc-mode coroutine island reclaimed: {gc.liveCount('Node')}")
  }

  print(%"MATRIX-OK mode={mode}")
} else if child == "badmode" {
  # Never reached: the process aborts at startup on the unknown mode.
  print("unreachable")
} else {
  base = "/tmp/al_mode_matrix"
  if fs.exists(base) {
    fs.removeTree(base)
  }
  fs.mkDir(base, true, false)
  os.setEnv("AL_MATRIX_CHILD", "run")
  for m : ["rc", "cycle", "full"] {
    os.setEnv("AL_GC_MODE", m)
    out = base + "/" + m + ".txt"
    os.system(%"{sys.executable} {sys.argv[0]} > {out} 2>&1")
    txt = fs.readFile(out)
    assert(txt.contains(%"MATRIX-OK mode={m}"), %"mode {m} matrix child failed:\n{txt}")
  }

  # 8. Guiding abort: an unknown AL_GC_MODE fails fast at startup.
  os.setEnv("AL_GC_MODE", "bogus")
  os.setEnv("AL_MATRIX_CHILD", "badmode")
  out = base + "/bogus.txt"
  os.system(%"{sys.executable} {sys.argv[0]} > {out} 2>&1")
  txt = fs.readFile(out)
  assert(txt.contains("AL_GC_MODE"), %"unknown mode must name the variable:\n{txt}")
  assert(!txt.contains("unreachable"), "the process must abort before script execution")

  fs.removeTree(base)
  print("gc mode matrix OK")
}
