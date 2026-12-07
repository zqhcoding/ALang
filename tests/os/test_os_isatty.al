# Test os.isatty / os.consoleOwned
import os

# isatty: bool for the default fd (stdin) and for explicit fds; both
# verdicts are valid (the runner may pipe the streams or attach a console).
# A closed or unrelated fd is simply false, never an error.
r = os.isatty()
assert(type(r).name == "bool")
assert(type(os.isatty(0)).name == "bool")
assert(type(os.isatty(1)).name == "bool")
assert(type(os.isatty(2)).name == "bool")
assert(os.isatty(9999) == false)
assert(os.isatty() == os.isatty(0))

# Extra args / non-int fd: TypeError; negative fd: ValueError
try {
  os.isatty(1, 2)
  assert(false, "extra args should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}
try {
  os.isatty("x")
  assert(false, "string fd should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}
try {
  os.isatty(-1)
  assert(false, "negative fd should throw ValueError")
} catch e : ValueError {
} catch e {
  assert(false, "expected ValueError, got: " + type(e).name)
}

# consoleOwned: false in every test context -- the runner pipe or an
# inherited console carries other processes; the fresh-console case exists
# only for a double-clicked artifact. POSIX answers false by definition.
c = os.consoleOwned()
assert(type(c).name == "bool")
assert(c == false)
try {
  os.consoleOwned(1)
  assert(false, "extra args should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}

# --- a 64-bit fd spelling must not truncate through int ---
# 2^32 truncated to int wraps to 0 (stdin), which would report stdin's tty
# verdict for a descriptor that cannot exist.
try {
    os.isatty(4294967296)
    assert(false, "fd above 32-bit range should throw ValueError")
} catch e : ValueError {
    assert(e.message.contains("range"))
} catch e {
    assert(false, "expected ValueError, got: " + type(e).name)
}

print("test_os_isatty: PASS")
