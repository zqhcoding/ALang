# Pin: generator and sync-primitive type names (SPEC 13.9.1 "generator",
# 13.12 "channel", 13.13 lowercase primitives) and the repeat-next() fault
# contract (SPEC 13.9.1: subsequent next() rethrows the SAME exception -
# identical class and message to the first delivery).

import time

function G() {
  yield 1
}
assert(type(G()).name == "generator", "generator type name: " + type(G()).name)
assert(type(channel(1)).name == "channel", "channel type name: " + type(channel(1)).name)
assert(type(mutex()).name == "mutex", "mutex type name: " + type(mutex()).name)
assert(type(atomic()).name == "atomic", "atomic type name: " + type(atomic()).name)
assert(type(waitGroup()).name == "waitGroup", "waitGroup type name: " + type(waitGroup()).name)
assert(type(coScope()).name == "coScope", "coScope type name: " + type(coScope()).name)

# Repeat next() after a body fault: same class, same message, every time.
function G2() {
  yield 1
  throw Exception("gen-boom")
}
g = G2()
g.next()
first = ""
firstMsg = ""
try {
  g.next()
} catch e {
  first = type(e).name
  firstMsg = e.message
}
assert(first == "Exception", "first next class: " + first)
assert(firstMsg == "gen-boom", "first next message: " + firstMsg)
for i : range(3) {
  again = ""
  againMsg = ""
  try {
    g.next()
  } catch e {
    again = type(e).name
    againMsg = e.message
  }
  assert(again == first, "repeat " + str(i) + " class: " + again)
  assert(againMsg == firstMsg, "repeat " + str(i) + " message: " + againMsg)
}

# Typed subclass faults keep their class across repeats: the exception
# hierarchy is user-constructible, so a generator body can throw a typed
# error and every repeat rethrows the same class (SPEC 13.9.1).
function G3() {
  yield 1
  throw TimeoutError("gen-timeout")
}
g3 = G3()
g3.next()
c3 = ""
m3 = ""
try {
  g3.next()
} catch e {
  c3 = type(e).name
  m3 = e.message
}
assert(c3 == "TimeoutError", "first typed next: " + c3)
assert(m3 == "gen-timeout", "first typed message: " + m3)
try {
  g3.next()
} catch e {
  c3 = type(e).name
  m3 = e.message
}
assert(c3 == "TimeoutError", "repeat typed next: " + c3)
assert(m3 == "gen-timeout", "repeat typed message: " + m3)

# StopIteration exhaustion keeps its repeat contract (existing behavior).
function G4() {
  yield 1
  return "ret"
}
g4 = G4()
g4.next()
try {
  g4.next()
  assert(false, "exhausted generator must throw")
} catch e {
  assert(type(e).name == "StopIteration", "exhaustion class: " + type(e).name)
  assert(e.message == "generator exhausted; return value: ret", "exhaustion message: " + e.message)
}
try {
  g4.next()
  assert(false, "repeat exhaustion must throw")
} catch e {
  assert(type(e).name == "StopIteration", "repeat exhaustion class: " + type(e).name)
}

# Raw-value faults repeat with the same wrapped shape the first delivery had.
function G5() {
  yield 1
  throw "raw-boom"
}
g5 = G5()
g5.next()
m5 = ""
c5 = ""
try {
  g5.next()
} catch e {
  c5 = type(e).name
  m5 = e.message
}
try {
  g5.next()
} catch e {
  assert(type(e).name == c5, "raw repeat class drift: " + type(e).name)
  assert(e.message == m5, "raw repeat message drift: " + e.message)
}

print("PASS generator type name and repeat-next contract")
