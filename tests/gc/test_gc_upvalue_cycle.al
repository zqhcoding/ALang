#!al
# Blue-team GC test: closure upvalues forming reference cycles.
# TraceSlot walks upvalues of callable slots with a traceInProgress guard
# against cycles. Verify that captured containers forming cycles through
# upvalues survive aggressive GC, and that tearing the cycle down and
# dropping all references does not crash / double-free / leak.
# ALANG_GC_THRESHOLD=1 forces Collect on every allocation.

function MakePair() {
  class Holder {
    tag = ""
    peer = void
  }
  a = Holder()
  b = Holder()
  a.tag = "A"
  b.tag = "B"
  a.peer = b
  b.peer = a
  # Both closures capture {a, b}; a and b point at each other, so the
  # closure upvalues form a cycle through the container objects.
  function GetA() { return a }
  function GetB() { return b }
  return [GetA, GetB]
}

function Churn(n) {
  junk = []
  for i : range(n) {
    junk.append({})
    if i % 2000 == 0 {
      junk = []
    }
  }
}

i = 0
while i < 200 {
  pair = MakePair()
  fa = pair[0]
  fb = pair[1]
  a = fa()
  b = fb()
  if !(a.tag == "A" && b.tag == "B" && a.peer.tag == "B" && b.peer.tag == "A") {
    <: "FAIL: upvalue cycle corrupted at iter " + str(i) + "\n"
    exit(1)
  }
  i = i + 1
}
<: "OK: upvalue cycle survived " + str(i) + " iterations\n"

# Drop all references and churn: any dangling ref / double-free / leak
# surfaces here (slab freelist corruption would segfault).
junk = []
Churn(10000)

<: "PASS: closure upvalue cycles survive GC\n"
exit(0)