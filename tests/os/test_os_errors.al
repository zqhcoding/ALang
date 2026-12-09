# Test os error paths
# Updated: type/arg-count errors throw TypeError;
# setEnv/unsetEnv/chDir return void; system decodes wait status.
import os
import sys

mustTypeError = 0

# getEnv type errors throw TypeError
try {
  os.getEnv(42)
  assert(false)
} catch e : TypeError {
}
try {
  os.getEnv(void)
  assert(false)
} catch e : TypeError {
}
try {
  os.getEnv([1, 2])
  assert(false)
} catch e : TypeError {
}
try {
  os.getEnv()
  assert(false)
} catch e : TypeError {
}

# setEnv type errors throw TypeError
try {
  os.setEnv(42, "x")
  assert(false)
} catch e : TypeError {
}
try {
  os.setEnv("x", 42)
  assert(false)
} catch e : TypeError {
}
try {
  os.setEnv("x")
  assert(false)
} catch e : TypeError {
}

# unsetEnv type errors throw TypeError
try {
  os.unsetEnv(42)
  assert(false)
} catch e : TypeError {
}
try {
  os.unsetEnv()
  assert(false)
} catch e : TypeError {
}

# system type errors throw TypeError
try {
  os.system(42)
  assert(false)
} catch e : TypeError {
}
try {
  os.system()
  assert(false)
} catch e : TypeError {
}

# popen type errors throw ValueError for bad mode (mode validated)
try {
  os.popen("echo", "q")
  assert(false, "invalid mode should throw ValueError")
} catch e : ValueError {
} catch e {
  assert(false, "popen bad mode should throw ValueError, got: " + type(e).name)
}
try {
  os.popen(42, "r")
  assert(false)
} catch e : TypeError {
}

# popenBytes also validates mode (mode must be r/w/rb/wb)
try {
  os.popenBytes("echo", "q")
  assert(false, "popenBytes invalid mode should throw ValueError")
} catch e : ValueError {
} catch e {
  assert(false, "popenBytes bad mode should throw ValueError, got: " + type(e).name)
}
try {
  os.popenBytes(42, "r")
  assert(false)
} catch e : TypeError {
}

# chDir type errors throw TypeError
try {
  os.chDir(42)
  assert(false)
} catch e : TypeError {
}
try {
  os.chDir("/nonexistent_dir_xyz_123")
  assert(false, "missing dir should throw FileNotFoundError")
} catch e : FileNotFoundError {
  # syscall failures carry .errno like the fs module's errors
  assert(e.errno == 2, "chDir ENOENT carries errno 2, got: " + str(e.errno))
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# chmod on a missing path carries .errno too. POSIX-only: the Windows
# adapter refuses chmod entirely (the CRT call has no faithful mapping).
if sys.platform != "windows" {
  try {
    os.chmod("/nonexistent_dir_xyz_123/f", 420)
    assert(false, "missing chmod target should throw FileNotFoundError")
  } catch e : FileNotFoundError {
    assert(e.errno == 2, "chmod ENOENT carries errno 2, got: " + str(e.errno))
  } catch e {
    assert(false, "should throw FileNotFoundError, got: " + type(e).name)
  }
}

# uname ignores extra args (returns dict)
r2 = os.uname(42)
assert(type(r2).name == "dict")

print("test_os_errors: PASS")
