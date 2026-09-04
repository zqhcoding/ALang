# Test time error paths - SPEC 12.3.8
import time

# All time functions accept extra args without error (impl ignores argc beyond registration)
# But wrong types are handled gracefully

# time.time() always works (no args needed)
assert(type(time.time()).name == "float")
assert(type(time.timeMs()).name == "int")
assert(type(time.timeNs()).name == "float")
assert(type(time.clock()).name == "float")

# time.sleep: valid args return void; invalid args throw per new SPEC
assert(time.sleep(0) == void)
assert(time.sleep(0.0) == void)
try {
  time.sleep(-1)
  assert(false, "negative should throw ValueError")
} catch e : ValueError {
}
try {
  time.sleep(-0.5)
  assert(false)
} catch e : ValueError {
}
try {
  time.sleep()
  assert(false)
} catch e : TypeError {
}
try {
  time.sleep(void)
  assert(false)
} catch e : TypeError {
}
try {
  time.sleep("not a number")
  assert(false)
} catch e : TypeError {
}
try {
  time.sleep(true)
  assert(false, "bool is not a number")
} catch e : TypeError {
}
# Coroutine timer path: sleeps longer than the uint32-ms timer range
# (~49.7 days) no longer throw - SPEC sec.12.3.8 says they fall back to the
# thread pool. The real behavior cannot be exercised in a test (it would
# actually sleep for months), so we only verify argument validation paths.
# sleep with non-numeric argument throws TypeError
try {
  time.sleep([1, 2, 3])
  assert(false, "sleep with list should throw")
} catch e : TypeError {
} catch e {
  assert(false, "sleep with list should throw TypeError, got: " + type(e).name)
}

# time.strftime error paths (SPEC: TypeError on wrong type/count, ValueError on empty format)
try {
  time.strftime()
  assert(false, "strftime() with no args should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "strftime() should throw TypeError, got: " + type(e).name)
}

try {
  time.strftime("%Y")
  assert(false, "strftime with missing ts should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "strftime with missing ts should throw TypeError, got: " + type(e).name)
}

try {
  time.strftime(42, 0.0)
  assert(false, "strftime with non-string format should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "strftime with non-string format should throw TypeError, got: " + type(e).name)
}

try {
  time.strftime("%Y", "hello")
  assert(false, "strftime with non-numeric ts should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "strftime with non-numeric ts should throw TypeError, got: " + type(e).name)
}

# int timestamp is valid per SPEC (internally converted to time_t)
r = time.strftime("%Y", 0)
assert(type(r).name == "str", "strftime with int ts should return str")
assert(r.len >= 4, "strftime result should be non-empty")

# time.localTime error paths (SPEC: TypeError on wrong type/count)
try {
  r1 = time.localTime()
  assert(false, "localTime() with no args should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "localTime() should throw TypeError, got: " + type(e).name)
}

try {
  r3 = time.localTime("hello")
  assert(false, "localTime with non-numeric should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "localTime with non-numeric should throw TypeError, got: " + type(e).name)
}

try {
  r4 = time.localTime(void)
  assert(false, "localTime with void should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "localTime with void should throw TypeError, got: " + type(e).name)
}

# localTime with valid int timestamp returns non-empty dict
r2 = time.localTime(0)
assert(type(r2).name == "dict", "localTime(0) should return dict")
assert(r2.len > 0, "localTime(0) should have fields")

# time.gmTime/localTime error paths now throw TypeError
try {
  g1 = time.gmTime()
  assert(false)
} catch e : TypeError {
}
try {
  g3 = time.gmTime("hello")
  assert(false)
} catch e : TypeError {
}
try {
  g4 = time.gmTime(void)
  assert(false)
} catch e : TypeError {
}

# sleep error paths
try {
  time.sleep(-1)
  assert(false)
} catch e : ValueError {
}

# gmTime(42) is a VALID timestamp now (int accepted per SPEC)
g42 = time.gmTime(42)
assert(g42.len > 0)
assert(g42["year"] == 1970)

print("test_time_errors: PASS")
