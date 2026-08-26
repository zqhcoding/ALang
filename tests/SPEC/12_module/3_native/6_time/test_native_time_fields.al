#!al
# SPEC §12.3.8 time module field validation
import time

ts = time.time()

# localTime returns dict with all 9 fields
lt = time.localTime(ts)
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

# Field types
assert(type(lt["year"]).name == "int")
assert(type(lt["month"]).name == "int")
assert(type(lt["day"]).name == "int")
assert(type(lt["hour"]).name == "int")
assert(type(lt["min"]).name == "int")
assert(type(lt["sec"]).name == "int")
assert(type(lt["wday"]).name == "int")
assert(type(lt["yday"]).name == "int")
assert(type(lt["isdst"]).name == "int")

# Field ranges
assert(lt["year"] >= 2024)
assert(lt["month"] >= 1 && lt["month"] <= 12)
assert(lt["day"] >= 1 && lt["day"] <= 31)
assert(lt["hour"] >= 0 && lt["hour"] <= 23)
assert(lt["min"] >= 0 && lt["min"] <= 59)
assert(lt["sec"] >= 0 && lt["sec"] <= 60)
assert(lt["wday"] >= 0 && lt["wday"] <= 6)
assert(lt["yday"] >= 0 && lt["yday"] <= 365)

# gmTime returns dict with same fields
gt = time.gmTime(ts)
assert(type(gt).name == "dict")
assert(gt.contains("year"))
assert(gt.contains("month"))
assert(gt.contains("day"))
assert(gt.contains("hour"))
assert(gt.contains("min"))
assert(gt.contains("sec"))
assert(gt.contains("wday"))
assert(gt.contains("yday"))
assert(gt.contains("isdst"))

# Epoch 0 = 1970-01-01 00:00:00 UTC
gt0 = time.gmTime(0.0)
assert(gt0["year"] == 1970)
assert(gt0["month"] == 1)
assert(gt0["day"] == 1)
assert(gt0["hour"] == 0)
assert(gt0["min"] == 0)
assert(gt0["sec"] == 0)
assert(gt0["wday"] == 4)  # Thursday
assert(gt0["yday"] == 0)

# New SPEC: int timestamps are valid; non-numeric args throw TypeError
assert(time.localTime(42).len > 0)
assert(time.gmTime(42).len > 0)
try {
  time.localTime()
  assert(false, "missing arg should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# strftime format codes
fmtY = time.strftime("%Y", ts)
assert(type(fmtY).name == "str")
assert(fmtY.len == 4)
fmtFull = time.strftime("%Y-%m-%d %H:%M:%S", ts)
assert(fmtFull.len == 19)

# Type mismatch throws TypeError (new SPEC)
try {
  time.strftime(42, ts)
  assert(false)
} catch e : TypeError {
}
try {
  time.strftime("%Y", "hello")
  assert(false)
} catch e : TypeError {
}
try {
  time.strftime()
  assert(false)
} catch e : TypeError {
}
