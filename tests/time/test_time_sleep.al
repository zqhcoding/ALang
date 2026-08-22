# Test time.sleep - SPEC 12.3.8
import time

# sleep(int) - milliseconds
t0 = time.time()
time.sleep(100)
t1 = time.time()
d = t1 - t0
assert(d >= 0.08)
assert(d < 0.5)

# sleep(float) - seconds
t0 = time.time()
time.sleep(0.1)
t1 = time.time()
d = t1 - t0
assert(d >= 0.08)
assert(d < 0.5)

# sleep(0) - returns immediately
t0 = time.time()
time.sleep(0)
t1 = time.time()
assert(t1 - t0 < 0.5)

# sleep(0.0) - returns immediately
t0 = time.time()
time.sleep(0.0)
t1 = time.time()
assert(t1 - t0 < 0.5)

# sleep(negative) - treated as 0 (no error, returns void)
time.sleep(-1)
time.sleep(-0.5)

# sleep returns void (per impl)
r = time.sleep(0)
assert(r == void)

# sleep with no args - returns void (impl behavior)
r2 = time.sleep()
assert(r2 == void)

# sleep with non-numeric arg - returns void (impl: doesn't sleep, doesn't error)
r3 = time.sleep("hello")
assert(r3 == void)
r4 = time.sleep(true)
assert(r4 == void)
r5 = time.sleep(void)
assert(r5 == void)

# Verify time elapsed measurement using clock() (monotonic)
c0 = time.clock()
time.sleep(50)
c1 = time.clock()
assert(c1 - c0 >= 0.04)  # at least 40ms elapsed
assert(c1 - c0 < 0.5)

print("test_time_sleep: PASS")
