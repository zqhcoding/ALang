# Test os.getEnv/setEnv/unsetEnv - SPEC 12.3.8
import os

# setEnv + getEnv round-trip
ok = os.setEnv("ALANG_TEST_ENV_VAR", "hello")
assert(ok == true)
v = os.getEnv("ALANG_TEST_ENV_VAR")
assert(v == "hello")

# Empty value
ok2 = os.setEnv("ALANG_TEST_ENV_EMPTY", "")
assert(ok2 == true)
v2 = os.getEnv("ALANG_TEST_ENV_EMPTY")
assert(v2 == "")

# Override existing value
os.setEnv("ALANG_TEST_ENV_VAR", "world")
v3 = os.getEnv("ALANG_TEST_ENV_VAR")
assert(v3 == "world")

# unsetEnv removes value
ok3 = os.unsetEnv("ALANG_TEST_ENV_VAR")
assert(ok3 == true)
v4 = os.getEnv("ALANG_TEST_ENV_VAR")
assert(v4 == "")

# unsetEnv on missing var returns true (POSIX semantics)
ok4 = os.unsetEnv("ALANG_NONEXISTENT_VAR_XYZ_12345")
assert(ok4 == true)

# PATH env var should exist
path = os.getEnv("PATH")
assert(path.len > 0)

# Type mismatch: getEnv with non-string returns empty string
r1 = os.getEnv(42)
assert(r1 == "")
r2 = os.getEnv(void)
assert(r2 == "")
r3 = os.getEnv(true)
assert(r3 == "")

# getEnv with no args returns empty string
r4 = os.getEnv()
assert(r4 == "")

# setEnv type mismatch returns false
r5 = os.setEnv(42, "x")
assert(r5 == false)
r6 = os.setEnv("x", 42)
assert(r6 == false)
r7 = os.setEnv("x")
assert(r7 == false)
r8 = os.setEnv()
assert(r8 == false)

# unsetEnv type mismatch returns false
r9 = os.unsetEnv(42)
assert(r9 == false)
r10 = os.unsetEnv(void)
assert(r10 == false)
r11 = os.unsetEnv()
assert(r11 == false)

print("test_os_env: PASS")
