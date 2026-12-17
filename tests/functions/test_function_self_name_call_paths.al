#!al
# A function reading its own name in value position resolves on every call
# path: a module-scope function reads its module binding (the same value
# another function reads of that name), and a nested function reads the
# running closure. The matrix below pins the entry paths that once reached
# the callee frame without a closure identity: a direct call pushed from
# inside a function, a keyword-argument call, a native callback (sorted key,
# map), an attribute-held callable, and the annotated-default direct-call
# fallback.

# --- module-scope function: the own-name read is the module binding ---

function TopSelf() {
    return id(TopSelf)
}

assert(TopSelf() == id(TopSelf), "own-name read on the entry call path is the module binding")

function CallTopSelf() {
    return TopSelf()
}
assert(CallTopSelf() == id(TopSelf), "own-name read survives a direct call from inside a function")

function ReadTopBinding() {
    return id(TopSelf)
}
assert(CallTopSelf() == ReadTopBinding(), "the read equals the binding read from another function")

function TopKw(n) {
    return id(TopKw) == id(TopKw) ? n : -1
}
assert(TopKw(n = 7) == 7, "own-name read survives a keyword-argument call")

function TopKey(x) {
    return id(TopKey) == id(TopKey) ? -x : 0
}
assert(str(sorted([3, 1, 2], TopKey)) == "[3, 2, 1]", "own-name read survives a native callback")

function TopMap(x) {
    return id(TopMap) == id(TopMap) ? x * 2 : 0
}
assert(str(list(map(TopMap, [1, 2]))) == "[2, 4]", "own-name read survives a map callback")

# --- nested function: the own-name read is the running closure ---

function MakeSelf() {
  function R(n) {
    if n > 0 {
      return R
    }
    return 41
  }
  return R
}
f = MakeSelf()(1)
assert(f(0) == 41, "nested own-name read returns the running closure")

function MakeReassign() {
  function R(n) {
    if n > 0 {
      return R
    }
    return 1
  }
  first = R
  R = function(n) {
    return 2
  }
  return first
}
assert(MakeReassign()(5)(-1) == 1, "nested own-name read ignores the enclosing rebinding")

function KwNested() {
  function R(n) {
    return id(R) == id(R) ? n : -1
  }
  return R(n = 7)
}
assert(KwNested() == 7, "nested own-name read survives a keyword-argument call")

function SortNested() {
  function R(x) {
    return id(R) == id(R) ? -x : 0
  }
  return sorted([3, 1, 2], R)
}
assert(str(SortNested()) == "[3, 2, 1]", "nested own-name read survives a native callback")

function MapNested() {
  function R(x) {
    return id(R) == id(R) ? x * 2 : 0
  }
  return list(map(R, [1, 2]))
}
assert(str(MapNested()) == "[2, 4]", "nested own-name read survives a map callback")

function AttrNested() {
  function R() {
    return id(R) == id(R)
  }
  return R
}
class SelfNameHost {
  fn = void
}
host = SelfNameHost()
host.fn = AttrNested()
assert(host.fn() == true, "nested own-name read survives an attribute-held call")

# The annotated/default-argument self-call takes the direct-call fallback
# (no fast path): captured variables must stay readable across it.
function MakeCounter() {
  count = 0
  function Step(n = 1): int {
    if n > 0 {
      extern count
      count = count + n
      return Step(n = n - 1)
    }
    return count
  }
  return Step
}
assert(MakeCounter()() == 1, "annotated nested self-call keeps captured variables across the fallback")

# Coroutine spawn and generator frames carry the closure identity too.
function SpawnNested() {
  function W() {
    return id(W) == id(W)
  }
  h = co W()
  return h.result
}
assert(SpawnNested() == true, "nested own-name read survives coroutine spawn")

function GenNested() {
  function G() {
    yield id(G) == id(G)
  }
  return G().next()
}
assert(GenNested() == true, "nested own-name read survives a generator frame")

<: "PASS: function self-name call paths\n"
