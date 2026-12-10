# os.system returns decoded exit code; os.getEnv with default; os.setEnv returns void
import os
import sys

trueCmd = void
falseCmd = void
echoHello = void

if sys.platform == "windows" {
  trueCmd = "cmd /c exit 0"
  falseCmd = "cmd /c exit 1"
  echoHello = "cmd /c echo hello"
} else {
  trueCmd = "true"
  falseCmd = "false"
  echoHello = "echo hello"
}

# Test 1: os.system returns real exit code (was raw wait status like 256)
code = os.system(trueCmd)
assert(code == 0, "true should return 0, got: " + str(code))

# Test 2: false returns exit code 1 (was 256 in old impl)
code = os.system(falseCmd)
assert(code == 1, "false should return 1, got: " + str(code))

# Test 3: non-existent command — POSIX shell returns 127, Windows cmd.exe returns 1
code = os.system("nonexistent_cmd_xyz_123")
if sys.platform == "windows" {
  assert(code == 1, "nonexistent should return 1 on Windows, got: " + str(code))
} else {
  assert(code == 127, "nonexistent should return 127 on POSIX, got: " + str(code))
}

# Test 4: getEnv with default returns default for unset var
result = os.getEnv("NONEXISTENT_VAR_XYZ_12345", "fallback")
assert(result == "fallback", "getEnv should return default for unset, got: " + str(result))

# Test 5: getEnv without default returns void for unset var
result = os.getEnv("NONEXISTENT_VAR_XYZ_12345")
assert(type(result).name == "void", "getEnv should return void for unset without default")

# Test 6: getEnv returns value for set var
os.setEnv("AL_TEST_ENV", "hello")
assert(os.getEnv("AL_TEST_ENV") == "hello")
os.unsetEnv("AL_TEST_ENV")

# Test 7: setEnv returns void (was bool)
result = os.setEnv("AL_TEST_VOID", "x")
assert(type(result).name == "void", "setEnv should return void, got: " + type(result).name)
os.unsetEnv("AL_TEST_VOID")

# Test 8: unsetEnv returns void (was bool)
result = os.unsetEnv("AL_TEST_UNSET")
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
output = os.popen(echoHello, "r")
assert(output.contains("hello"), "popen should contain 'hello', got: " + str(output))

# Test 11: popen with invalid mode throws ValueError
try {
  os.popen(echoHello, "q")
  assert(false, "popen with bad mode should throw ValueError")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + type(e).name)
}

# Test 12: popenBytes returns bytes (skip binary test on Windows — no printf)
if sys.platform != "windows" {
  raw = os.popenBytes("printf '\\377'", "r")
  assert(type(raw).name == "bytes")
  assert(raw.len == 1)
  assert(raw[0] == 255)
}

print("test_os_system_getenv: all tests passed")
