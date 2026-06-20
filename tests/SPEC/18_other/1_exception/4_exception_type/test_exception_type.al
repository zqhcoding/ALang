#!al
# §18.1.4: exception type (RuntimeError caught as exception)
try {
  x = 10 / 0
} catch e {
  assert(type(e).name == "exception")
  assert(e.message != void)
}

try {
  y : int
  z = y + 1
} catch e {
  assert(type(e).name == "exception")
  assert(e.lineno != void)
}

<: "PASS: §18.1.4 exception type\n"
