# Test time.localTime and time.gmTime - SPEC 12.3.8
import time

ts = time.time()

# localTime returns dict with all expected fields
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
assert(lt["month"] >= 1)
assert(lt["month"] <= 12)
assert(lt["day"] >= 1)
assert(lt["day"] <= 31)
assert(lt["hour"] >= 0)
assert(lt["hour"] <= 23)
assert(lt["min"] >= 0)
assert(lt["min"] <= 59)
assert(lt["sec"] >= 0)
assert(lt["sec"] <= 60)
assert(lt["wday"] >= 0)
assert(lt["wday"] <= 6)
assert(lt["yday"] >= 0)
assert(lt["yday"] <= 365)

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

# gmTime should be UTC; year/month/day should match localTime (unless local is near midnight boundary)
assert(gt["year"] == lt["year"] || gt["year"] == lt["year"] - 1 || gt["year"] == lt["year"] + 1)
assert(gt["month"] >= 1)
assert(gt["month"] <= 12)
assert(gt["day"] >= 1)
assert(gt["day"] <= 31)

# Epoch timestamp 0: localTime epoch start (may differ in local tz)
lt0 = time.localTime(0.0)
assert(type(lt0).name == "dict")
assert(lt0.contains("year"))
y0 = lt0["year"]
assert(y0 == 1969 || y0 == 1970)

# gmTime epoch 0 = 1970-01-01 00:00:00 UTC exactly
gt0 = time.gmTime(0.0)
assert(gt0["year"] == 1970)
assert(gt0["month"] == 1)
assert(gt0["day"] == 1)
assert(gt0["hour"] == 0)
assert(gt0["min"] == 0)
assert(gt0["sec"] == 0)
assert(gt0["wday"] == 4)  # Thursday
assert(gt0["yday"] == 0)

# Type mismatch: non-float arg returns empty dict
r1 = time.localTime(42)
assert(type(r1).name == "dict")
assert(r1.len == 0)

r2 = time.localTime("hello")
assert(type(r2).name == "dict")
assert(r2.len == 0)

r3 = time.localTime(void)
assert(type(r3).name == "dict")
assert(r3.len == 0)

r4 = time.gmTime(42)
assert(type(r4).name == "dict")
assert(r4.len == 0)

# Wrong arg count returns empty dict
r5 = time.localTime()
assert(type(r5).name == "dict")
assert(r5.len == 0)

r6 = time.gmTime()
assert(type(r6).name == "dict")
assert(r6.len == 0)

print("test_time_local_gmtime: PASS")
