#!al
# Positive pins for panic()/recover() at function scope (SPEC 13.6.1):
#   - panic bypasses every catch clause (typed filters included)
#   - recover() inside finally consumes the in-flight panic and yields the
#     payload value; execution resumes normally after the construct
#   - recover() with no in-flight panic returns void
#   - a panic consumed by an inner finally is not visible to an outer finally
# Coroutine-side panic/recover interactions are covered by
# tests/coroutine/test_co_panic_recover_cancel.al.

# -- 1. payload recovery, catch bypassed
function P() {
  try {
    panic("explode")
  } catch e {
    assert(false, "panic must bypass catch")
  } finally {
    r = recover()
    assert(r == "explode", %"recover must return the payload, got {r}")
  }
  return "survived"
}
assert(P() == "survived", "flow must resume normally after recover")

# -- 2. recover() inside a finally with no in-flight panic is void
function Z() {
  r = "unset"
  try {
    r = "body-ran"
  } finally {
    r2 = recover()
    assert(r2 == void, %"recover with no panic must be void, got {r2}")
  }
  return r
}
assert(Z() == "body-ran", "flow must resume after a void recover")

# -- 3. int payload; inner finally consumes, outer finally sees void
function Q() {
  try {
    try {
      panic(42)
    } finally {
      r1 = recover()
      assert(r1 == 42, %"inner recover must get the int payload, got {r1}")
    }
  } finally {
    r2 = recover()
    assert(r2 == void, %"outer recover must see no panic, got {r2}")
  }
  return "q-ok"
}
assert(Q() == "q-ok")

# -- 4. typed catch filters do not intercept panics either
function R() {
  try {
    panic("typed-bypass")
  } catch e : str {
    assert(false, "typed catch must not intercept a panic")
  } finally {
    r = recover()
    assert(r == "typed-bypass", %"recover must still see the payload, got {r}")
  }
  return "r-ok"
}
assert(R() == "r-ok")

<: "PASS: panic/recover basics"
