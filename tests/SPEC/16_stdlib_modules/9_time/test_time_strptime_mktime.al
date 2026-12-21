#!al
# SPEC 16.9: strptime parses under a format into the localTime dict, and
# mkTime turns that dict back into epoch seconds.
import time

stamp = 1766324147
text = time.strftime("%Y-%m-%d %H:%M:%S", stamp)
parsed = time.strptime(text, "%Y-%m-%d %H:%M:%S")
assert(parsed["year"] == time.localTime(stamp)["year"], "the year matches localTime")
assert(time.mkTime(parsed) == stamp, "strptime and mkTime invert localTime")
<: "PASS: strptime and mkTime\n"
