#!al
# Blue-team GC test: cycles spanning multiple container types (Object /
# Array / Dict / Set) with interned-string keys and unique-string values at
# the leaves. Exercises the Object non-recursive DecRefChildStrings rule
# (container children are swept independently), the string keep-alive rule,
# and the string re-collection pass. ALANG_GC_THRESHOLD=1.

class Node {
  tag = ""
  peers = void
}

function BuildCycle(k) {
  class Payload {
    name = ""
    holder = void
  }
  n1 = Node()
  n2 = Node()
  n1.tag = "n1-" + str(k)
  n2.tag = "n2-" + str(k)
  # list holds dicts that hold objects that point back -> cross-type cycle
  d1 = {}
  d1["self"] = n1
  d2 = {}
  d2["self"] = n2
  lst = [d1, d2]
  n1.peers = lst
  n2.peers = lst
  # unique strings at leaves
  p = Payload()
  p.name = "payload-" + str(k) + "-" + str(k * k)
  d1["payload"] = p
  d2["payload"] = p
  # set of objects
  s = set()
  s.add(n1)
  s.add(n2)
  d1["set"] = s
  return n1
}

function Churn(n) {
  junk = []
  for i : range(n) {
    junk.append({})
  }
}

i = 0
while i < 300 {
  head = BuildCycle(i)
  # verify reachable through the cycle
  if !(head.tag == "n1-" + str(i)) {
    <: "FAIL: cycle head corrupted\n"
    exit(1)
  }
  d0 = head.peers[0]
  if !(d0["self"].tag == "n1-" + str(i)) {
    <: "FAIL: cycle self-ref corrupted\n"
    exit(1)
  }
  p = d0["payload"]
  if !(p.name == "payload-" + str(i) + "-" + str(i * i)) {
    <: "FAIL: leaf string payload corrupted\n"
    exit(1)
  }
  s = d0["set"]
  if !s.contains(head) {
    <: "FAIL: set member lost\n"
    exit(1)
  }
  Churn(10)
  i = i + 1
}

<: "PASS: cross-container cycles with string leaves survive GC\n"
exit(0)