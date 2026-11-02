# SPEC 14.6 panic/recover: panic unwinding skips catch handlers and runs
# finally landing pads only; recover() inside a finally consumes the panic
# and returns its payload; the flow resumes after the try/finally.
function P() {
  try {
    panic("explode")
  } catch e {
    assert(false, "catch must not run for panics")
  } finally {
    r = recover()
    assert(r == "explode", "recover payload: " + str(r))
  }
  return "survived"
}
assert(P() == "survived", "P return")

# recover() inside a finally without an in-flight panic returns void.
function RV() {
  r = "unset"
  try {
    r = "body"
  } finally {
    v = recover()
    assert(type(v).name == "void", "recover without panic")
  }
  return r
}
assert(RV() == "body", "no-panic recover flow")

# recover() outside a finally is a compile-time rejection (SPEC 14.6.1);
# covered by tests/exception/test_recover_outside_finally_reject.expected.
