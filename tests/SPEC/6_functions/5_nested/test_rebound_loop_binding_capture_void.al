#!al
# A local name first bound in one loop's body, then re-bound in a later
# loop's body of the same function and captured by a closure created in the
# later loop, must follow the block-binding capture rule: the captured
# binding lives with the closure, isolated per iteration (SPEC 3.4 "block
# bindings captured by a closure stay alive with the closure"; the loop
# back-edge closes captured body bindings per iteration exactly like
# for-in element bindings).
#
# Observed: after the defining function returned, the closure reads the
# captured name as void - "TypeError: expected object or string slot for
# CallMethod, got: void" at the method call on the captured value.
# Runtime evidence: every iteration's closure shares ONE open upvalue
# aliasing the pooled slot (no per-iteration close for that slot at the
# back edge), the loop exit clears the slot as if it were uncaptured, and
# the frame-exit close publishes the cleared void into the upvalue.
#
# Expected: each closure sees its own iteration's final value; every call
# returns "bad" and never void.

class Box {
  n = 0
  function Init(n) {
    this.n = n
    return this
  }
  function Check(x) {
    return x >= this.n ? "ok" : "bad"
  }
}

function Build() {
  fns = []
  # Loop 1 binds `b` in its body; the binding dies at the loop exit and
  # the value is read inside the body (mirrors a real lookup use).
  for i : range(3) {
    b = Box().Init(i)
    if b.n < 0 {
      print("never")
    }
  }
  # Loop 2 re-binds `b` in its body and captures it in a closure.
  for i : range(3) {
    b = Box().Init(i + 10)
    fns.append(function (x) {
      return b.Check(x)
    })
  }
  return fns
}

fns = Build()
for k : range(3) {
  r = fns[k](2)
  assert(r == "bad", "closure " + str(k) + " must see its own iteration's value, got: " + str(r))
}

<: "PASS: re-bound loop body binding captured by a closure"
