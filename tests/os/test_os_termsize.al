# Test os.getTermSize - SPEC 12.3.8
import os

# getTermSize returns dict with cols and rows fields
ts = os.getTermSize()
assert(type(ts).name == "dict")
assert(ts.contains("cols"))
assert(ts.contains("rows"))

# Field types are int
assert(type(ts["cols"]).name == "int")
assert(type(ts["rows"]).name == "int")

# Values are positive (defaults to 80x24 when not a TTY)
c = ts["cols"]
r = ts["rows"]
assert(c > 0)
assert(r > 0)
# Common values: 80x24 default, or larger if running in real TTY
assert(c >= 80)
assert(r >= 24)

# getTermSize ignores args (always returns dict)
ts2 = os.getTermSize(42)
assert(type(ts2).name == "dict")
assert(ts2.contains("cols"))
assert(ts2.contains("rows"))

# Returns consistent values across calls (terminal size shouldn't change rapidly)
ts3 = os.getTermSize()
assert(ts3["cols"] == ts["cols"])
assert(ts3["rows"] == ts["rows"])

print("test_os_termsize: PASS")
