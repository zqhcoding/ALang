# Test os error paths - SPEC 12.3.9
# Updated to new SPEC semantics: type/arg-count errors throw TypeError;
# setEnv/unsetEnv/chDir return void; system decodes wait status.
import os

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

# popen type errors throw ValueError for bad mode (per SPEC: mode validated)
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

# popenBytes also validates mode (SPEC: mode must be r/w/rb/wb)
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
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# uname ignores extra args (returns dict)
r2 = os.uname(42)
assert(type(r2).name == "dict")

print("test_os_errors: PASS")
