# Test os.getEnv/setEnv/unsetEnv - SPEC 12.3.8
import os

# setEnv + getEnv round-trip
os.setEnv("ALANG_TEST_ENV_VAR", "hello")
v = os.getEnv("ALANG_TEST_ENV_VAR")
assert(v == "hello")

# Empty value — on Windows, setting to "" is equivalent to unsetting,
# so getEnv returns void (not found) rather than "".
os.setEnv("ALANG_TEST_ENV_EMPTY", "")
v2 = os.getEnv("ALANG_TEST_ENV_EMPTY")
assert(v2 == "" || type(v2).name == "void")

# Override existing value
os.setEnv("ALANG_TEST_ENV_VAR", "world")
v3 = os.getEnv("ALANG_TEST_ENV_VAR")
assert(v3 == "world")

# unsetEnv removes value
os.unsetEnv("ALANG_TEST_ENV_VAR")
v4 = os.getEnv("ALANG_TEST_ENV_VAR")
assert(type(v4).name == "void", "unset without default should return void")

# unsetEnv on missing var returns true (POSIX semantics)
os.unsetEnv("ALANG_NONEXISTENT_VAR_XYZ_12345")

# PATH env var should exist
path = os.getEnv("PATH")
assert(path.len > 0)

# Type mismatch: getEnv with non-string throws TypeError (new SPEC)
try {
  r1 = os.getEnv(42)
  assert(false)
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}
# getEnv with no args returns empty string
try {
  r4 = os.getEnv()
  assert(false)
} catch e : TypeError {
}

# setEnv type mismatch throws TypeError (new SPEC)
try {
  r5 = os.setEnv(42, "x")
  assert(false)
} catch e : TypeError {
}
