# Test time.sleep - SPEC 12.3.8 (unified seconds semantics)
import time

# sleep(int) - SECONDS now (was milliseconds in the old impl)
t0 = time.time()
time.sleep(0)
t1 = time.time()
assert(t1 - t0 < 0.5)

# sleep(float) - seconds
t0 = time.time()
time.sleep(0.1)
t1 = time.time()
d = t1 - t0
assert(d >= 0.08, "sleep(0.1) should take ~0.1s, got: " + str(d))
assert(d < 0.5)

# sleep(1) means ONE second (old impl treated int as ms and returned in 1ms)
t0 = time.clock()
time.sleep(1)
elapsed = time.clock() - t0
assert(elapsed >= 0.9, "sleep(1) should take ~1s, got: " + str(elapsed))
assert(elapsed < 1.6)

# sleep(0) / sleep(0.0) return immediately
t0 = time.time()
time.sleep(0)
time.sleep(0.0)
assert(time.time() - t0 < 0.5)

# sleep(negative) throws ValueError (old impl uint32-wrapped and blocked forever)
try {
  time.sleep(-1)
  assert(false, "sleep(-1) should throw ValueError")
} catch e : ValueError {
} catch e {
  assert(false, "should throw ValueError, got: " + type(e).name)
}
try {
  time.sleep(-0.5)
  assert(false)
} catch e : ValueError {
}

# sleep returns void
r = time.sleep(0)
assert(r == void)

# sleep with no args throws TypeError
try {
  time.sleep()
  assert(false)
} catch e : TypeError {
}

# sleep with non-number throws TypeError
try {
  time.sleep("hello")
  assert(false)
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

print("test_time_sleep: PASS")
