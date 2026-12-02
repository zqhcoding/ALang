#!al
# Probe: cycle edges written ONLY through fused this.attr stores.
# Instance init leaves next = void (no GC-capable edge); the sole back-edge
# is written by Node.Link's StoreAttrImm site, so island candidacy depends
# on that store path calling NoteAttrValue.
import os
import sys

childMode = os.getEnv("AL_PROBE_CHILD", "") == "1"

class Node {
  next = void
  function Link(n) {
    this.next = n
  }
}

function Churn(rounds) {
  i = 0
  while i < rounds {
    a = Node()
    b = Node()
    a.Link(b)
    b.Link(a)
    assert(a.next == b && b.next == a)
    i += 1
  }
  return rounds
}

if childMode {
  n = Churn(60000)
  os.setEnv("AL_PROBE_DONE", str(n))
  <: "PASS fused-attr-cycle churn\n"
} else {
  os.setEnv("AL_VM_WATCHDOG", "off")
  os.setEnv("AL_MEM_DEBUG", "1")
  os.setEnv("AL_GC_MODE", "cycle")
  os.setEnv("AL_GC_STATS", "1")
  os.setEnv("AL_GC_THRESHOLD", "60000")
  os.setEnv("AL_PROBE_CHILD", "1")
  cmd = %"{sys.executable} {sys.argv[0]} 2>&1"
  text = os.popen(cmd, "r")
  assert(text.contains("PASS fused-attr-cycle churn"), %"child did not pass:\n{text}")

  lastLive = -1
  for ln : text.split("\n") {
    if ln.contains("[GCSTATS] live=") {
      head = ln.split(" ")[1]
      lastLive = int(head.replace("live=", ""))
    }
  }
  print(%"lastLive={lastLive}")
  assert(lastLive >= 0, %"no GC stats captured from the child")
  assert(lastLive <= 10000, %"live set after fused-store cycle churn must return to O(1), saw {lastLive}")
  print("fused-attr-store cycle candidacy guard complete")
}
