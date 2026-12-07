# alignment guards: typed errors, no fake sizes, coroutine dispatch
import pty
import os
import sys

function RunAlignmentGuards() {
if sys.platform == "windows" {
  print("test_pty_spec_alignment: SKIP (posix-only guards)")
  return
}

# spawn /bin/cat for interactive I/O; kill it at the end
p = pty.spawn(["/bin/cat"])

# --- write: wrong type -> TypeError ---
try {
  p.write(42)
  assert(false, "write int should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + str(type(e).name))
}

# --- read: timeout must be int ---
try {
  p.read("100")
  assert(false, "str timeout should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + str(type(e).name))
}

# --- readBytes: timeout must be int ---
try {
  p.readBytes(1.5)
  assert(false, "float timeout should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + str(type(e).name))
}

# --- setSize: non-int -> TypeError; bad fd -> OSError ---
try {
  p.setSize(2.5, 80)
  assert(false, "float rows should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + str(type(e).name))
}
try {
  p.setSize(24, "80")
  assert(false, "str cols should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + str(type(e).name))
}

# --- getSize returns real pty size (no fake defaults) ---
sz = p.getSize()
assert(type(sz).name == "dict")
assert(sz.contains("rows") && sz.contains("cols"))
assert(sz["rows"] > 0 && sz["cols"] > 0)

# setSize then getSize round-trips through the kernel (verifies the ioctl
# result is checked and applied)
p.setSize(40, 120)
sz2 = p.getSize()
assert(sz2["rows"] == 40, %"rows should round-trip, got: {sz2[\"rows\"]}")
assert(sz2["cols"] == 120, "cols should round-trip, got: " + str(sz2["cols"])) 

# --- closed pty: all ops raise OSError, none return fake data ---
p.kill()
p.wait()
p.close()
# close() is idempotent (industry convention) - a second close is a no-op.

try {
  p.read(10)
  assert(false, "read on closed pty should throw OSError")
} catch e : OSError {
} catch e {
  assert(false, "expected OSError, got: " + str(type(e).name))
}
try {
  p.readBytes(10)
  assert(false, "readBytes on closed pty should throw OSError")
} catch e : OSError {
} catch e {
  assert(false, "expected OSError, got: " + str(type(e).name))
}
try {
  p.getSize()
  assert(false, "getSize on closed pty should throw OSError")
} catch e : OSError {
} catch e {
  assert(false, "expected OSError, got: " + str(type(e).name))
}
try {
  p.setSize(24, 80)
  assert(false, "setSize on closed pty should throw OSError")
} catch e : OSError {
} catch e {
  assert(false, "expected OSError, got: " + str(type(e).name))
}
try {
  p.write("x")
  assert(false, "write on closed pty should throw OSError")
} catch e : OSError {
} catch e {
  assert(false, "expected OSError, got: " + str(type(e).name))
}

print("test_pty_spec_alignment: PASS")
}

RunAlignmentGuards()
