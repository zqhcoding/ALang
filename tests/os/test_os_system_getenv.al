# SPEC §12.3.9: os.system returns decoded exit code; os.getEnv with default; os.setEnv returns void
import os

# Test 1: os.system returns real exit code (was raw wait status like 256)
code = os.system("true")
assert(code == 0, "true should return 0, got: " + code)

# Test 2: false returns exit code 1 (was 256 in old impl)
code = os.system("false")
assert(code == 1, "false should return 1, got: " + code)

# Test 3: non-existent command returns 127
code = os.system("nonexistent_cmd_xyz_123")
assert(code == 127, "nonexistent should return 127, got: " + code)

# Test 4: getEnv with default returns default for unset var
result = os.getEnv("NONEXISTENT_VAR_XYZ_12345", "fallback")
assert(result == "fallback", "getEnv should return default for unset, got: " + result)

# Test 5: getEnv without default returns void for unset var
result = os.getEnv("NONEXISTENT_VAR_XYZ_12345")
assert(type(result).name == "void", "getEnv should return void for unset without default")

# Test 6: getEnv returns value for set var
os.setEnv("ALANG_TEST_ENV", "hello")
assert(os.getEnv("ALANG_TEST_ENV") == "hello")
os.unsetEnv("ALANG_TEST_ENV")

# Test 7: setEnv returns void (was bool)
result = os.setEnv("ALANG_TEST_VOID", "x")
assert(type(result).name == "void", "setEnv should return void, got: " + type(result).name)
os.unsetEnv("ALANG_TEST_VOID")

# Test 8: unsetEnv returns void (was bool)
result = os.unsetEnv("ALANG_TEST_UNSET")
assert(type(result).name == "void", "unsetEnv should return void, got: " + type(result).name)

# Test 9: getEnv type mismatch throws TypeError
try {
  os.getEnv(42)
  assert(false, "getEnv(42) should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 10: popen returns output
output = os.popen("echo hello", "r")
assert(output == "hello\n", "popen should return 'hello\\n', got: " + output)

# Test 11: popen with invalid mode throws ValueError
try {
  os.popen("echo hi", "q")
  assert(false, "popen with bad mode should throw ValueError")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + type(e).name)
}

# Test 12: popenBytes returns bytes
raw = os.popenBytes("printf '\\377'", "r")
assert(type(raw).name == "bytes")
assert(raw.len == 1)
assert(raw[0] == 255)

print("test_os_system_getenv: all tests passed")
