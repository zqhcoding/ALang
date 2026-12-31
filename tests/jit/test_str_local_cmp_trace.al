#!al
# Hot-loop string equality against plain string locals traces as a guarded
# pointer compare: the typed load guards the string tag, the constant bakes
# as full slot bits under the recorded encoding, and any runtime mismatch
# (different object, different tag encoding, or a re-assigned non-string
# value) side-exits to the interpreter, which answers by content. This lock
# pins the observable contract across those paths: hit-heavy loops, unique
# runtime-built strings of equal content, mixed-type reassignment and
# local-vs-local compares all answer identically to the interpreter.
# Dual mode (.jitoff) plus a traced-coverage check (.jitdump): the hit loop
# must actually compile a trace, not merely execute correctly. The loops
# live in function frames (module-frame loops stay interpreted by design).

function HitHeavy() {
  # -- hit-heavy loop: a plain string local compared against a constant tag.
  # The equal compare records true every round, so the loop traces and runs
  # its guard as a pointer compare.
  tag = "loading"
  hits = 0 : int
  i = 0 : int
  while i < 200000 {
    if tag == "loading" {
      hits = hits + 1
    }
    i = i + 1
  }
  assert(hits == 200000, "hit loop must count every round: " + str(hits))
}

function BuiltEqual() {
  # -- unique runtime-built string of equal content: the pointer differs
  # from the interned constant, so every round side-exits to the
  # interpreter and the content compare answers true there.
  built = "load" + "ing"
  hits2 = 0 : int
  j = 0 : int
  while j < 100000 {
    if built == "loading" {
      hits2 = hits2 + 1
    }
    j = j + 1
  }
  assert(hits2 == 100000, "built-equal loop must answer true: " + str(hits2))
}

function MixedTypeReassign() {
  # -- mixed-type reassignment: the local flips to a non-string mid-loop,
  # the type guard side-exits, and the interpreter keeps the loop correct.
  value = "ready"
  ready = 0 : int
  other = 0 : int
  k = 0 : int
  while k < 100000 {
    if k == 50000 {
      value = 7
    }
    if value == "ready" {
      ready = ready + 1
    } else {
      other = other + 1
    }
    k = k + 1
  }
  assert(ready == 50000, "string rounds answer true: " + str(ready))
  assert(other == 50000, "non-string rounds answer false: " + str(other))
}

function LocalVsLocal() {
  # -- local-vs-local equality with a single encoding: two locals holding
  # the same literal compare through the slot-bits compare.
  a = "stream"
  b = "stream"
  pair = 0 : int
  m = 0 : int
  while m < 100000 {
    if a == b {
      pair = pair + 1
    }
    m = m + 1
  }
  assert(pair == 100000, "local-local equal loop: " + str(pair))

  # -- local-vs-local with a unique copy of equal content: side-exits answer
  # through the interpreter.
  c = "st" + "ream"
  pair2 = 0 : int
  n = 0 : int
  while n < 100000 {
    if a == c {
      pair2 = pair2 + 1
    }
    n = n + 1
  }
  assert(pair2 == 100000, "local-local built-equal loop: " + str(pair2))
}

HitHeavy()
BuiltEqual()
MixedTypeReassign()
LocalVsLocal()
<: "ok"
