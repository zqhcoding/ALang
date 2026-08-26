#!al
# §18.1.4: exception type (RuntimeError caught as exception)
# Per new SPEC §27: type(e).name returns className, e.g. "RuntimeError"
try {
  x = 10 / 0
} catch e {
  assert(type(e).name == "RuntimeError", "div-by-zero should be RuntimeError, got: " + type(e).name)
  assert(e.message != void)
}

try {
  y : int
  z = y + 1
} catch e {
  assert(type(e).name == "RuntimeError", "uninit var should be RuntimeError, got: " + type(e).name)
  assert(e.lineno != void)
}

<: "PASS: §18.1.4 exception type\n"
