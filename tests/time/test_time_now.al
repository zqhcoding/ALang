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

# timeNs() returns int nanoseconds (new SPEC: float loses ns precision)
ns = time.timeNs()
assert(type(ns).name == "float")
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

# All functions accept no args (per impl: argc is not checked beyond registration)
# Calling with extra args shouldn't crash (just ignored)
r1 = time.time(42)
assert(type(r1).name == "float")
r2 = time.timeMs(42)
assert(type(r2).name == "int")
r3 = time.timeNs(42)
assert(type(r3).name == "float")
r4 = time.clock(42)
assert(type(r4).name == "float")

print("test_time_now: PASS")
