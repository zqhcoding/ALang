#!al
# A named nested function reading its own name in value position resolves to
# the running closure: no capture of the enclosing binding is formed, so the
# closure never holds itself through an upvalue. The keyword self-call form
# resolves to the running closure too; sibling recursion through the parent's
# binding is unaffected.
function MakeSelfFn() {
  function R(n) {
    if n > 0 {
      return R
    }
    return 41
  }
  return R
}

assert(MakeSelfFn()(0) == 41, "plain nested function works")
f = MakeSelfFn()(1)
assert(f(0) == 41, "own-name read returns the running closure: " + str(f(0)))
assert(f(-5) == 41, "the returned closure stays callable")

function KwSelf(n) {
  if n <= 0 {
    return "end"
  }
  return KwSelf(n = n - 1)
}
assert(KwSelf(3) == "end", "keyword self-call resolves to the running closure")

function Siblings() {
  function Twice(v) {
    return v * 2
  }
  function Quad(v) {
    return Twice(v) * 2
  }
  return Quad
}
assert(Siblings()(3) == 12, "sibling capture through the parent binding still works")

# The own-name read does not consult the enclosing binding: reassigning the
# binding after the function was created leaves the body's own-name read on
# the original running closure (the variable may be reassigned freely).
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
f2 = MakeReassign()
v2 = f2(5)
assert(v2(-1) == 1, "own-name read ignores the enclosing reassignment, got " + str(v2(-1)))

<: "PASS: nested self-name\n"
