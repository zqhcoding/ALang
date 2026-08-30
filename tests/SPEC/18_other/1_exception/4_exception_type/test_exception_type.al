#!al
# Sec. 18.1.4: exception type (ZeroDivisionError caught as exception)
# Per SPEC Sec. 27: type(e).name returns className, e.g. "ZeroDivisionError"
try {
  x = 10 / 0
} catch e {
  assert(type(e).name == "ZeroDivisionError", "div-by-zero should be ZeroDivisionError, got: " + type(e).name)
  assert(e.message != void)
}

try {
  y : int
  z = y + 1
} catch e {
  assert(type(e).name == "RuntimeError", "uninit var should be RuntimeError, got: " + type(e).name)
  assert(e.lineno != void)
}

<: "PASS: Sec. 18.1.4 exception type\n"
