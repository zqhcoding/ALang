# Test time error paths
import time

# All time functions accept extra args without error (impl ignores argc beyond registration)
# But wrong types are handled gracefully

# time.time() always works (no args needed)
assert(type(time.time()).name == "float")
assert(type(time.timeMs()).name == "int")
assert(type(time.timeNs()).name == "int")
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
# (~49.7 days) no longer throw - the documented contract falls back to the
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

# time.strftime error paths (TypeError on wrong type/count, ValueError on empty format)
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

# int timestamp is valid (internally converted to time_t)
r = time.strftime("%Y", 0)
assert(type(r).name == "str", "strftime with int ts should return str")
assert(r.len >= 4, "strftime result should be non-empty")

# time.localTime error paths (TypeError on wrong type/count)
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

# gmTime(42) is a VALID timestamp now (int accepted)
g42 = time.gmTime(42)
assert(g42.len > 0)
assert(g42["year"] == 1970)

# --- NaN/inf timestamps and delays are ValueError, not platform garbage ---
nan = 0.0
inf = 1.0
{
    big = 1e300
    inf = big * big      # float overflow saturates to +inf
    nan = inf - inf      # inf - inf is the NaN producer
}
try {
    time.gmTime(nan)
    assert(false, "gmTime(NaN) should throw ValueError")
} catch e : ValueError {
    assert(e.message.contains("range"))
} catch e {
    assert(false, "expected ValueError, got: " + type(e).name)
}
try {
    time.gmTime(inf)
    assert(false, "gmTime(inf) should throw ValueError")
} catch e : ValueError {
} catch e {
    assert(false, "expected ValueError, got: " + type(e).name)
}
try {
    time.localTime(-inf)
    assert(false, "localTime(-inf) should throw ValueError")
} catch e : ValueError {
} catch e {
    assert(false, "expected ValueError, got: " + type(e).name)
}
try {
    time.sleep(nan)
    assert(false, "sleep(NaN) should throw ValueError")
} catch e : ValueError {
    assert(e.message.contains("finite"))
} catch e {
    assert(false, "expected ValueError, got: " + type(e).name)
}
try {
    time.sleep(inf)
    assert(false, "sleep(inf) should throw ValueError")
} catch e : ValueError {
} catch e {
    assert(false, "expected ValueError, got: " + type(e).name)
}

# --- extra arguments are a TypeError, never silently ignored ---
try {
    time.gmTime(0, 99)
    assert(false, "gmTime extra arg should throw TypeError")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}
try {
    time.localTime(0, 9)
    assert(false, "localTime extra arg should throw TypeError")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}
try {
    time.strftime("%Y", 0, 1)
    assert(false, "strftime extra arg should throw TypeError")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}
try {
    time.sleep(0.01, 2)
    assert(false, "sleep extra arg should throw TypeError")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

print("test_time_errors: PASS")
