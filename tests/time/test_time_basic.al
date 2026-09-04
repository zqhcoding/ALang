# Test time module
import time

# ── time() returns float ──
t = time.time()
assert(type(t).name == "float")
assert(t > 0)

# ── timeMs() returns int, ~1000x time() ──
ms = time.timeMs()
assert(type(ms).name == "int")
assert(ms > 0)

# timeMs() and time() should be roughly consistent
# (within a few seconds of each other)
assert(ms > t * 1000 - 5000)
assert(ms < t * 1000 + 5000)

# ── timeNs() returns int (int64, may exceed inline Int47 via heap boxing) ──
ns = time.timeNs()
assert(type(ns).name == "int")
assert(ns > 0)

assert(ns > ms * 1000000.0 - 5000000000.0)
assert(ns < ms * 1000000.0 + 5000000000.0)

# ── clock() returns monotonic float ──
c = time.clock()
assert(type(c).name == "float")
assert(c >= 0)

# ── sleep(int) — SECONDS (new SPEC unification) ──
t0 = time.time()
time.sleep(0.1)
t1 = time.time()
d = t1 - t0
assert(d >= 0.08)
assert(d < 0.5)

# ── sleep(float) — seconds ──
t0 = time.time()
time.sleep(0.1)
t1 = time.time()
d = t1 - t0
assert(d >= 0.08)
assert(d < 0.5)

# ── localTime() returns dict ──
lt = time.localTime(t)
assert(type(lt).name == "dict")
assert(lt.contains("year"))
assert(lt.contains("month"))
assert(lt.contains("day"))
assert(lt.contains("hour"))
assert(lt.contains("min"))
assert(lt.contains("sec"))
assert(lt.contains("wday"))
assert(lt.contains("yday"))
assert(lt.contains("isdst"))
y = lt["year"]
assert(type(y).name == "int")
assert(y >= 2024)

# ── gmTime() returns dict ──
gt = time.gmTime(t)
assert(type(gt).name == "dict")
assert(gt.contains("year"))
assert(gt.contains("month"))

# localTime and gmTime may differ by the timezone offset; when the offset
# crosses a day/month/year boundary the calendar fields differ too, so only
# range-check the gmTime fields here (localTime fields are checked above).
assert(gt["year"] >= 2024)
assert(gt["month"] >= 1 && gt["month"] <= 12)
assert(gt["day"] >= 1 && gt["day"] <= 31)

# ── strftime ──
fmt = time.strftime("%Y-%m-%d", t)
assert(type(fmt).name == "str")
assert(fmt.len == 10)

# ── timeMs() monotonic check ──
m0 = time.timeMs()
time.sleep(0.05)
m1 = time.timeMs()
assert(m1 >= m0)

# ── timeNs() monotonic check ──
n0 = time.timeNs()
time.sleep(0.05)
n1 = time.timeNs()
assert(n1 >= n0)

<: "All time module tests passed!\n"
