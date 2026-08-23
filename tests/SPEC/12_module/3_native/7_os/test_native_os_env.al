#!al
# SPEC §12.3.8 os module env validation
import os

# setEnv + getEnv round-trip
ok = os.setEnv("ALANG_SPEC_TEST_VAR", "hello")
assert(ok == true)
v = os.getEnv("ALANG_SPEC_TEST_VAR")
assert(v == "hello")

# Empty value
os.setEnv("ALANG_SPEC_TEST_EMPTY", "")
assert(os.getEnv("ALANG_SPEC_TEST_EMPTY") == "")

# Override
os.setEnv("ALANG_SPEC_TEST_VAR", "world")
assert(os.getEnv("ALANG_SPEC_TEST_VAR") == "world")

# unsetEnv removes
ok3 = os.unsetEnv("ALANG_SPEC_TEST_VAR")
assert(ok3 == true)
assert(os.getEnv("ALANG_SPEC_TEST_VAR") == "")

# unsetEnv on missing returns true (POSIX semantics)
assert(os.unsetEnv("ALANG_NONEXISTENT_VAR_XYZ_12345") == true)

# PATH env var should exist
assert(os.getEnv("PATH").len > 0)

# Type mismatch: getEnv with non-string returns empty string
assert(os.getEnv(42) == "")
assert(os.getEnv(void) == "")

# getEnv with no args returns empty string
assert(os.getEnv() == "")

# setEnv type mismatch returns false
assert(os.setEnv(42, "x") == false)
assert(os.setEnv("x", 42) == false)
assert(os.setEnv("x") == false)
assert(os.setEnv() == false)

# unsetEnv type mismatch returns false
assert(os.unsetEnv(42) == false)
assert(os.unsetEnv() == false)
