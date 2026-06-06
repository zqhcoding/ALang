# Test time module
import time

# time() returns float timestamp
t = time.time()
<: type(t).name
<: "\n"
<: bool(t > 0)
<: "\n"

# clock() returns monotonic float
c = time.clock()
<: type(c).name
<: "\n"

# localtime() returns dict with year/month/day/hour/min/sec
lt = time.localtime(t)
<: lt["year"]
<: "\n"
<: lt["month"]
<: "\n"
<: lt["day"]
<: "\n"

# strftime format
<: time.strftime("%Y-%m-%d", t)
<: "\n"