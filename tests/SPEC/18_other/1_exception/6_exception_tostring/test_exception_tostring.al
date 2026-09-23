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

# Row 5: e.toString() method form. Both exception shapes (raw VM exception
# slots and user Exception instances) stringify as the full form, matching
# str(e) - the CallMethod dispatcher handles raw exception slots the same way
# the attribute path does.
try {
  x = 10 / 0
} catch e6 {
  t6 = e6.toString()
  assert(t6.find("ZeroDivisionError: division by zero") >= 0)
  assert(t6.find(".al:") >= 0)
}
try {
  throw Exception("user one")
} catch e7 {
  t7 = e7.toString()
  assert(t7.find(": user one") >= 0)
  assert(t7.find(".al:") >= 0)
}

<: "PASS: §18.1.6 exception string representation"
