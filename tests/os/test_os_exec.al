# Test os.system, os.popen, os.popenBytes
import os
import sys

# Choose portable commands based on platform
trueCmd = void
falseCmd = void
echoHello = void
multiCmd = void
echoUnicode = void
printf377 = void
nullDev = void

if sys.platform == "windows" {
  trueCmd = "cmd /c exit 0"
  falseCmd = "cmd /c exit 1"
  echoHello = "cmd /c echo hello"
  multiCmd = "cmd /c echo a&echo b&echo c"
  echoUnicode = "cmd /c echo 你好"
  printf377 = "cmd /c echo  &"
  nullDev = "nul"
} else {
  trueCmd = "true"
  falseCmd = "false"
  echoHello = "echo hello"
  multiCmd = "printf 'a\nb\nc\n'"
  echoUnicode = "echo 你好"
  printf377 = "printf '\\377'"
  nullDev = "/dev/null"
}

# system() returns int exit code
code = os.system(trueCmd)
assert(type(code).name == "int")
assert(code == 0)

code2 = os.system(falseCmd)
assert(code2 != 0)

# system with non-existent command returns non-zero
code3 = os.system(%"alang_nonexistent_cmd_xyz 2>{nullDev}")
assert(code3 != 0)

# system type mismatch throws TypeError
try {
  r1 = os.system(42)
  assert(false)
} catch e : TypeError {
}
try {
  r3 = os.system()
  assert(false)
} catch e : TypeError {
}

# popen() returns string output
out = os.popen(echoHello, "r")
assert(type(out).name == "str")
assert(out.contains("hello"))

# popen with no output (e.g., 'true' produces no output)
out2 = os.popen(trueCmd, "r")
assert(out2 == "")

# popen with multi-line output
out3 = os.popen(multiCmd, "r")
assert(out3.contains("a"))
assert(out3.contains("b"))
assert(out3.contains("c"))

# popen with UTF-8 output (ConsoleModeGuard sets UTF-8 code page on Windows)
out4 = os.popen(echoUnicode, "r")
assert(type(out4).name == "str")
assert(out4.len > 0)
assert(out4.contains("你好"))

# popen type mismatch returns empty string
try {
  r4 = os.popen(42, "r")
  assert(false)
} catch e : TypeError {
}
try {
  r5 = os.popen("echo", 42)
  assert(false, "non-string mode should throw TypeError")
} catch e : TypeError {
}

# popenBytes returns bytes
b = os.popenBytes(echoHello, "r")
assert(type(b).name == "bytes")
assert(b.len > 0)

# popenBytes can return non-UTF-8 bytes (no decode, no throw)
# Skip binary test on Windows (cmd doesn't have printf)
if sys.platform != "windows" {
  b2 = os.popenBytes(printf377, "r")
  assert(b2.len == 1)
  assert(b2[0] == 255)
}

# popenBytes with invalid UTF-8 should NOT throw (returns raw bytes)
# Already tested above with 0xFF

# popenBytes type mismatch throws TypeError
try {
  r8 = os.popenBytes(42, "r")
  assert(false)
} catch e : TypeError {
}
try {
  r9 = os.popenBytes("echo", 42)
  assert(false)
} catch e : TypeError {
}
# popenBytes with omitted mode defaults to "r" (new mode optional)
r10 = os.popenBytes("echo")
assert(type(r10).name == "bytes")
try {
  r11 = os.popenBytes()
  assert(false)
} catch e : TypeError {
}

# popen with binary output that is NOT valid UTF-8 must throw
if sys.platform != "windows" {
  try {
      os.popen(printf377, "r")
      assert(false, "popen should throw on invalid UTF-8 output")
  } catch e {
      msg = str(e)
      assert(msg.contains("UTF-8") || msg.contains("invalid"))
  }
}

print("test_os_exec: PASS")
