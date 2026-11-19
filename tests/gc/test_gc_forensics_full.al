#!al
# Guard (full collector forensics contract): the mark-sweep round body keeps
# grace-eligible survivors (unmarked rc>0 objects ride the grace ladder 0->1->2
# before any verdict) and converges reclaimables only through the holder-island
# verdict. Self-respawn: the child drops a pure-garbage island under full mode
# and polls the lastCollect surface; the parent greps the round accounting -
# unreachable reclaimables converge within the cap, reachable state survives
# every round, and no Ambiguous verdict names a permanent leak.
import gc
import os
import fs
import sys

child = os.getEnv("AL_FORENSICS_CHILD", "") == "1"

class Node {
  next = void
}

if child {
  # Rooted survivors.
  keep = []
  i = 0
  while i < 50 {
    keep.append(Node(i))
    i = i + 1
  }
  # Pure garbage island (no external holder anywhere).
  x = Node()
  y = Node()
  x.next = y
  y.next = x
  x = 0
  y = 0
  # Pure garbage scalars/lists (eager RC frees, not sweep business).
  junk = [1, 2, 3]
  junk = 0
  gc.collect("full")
  j = 0
  while j < 300 {
    lc = gc.stats()["lastCollect"]
    if lc["state"] == "completed" || lc["state"] == "truncated" {
      break
    }
    j = j + 1
  }
  # The rooted survivors and the list payload survive every round body.
  assert(len(keep) == 50, "rooted survivors intact")
  assert(gc.liveCount("Node") == 50, %"survivors must be the only Nodes left: {gc.liveCount('Node')}")
  print("FORENSICS-OK")
} else {
  out = "/tmp/al_forensics_full.txt"
  os.setEnv("AL_FORENSICS_CHILD", "1")
  os.setEnv("AL_GC_MODE", "full")
  os.setEnv("AL_GC_THRESHOLD", "5000")
  os.setEnv("AL_GC_STATS", "1")
  os.system(%"{sys.executable} {sys.argv[0]} > {out} 2>&1")
  txt = fs.readFile(out)
  assert(txt.contains("FORENSICS-OK"), %"forensics child failed:\n{txt}")
  # The final converged round's freed ledger names the island exactly; the
  # grace/kept/ambig accounting must never leave a permanent Ambiguous leak
  # (ambig>0 on the LAST collect round would mean a verdict that never
  # converges - the kept-on-grace re-verdict signature).
  lastCollect = ""
  for ln : txt.split("\n") {
    if ln.contains("[GCROUND] kind=collect") {
      lastCollect = ln
    }
  }
  assert(lastCollect != "", "no collect round observed under full mode")
  assert(!lastCollect.contains("ambig=") || lastCollect.split("ambig=")[1].split(" ")[0] == "0",
         %"the last collect round must not carry permanent Ambiguous verdicts: {lastCollect}")
  fs.removeTree(out)
  print("gc full forensics OK")
}
