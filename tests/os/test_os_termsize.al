# Test os.getTermSize - SPEC 12.3.9 (updated: failed query raises OSError)
import os

# In a non-TTY environment (test runner pipes) getTermSize throws OSError;
# on a real TTY it returns positive cols/rows. Both paths are validated.

try {
  ts = os.getTermSize()
  # TTY path: dict with positive ints
  assert(type(ts).name == "dict")
  assert(ts.contains("cols"))
  assert(ts.contains("rows"))
  assert(type(ts["cols"]).name == "int")
  assert(type(ts["rows"]).name == "int")
  assert(ts["cols"] > 0)
  assert(ts["rows"] > 0)

  # Consistent values across calls (terminal size shouldn't change rapidly)
  ts3 = os.getTermSize()
  assert(ts3["cols"] == ts["cols"])
  assert(ts3["rows"] == ts["rows"])
} catch e : OSError {
  # Non-TTY path (runner pipe): must be an explicit OSError, never fake data
  assert(e.message.contains("terminal size"), "unexpected error: " + e.message)
}

# Extra args: signature takes no params -> TypeError
try {
  ts2 = os.getTermSize(42)
  assert(false, "extra arg should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}

print("test_os_termsize: PASS")
