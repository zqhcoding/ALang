# SPEC §12.3.8: time new interfaces - monotonic, monotonicMs, monotonicNs, now
# TODO: impl pending - all tests RED until new interfaces are implemented
import time

# Test 1: time.monotonic returns float (alias for clock)
m1 = time.monotonic()
assert(type(m1).name == "float", "monotonic should return float, got: " + type(m1).name)
assert(m1 >= 0.0, "monotonic should be non-negative")

# Test 2: time.monotonic is monotonically increasing
m1 = time.monotonic()
m2 = time.monotonic()
assert(m2 >= m1, "monotonic should be non-decreasing")

# Test 3: time.monotonicMs returns int
ms = time.monotonicMs()
assert(type(ms).name == "int", "monotonicMs should return int, got: " + type(ms).name)
assert(ms >= 0)

# Test 4: time.monotonicNs returns float (47-bit int limit on ns magnitudes)
ns = time.monotonicNs()
assert(type(ns).name == "float", "monotonicNs should return float, got: " + type(ns).name)
assert(ns >= 0.0)

# Test 5: time.now returns dict with sec and nsec
n = time.now()
assert(type(n).name == "dict", "now should return dict, got: " + type(n).name)
assert(type(n.sec).name == "int", "now.sec should be int")
assert(type(n.nsec).name == "int", "now.nsec should be int")
assert(n.sec > 1700000000, "sec should be recent epoch time")
assert(n.nsec >= 0 && n.nsec < 1000000000, "nsec should be 0-999999999")

# Test 6: time.clock still works (existing function)
c = time.clock()
assert(type(c).name == "float")
assert(c >= 0.0)

# Test 7: monotonic and clock return same magnitude
m = time.monotonic()
c = time.clock()
# Both are steady_clock, so should be in same range
# Just check both are positive floats
assert(m >= 0.0 && c >= 0.0)

print("test_time_new_interfaces: all tests passed")
