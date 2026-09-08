#!al
# SPEC §18.1.6: string representation of exception objects
# str(e) matches what `<: e` prints (same ToString path).

# Row 1: Exception instance -> "<filename:lineno:colno>: <message>" (no type prefix)
try {
  throw Exception("custom")
} catch e {
  s = str(e)
  assert(s.endsWith(": custom"))
  assert(s.find(".al:") >= 0)
}

# Row 2: typed exceptions -> "<filename:lineno:colno>: <TypeName>: <message>"
try {
  x = 1 / 0
} catch e2 {
  s2 = str(e2)
  assert(s2.find("ZeroDivisionError: division by zero") >= 0)
  assert(s2.find(".al:") >= 0)
}
try {
  z = int("abc")
} catch e2b {
  s2b = str(e2b)
  assert(s2b.find("ValueError: ") >= 0)
  assert(s2b.find(".al:") >= 0)
}

# Row 3: RuntimeError (VM-thrown) -> "<filename:lineno:colno>: RuntimeError: <message>"
try {
  y = ghost + 1
} catch e3 {
  s3 = str(e3)
  assert(s3.find("ghost") >= 0)
  assert(s3.find(".al:") >= 0)
}

# Row 4: user throw of a plain value -> the value's own string form
try {
  throw "boom"
} catch e4 {
  assert(str(e4) == "boom")
}
try {
  throw 42
} catch e5 {
  assert(str(e5) == "42")
}

<: "PASS: §18.1.6 exception string representation"
