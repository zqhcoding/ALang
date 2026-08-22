# Test time error paths - SPEC 12.3.8
import time

# All time functions accept extra args without error (impl ignores argc beyond registration)
# But wrong types are handled gracefully

# time.time() always works (no args needed)
assert(type(time.time()).name == "float")
assert(type(time.timeMs()).name == "int")
assert(type(time.timeNs()).name == "float")
assert(type(time.clock()).name == "float")

# time.sleep with various arg types doesn't throw
time.sleep(0)
time.sleep(0.0)
time.sleep(-1)
time.sleep(-0.5)
time.sleep()
time.sleep(void)
time.sleep("not a number")
time.sleep(true)
time.sleep(false)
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

# time.gmTime error paths
g1 = time.gmTime()
assert(type(g1).name == "dict")
assert(g1.len == 0)

g2 = time.gmTime(42)
assert(type(g2).name == "dict")
assert(g2.len == 0)

g3 = time.gmTime("hello")
assert(type(g3).name == "dict")
assert(g3.len == 0)

g4 = time.gmTime(void)
assert(type(g4).name == "dict")
assert(g4.len == 0)

print("test_time_errors: PASS")
