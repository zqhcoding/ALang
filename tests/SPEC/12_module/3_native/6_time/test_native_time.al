#!al
import time

# time.time()
t = time.time()
assert(type(t).name == "float")
assert(t > 0)

# time.timeMs()
ms = time.timeMs()
assert(type(ms).name == "int")
assert(ms > 0)

# time.timeNs() — returns float (nanosecond timestamps exceed 48-bit int range)
ns = time.timeNs()
assert(type(ns).name == "float")
assert(ns > 0)

# time.clock()
c = time.clock()
assert(type(c).name == "float")
assert(c >= 0)

# time.sleep() — int = milliseconds, float = seconds
t0 = time.time()
time.sleep(0.1)    # 100ms
t1 = time.time()
d1 = t1 - t0
assert(d1 >= 0.08)
assert(d1 < 0.5)

t0 = time.time()
time.sleep(0.1)    # 0.1s = 100ms
t1 = time.time()
d2 = t1 - t0
assert(d2 >= 0.08)
assert(d2 < 0.5)
