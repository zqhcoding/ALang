#!al
# Guard (AL_GC_STATS token "ins-check"): the creation-site cycle check. At
# every container put/add/insert and object attr store the VM runs a bounded
# DFS from the new value looking for the receiving host - a hit means the
# store would close a reference cycle, the exact shape the RC-only default
# retains until exit. The check raises a catchable RuntimeError naming the
# storing site. This guard pins the contract faces: cycle-closing stores
# raise (dict key-member shape, attr back-edge, self-insert), ordinary
# sharing stays silent, and a graph beyond the visit budget stays silent
# (under-reporting is the safe direction). The token is dev-only; without it
# every store below must pass untouched.
import os
import sys

childMode = os.getEnv("AL_INS_CHECK_CHILD", "") == "1"

class Node {
  next = void
}

fails = 0
function Check(name, cond) {
  extern fails
  if cond {
    print("PASS " + name)
  } else {
    print("FAIL " + name)
    fails += 1
  }
}

if childMode {
  # --- face 1: dict key-member cycle (key back-references the dict) --------
  d = {}
  k = Node()
  k.back = d
  threw = false
  try {
    d[k] = 1
  } catch e {
    threw = str(e).contains("ins-check")
  }
  Check("dict key-member cycle raises", threw)

  # --- face 2: dict value self-put -----------------------------------------
  d2 = {}
  threw = false
  try {
    d2["self"] = d2
  } catch e {
    threw = str(e).contains("ins-check")
  }
  Check("dict value self-put raises", threw)

  # --- face 3: attr back-edge closes a two-node cycle ----------------------
  a = Node()
  b = Node()
  a.next = b
  threw = false
  try {
    b.next = a
  } catch e {
    threw = str(e).contains("ins-check")
  }
  Check("attr back-edge raises", threw)
  # The rejected store must not have landed.
  Check("rejected store left no edge", b.next == void)

  # --- face 4: list self-append --------------------------------------------
  lst = []
  threw = false
  try {
    lst.append(lst)
  } catch e {
    threw = str(e).contains("ins-check")
  }
  Check("list self-append raises", threw)

  # --- face 5: ordinary sharing stays silent -------------------------------
  shared = Node()
  d3 = {}
  d3["s"] = shared
  holder = Node()
  holder.next = shared
  d4 = {}
  d4["s"] = shared
  watcher = Node()
  watcher.next = shared
  Check("shared reference stores stay silent", d3.len == 1 && d4.len == 1 && holder.next == shared &&
        watcher.next == shared)

  # --- face 6: beyond the visit budget the check stays silent --------------
  # A chain longer than the DFS budget whose closing edge targets the chain
  # head: the host (tail) sits past the budget inside the value's subgraph,
  # so the check under-reports by design.
  head = Node()
  cur = head
  i = 0
  while i < 12000 {
    nxt = Node()
    cur.next = nxt
    cur = nxt
    i += 1
  }
  threw = false
  try {
    cur.next = head
  } catch e {
    threw = true
  }
  Check("over-budget cycle stays silent", !threw && cur.next == head)

  if fails > 0 {
    exit(1)
  }
  <: "PASS gc/ins-check faces\n"
  exit(0)
}

# Parent: re-run this script as a child with the ins-check token on.
os.setEnv("AL_VM_WATCHDOG", "off")
os.setEnv("AL_GC_STATS", "ins-check")
os.setEnv("AL_INS_CHECK_CHILD", "1")
cmd = %"{sys.executable} {sys.argv[0]} 2>&1"
text = os.popen(cmd, "r")
assert(text.contains("PASS gc/ins-check faces"), %"child did not pass:\n{text}")
for ln : text.split("\n") {
  if ln.contains("FAIL ") {
    print(ln)
  }
}
print("PASS gc/ins-check")
