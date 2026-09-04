# SPEC §12.3.8: time.sleep unified to seconds; timeNs returns float; strftime accepts int
import time

# Test 1: time.sleep(0.001) means 1 second (was 1 millisecond in old impl)
# This is a behavior change - if old impl is running, this will be very fast (1ms)
# With new impl, this should take ~1 second
start = time.clock()
time.sleep(0.1)  # 100ms
elapsed = time.clock() - start
# Should be at least 0.05 seconds (allowing some tolerance)
# If old impl, elapsed would be ~0.0001 (0.1ms)
assert(elapsed >= 0.05, "sleep(0.1) should take ~0.1s, got: " + elapsed + "s")

# Test 2: time.sleep(0) returns immediately
time.sleep(0)  # should not hang

# Test 3: time.sleep(-1) throws ValueError (was uint32 overflow causing permanent block)
try {
  time.sleep(-1)
  assert(false, "sleep(-1) should throw ValueError")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + type(e).name)
}

# Test 4: time.sleep("hello") throws TypeError
try {
  time.sleep("hello")
  assert(false, "sleep('hello') should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 5: time.timeNs returns large nanosecond value.
# NOTE: stays float because ALang ints are 47-bit (max ~1.4e14) and cannot
# represent epoch ns (~1.7e18); widening is tracked as a separate VM task.
ns = time.timeNs()
assert(type(ns).name == "float", "timeNs should return float, got: " + type(ns).name)
assert(ns > 1700000000000000000.0, "timeNs should be large (epoch ns)")

# Test 6: time.timeMs returns int
ms = time.timeMs()
assert(type(ms).name == "int")
assert(ms > 1700000000000)

# Test 7: time.time returns float
t = time.time()
assert(type(t).name == "float")
assert(t > 1700000000.0)

# Test 8: strftime accepts int timestamp (was float-only, rejecting int)
# With int timestamp, should not return empty string
result = time.strftime("%Y", 1700000000)
assert(result.len > 0, "strftime with int timestamp should return non-empty, got: " + result)

# Test 9: localtime accepts int timestamp
d = time.localTime(1700000000)
assert(type(d).name == "dict", "localTime with int should return dict, got: " + type(d).name)
if d.len > 0 {
  assert(d.year > 0)
}

# Test 10: gmTime accepts int timestamp
g = time.gmTime(1700000000)
assert(type(g).name == "dict")
if g.len > 0 {
  assert(g.year >= 2023)  # 1700000000 is ~Nov 2023
}

# Test 11: gmTime(0) is epoch
g = time.gmTime(0)
if g.len > 0 {
  assert(g.year == 1970, "epoch should be 1970, got: " + g.year)
  assert(g.month == 1)
  assert(g.day == 1)
}

print("test_time_sleep_seconds: all tests passed")
