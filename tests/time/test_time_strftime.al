# Test time.strftime - SPEC 12.3.8
import time

ts = time.time()

# Common format codes (POSIX strftime)
fmtY = time.strftime("%Y", ts)
assert(type(fmtY).name == "str")
assert(fmtY.len == 4)
# Year must be a 4-digit string starting with "20"
assert(fmtY[0] == "2")
assert(fmtY[1] == "0")

# %m - month 01-12 (string form to avoid int() base-0 octal bug)
fmtM = time.strftime("%m", ts)
assert(fmtM.len == 2)
m0 = int(fmtM[0])
m1 = int(fmtM[1])
assert(m0 >= 0)
assert(m0 <= 1)
assert(m1 >= 0)
assert(m1 <= 9)

# %d - day 01-31
fmtD = time.strftime("%d", ts)
assert(fmtD.len == 2)
d0 = int(fmtD[0])
assert(d0 >= 0)
assert(d0 <= 3)

# %H - hour 00-23
fmtH = time.strftime("%H", ts)
assert(fmtH.len == 2)
h0 = int(fmtH[0])
assert(h0 >= 0)
assert(h0 <= 2)

# %M - minute 00-59
fmtMin = time.strftime("%M", ts)
assert(fmtMin.len == 2)

# %S - second 00-60 (60 for leap second)
fmtS = time.strftime("%S", ts)
assert(fmtS.len == 2)

# Composite format
fmtFull = time.strftime("%Y-%m-%d %H:%M:%S", ts)
assert(fmtFull.len == 19)
assert(fmtFull[4] == "-")
assert(fmtFull[7] == "-")
assert(fmtFull[10] == " ")
assert(fmtFull[13] == ":")
assert(fmtFull[16] == ":")

# %A - full weekday name
fmtA = time.strftime("%A", ts)
assert(fmtA.len > 0)

# %B - full month name
fmtB = time.strftime("%B", ts)
assert(fmtB.len > 0)

# Empty format string returns empty string
fmtEmpty = time.strftime("", ts)
assert(fmtEmpty == "")

# Literal text in format
fmtLit = time.strftime("hello", ts)
assert(fmtLit == "hello")

# Type mismatch: non-string format returns empty string
r1 = time.strftime(42, ts)
assert(r1 == "")
# Non-float timestamp returns empty string
r2 = time.strftime("%Y", "not a float")
assert(r2 == "")
# Wrong arg count returns empty string
r3 = time.strftime("%Y")
assert(r3 == "")
r4 = time.strftime()
assert(r4 == "")

# Timestamp 0 = epoch (1970-01-01 00:00:00 UTC, may differ in local tz)
fmtEpoch = time.strftime("%Y", 0.0)
yEpoch = int(fmtEpoch)
# Year may be 1969 or 1970 depending on timezone
assert(yEpoch == 1969 || yEpoch == 1970)

print("test_time_strftime: PASS")
