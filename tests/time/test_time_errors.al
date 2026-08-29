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
# Coroutine timer path: huge sleeps (> ~49.7 days) exceed uint32-ms timer
try {
  time.sleep(5000000.0)
  assert(false, "huge sleep should throw ValueError")
} catch e : ValueError {
} catch e {
  assert(false, "huge sleep should throw ValueError, got: " + type(e).name)
}
time.sleep([1, 2, 3])

# time.strftime error paths
assert(time.strftime() == "")
assert(time.strftime("%Y") == "")  # missing ts
assert(time.strftime(42, 0.0) == "")  # non-string format
assert(time.strftime("%Y", "hello") == "")  # non-float ts
assert(time.strftime("%Y", 42) == "")  # int ts (impl requires float)

# time.localTime error paths
r1 = time.localTime()
assert(type(r1).name == "dict")
assert(r1.len == 0)

r2 = time.localTime(42)  # int, not float
assert(type(r2).name == "dict")
assert(r2.len == 0)

r3 = time.localTime("hello")
assert(type(r3).name == "dict")
assert(r3.len == 0)

r4 = time.localTime(void)
assert(type(r4).name == "dict")
assert(r4.len == 0)

r5 = time.localTime(true)
assert(type(r5).name == "dict")
assert(r5.len == 0)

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
