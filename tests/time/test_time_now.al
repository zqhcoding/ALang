# Test time.time/timeMs/timeNs/clock - SPEC 12.3.8
import time

# time() returns float Unix epoch seconds
t = time.time()
assert(type(t).name == "float")
assert(t > 1700000000.0)  # current epoch > 2023

# timeMs() returns int milliseconds
ms = time.timeMs()
assert(type(ms).name == "int")
assert(ms > 0)

# timeNs() returns int64 nanoseconds (heap-boxed beyond the inline Int47 range)
ns = time.timeNs()
assert(type(ns).name == "int")
assert(ns > 0)

# clock() returns monotonic float seconds
c = time.clock()
assert(type(c).name == "float")
assert(c >= 0.0)

# Cross-check: timeMs ≈ time * 1000 (within a few seconds tolerance)
assert(ms > t * 1000.0 - 5000)
assert(ms < t * 1000.0 + 5000)

# Cross-check: timeNs ≈ timeMs * 1_000_000 (within tolerance)
assert(ns > ms * 1000000.0 - 5000000000.0)
assert(ns < ms * 1000000.0 + 5000000000.0)

# Monotonicity: calling in sequence should produce non-decreasing values
t1 = time.time()
t2 = time.time()
assert(t2 >= t1)

ms1 = time.timeMs()
ms2 = time.timeMs()
assert(ms2 >= ms1)

ns1 = time.timeNs()
ns2 = time.timeNs()
assert(ns2 >= ns1)

c1 = time.clock()
c2 = time.clock()
assert(c2 >= c1)

# Extra arguments throw TypeError (SPEC sec.12.3.8 signatures take no params)
try {
  r1 = time.time(42)
  assert(false, "time.time with extra arg should throw TypeError")
} catch e : TypeError {
}
try {
  r2 = time.timeMs(42)
  assert(false, "time.timeMs with extra arg should throw TypeError")
} catch e : TypeError {
}
try {
  r3 = time.timeNs(42)
  assert(false, "time.timeNs with extra arg should throw TypeError")
} catch e : TypeError {
}
try {
  r4 = time.clock(42)
  assert(false, "time.clock with extra arg should throw TypeError")
} catch e : TypeError {
}
try {
  r5 = time.now(42)
  assert(false, "time.now with extra arg should throw TypeError")
} catch e : TypeError {
}

print("test_time_now: PASS")
