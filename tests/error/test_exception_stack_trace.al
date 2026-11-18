#!al
# Uncaught exceptions render the full ALang call chain (innermost first)
# after the throw-point header: one "at <function> (<file>:<line>)" line per
# frame plus the module-level <main> frame. AL_STACKTRACE=0 opts out.
function Outer() {
  return Inner()
}

function Inner() {
  return 1 / 0
}

Outer()
