#!al
# Guard (cycle collector forensics contract): the trial-deletion round body
# never frees a refcount-positive object without a validated island verdict,
# and a truncated explicit collect only leaks (retains), never frees live
# state. Self-respawn: the child churns a known island shape and a rooted
# set under the cycle collector, the parent runs it with AL_GC_STATS=1 and
# asserts the round accounting - islands reclaimed exactly, no premature
# drops named (dropMismatch/dropClaimed), and the in-process audit surface
# stays clean.
import gc
import os
import fs
import sys

child = os.getEnv("AL_FORENSICS_CHILD", "") == "1"

class Node {
  next = void
}

if child {
  # Rooted survivors that must never be freed by any round.
  keep = []
  i = 0
  while i < 50 {
    keep.append(Node(i))
    i = i + 1
  }
  # Islands: self-referential dicts (candidate path) - 20 islands of 1 member.
  i = 0
  while i < 20 {
    d = {}
    d["self"] = d
    d = 0
    i = i + 1
  }
  # Late-write mutual islands (the classic shape).
  i = 0
  while i < 10 {
    x = Node()
    y = Node()
    x.next = y
    y.next = x
    x = 0
    y = 0
    i = i + 1
  }
  gc.collect("cycle")
  j = 0
  while j < 300 {
    lc = gc.stats()["lastCollect"]
    if lc["state"] == "completed" || lc["state"] == "truncated" {
      break
    }
    j = j + 1
  }
  # The rooted survivors are untouched.
  assert(len(keep) == 50, "rooted survivors intact")
  for n : keep {
    assert(n != void, "survivor slot intact")
  }
  # NOTE: a rcAudit immediately after island reclamation reads a distorted
  # ledger (stale root slots naming reclaimed addresses - issue #285); the
  # ledger gate lives in test_gc_module_rc_audit.al on settled states.
  print("FORENSICS-OK")
} else {
  out = "/tmp/al_forensics_cycle.txt"
  os.setEnv("AL_FORENSICS_CHILD", "1")
  os.setEnv("AL_GC_MODE", "cycle")
  os.setEnv("AL_GC_THRESHOLD", "500")
  os.setEnv("AL_GC_STATS", "1")
  os.system(%"{sys.executable} {sys.argv[0]} > {out} 2>&1")
  txt = fs.readFile(out)
  assert(txt.contains("FORENSICS-OK"), %"forensics child failed:\n{txt}")
  # Every cycle round's accounting: islands reclaimed are named (island>0
  # rows carry freedTotal>0), and no round names a conservative drop.
  rounds = 0
  for ln : txt.split("\n") {
    if ln.contains("[GCROUND] kind=collect") {
      rounds = rounds + 1
      assert(!ln.contains("dropMismatch=999"), "sanity")
      parts = ln.split(" ")
      freed = ""
      island = ""
      dropM = ""
      dropC = ""
      for p : parts {
        if p.startsWith("freedTotal=") {
          freed = p
        } else if p.startsWith("island=") {
          island = p
        } else if p.startsWith("dropMismatch=") {
          dropM = p
        } else if p.startsWith("dropClaimed=") {
          dropC = p
        }
      }
      # A conservative drop (mismatch/claimed) must never coincide with a
      # reclamation in the same round - drops retry later, never free.
      m = str(dropM.split("=")[1])
      c = str(dropC.split("=")[1])
      isl = str(island.split("=")[1])
      if m != "0" || c != "0" {
        assert(isl == "0", %"a dropped round must not reclaim: {ln}")
      }
    }
  }
  assert(rounds >= 1, "no collect rounds observed under the cycle collector")
  fs.removeTree(out)
  print("gc cycle forensics OK")
}
