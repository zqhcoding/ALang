#!al
# exception type (ZeroDivisionError caught as exception)
# type(e).name returns className, e.g. "ZeroDivisionError"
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
  assert(type(e).name == "NameError", "uninit var should be NameError, got: " + type(e).name)
  assert(e.lineno != void)
}

<: "PASS: exception type\n"
