# SPEC 13.6 panic/recover: panic unwinding skips catch handlers and runs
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

# recover() without an in-flight panic returns void.
r = recover()
assert(type(r).name == "void", "recover without panic")
