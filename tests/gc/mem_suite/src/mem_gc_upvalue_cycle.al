#!al
# GC: closure upvalue reference cycles — leak detection.
# Each MakePair builds two closures whose upvalues (a, b) point at each
# other through container objects, forming a cycle that RC alone cannot
# break. Dropping the closures must leave the cycle garbage for sweep.
# If cycle tracing leaks, RSS grows unbounded (correctness asserts cannot
# see this — the objects are still reachable).

class Holder {
  tag = ""
  peer = void
}

function MakePair() {
  a = Holder()
  b = Holder()
  a.tag = "A"
  b.tag = "B"
  a.peer = b
  b.peer = a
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
while i < 20000 {
  pair = MakePair()
  fa = pair[0]
  fb = pair[1]
  a = fa()
  b = fb()
  assert(a.tag == "A" && b.tag == "B" && a.peer.tag == "B" && b.peer.tag == "A")
  # pair, fa, fb, a, b all dropped — cycle now unreachable, sweep must free
  i = i + 1
}

# Churn forces sweeps between cycles; a leaked cycle grows RSS steadily.
Churn(20000)
<: "done\n"