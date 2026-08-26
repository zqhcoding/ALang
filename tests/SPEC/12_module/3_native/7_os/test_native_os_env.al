#!al
# SPEC §12.3.8 os module env validation
import os

# setEnv + getEnv round-trip
os.setEnv("ALANG_SPEC_TEST_VAR", "hello")
v = os.getEnv("ALANG_SPEC_TEST_VAR")
assert(v == "hello")

# Empty value
os.setEnv("ALANG_SPEC_TEST_EMPTY", "")
assert(os.getEnv("ALANG_SPEC_TEST_EMPTY") == "")

# Override
os.setEnv("ALANG_SPEC_TEST_VAR", "world")
assert(os.getEnv("ALANG_SPEC_TEST_VAR") == "world")

# unsetEnv removes
os.unsetEnv("ALANG_SPEC_TEST_VAR")
# New SPEC: unset without default returns void (was "")
assert(type(os.getEnv("ALANG_SPEC_TEST_VAR")).name == "void")

# unsetEnv on missing returns true (POSIX semantics)
# New SPEC: unsetEnv returns void (success); failure would throw OSError
os.unsetEnv("ALANG_NONEXISTENT_VAR_XYZ_12345")

# PATH env var should exist
assert(os.getEnv("PATH").len > 0)

# New SPEC: type mismatches throw TypeError
try {
  assert(os.getEnv(42))
  assert(false)
} catch e : TypeError {
}
try {
  os.getEnv()
  assert(false)
} catch e : TypeError {
}
try {
  os.setEnv(42, "x")
  assert(false)
} catch e : TypeError {
}
try {
  os.unsetEnv(42)
  assert(false)
} catch e : TypeError {
}
