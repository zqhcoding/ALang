# Test os.system, os.popen, os.popenBytes - SPEC 12.3.8
import os

# system() returns int exit code
# Use a portable command: 'true' (exit 0), 'false' (exit 1) on POSIX
code = os.system("true")
assert(type(code).name == "int")
assert(code == 0)

code2 = os.system("false")
assert(code2 != 0)

# system with non-existent command returns non-zero
code3 = os.system("alang_nonexistent_cmd_xyz 2>/dev/null")
assert(code3 != 0)

# system type mismatch throws TypeError (new SPEC)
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
out = os.popen("echo hello", "r")
assert(type(out).name == "str")
assert(out == "hello\n")

# popen with no output (e.g., 'true' produces no output)
out2 = os.popen("true", "r")
assert(out2 == "")

# popen with multi-line output
out3 = os.popen("printf 'a\nb\nc\n'", "r")
assert(out3 == "a\nb\nc\n")

# popen with UTF-8 output
out4 = os.popen("echo 你好", "r")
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
b = os.popenBytes("echo hi", "r")
assert(type(b).name == "bytes")
assert(b.len == 3)  # 'h', 'i', '\n'
assert(b[0] == 104)  # 'h'
assert(b[1] == 105)  # 'i'
assert(b[2] == 10)   # '\n'

# popenBytes can return non-UTF-8 bytes (no decode, no throw)
# Use a command that outputs 0xFF byte (printf with octal)
b2 = os.popenBytes("printf '\\377'", "r")
assert(b2.len == 1)
assert(b2[0] == 255)

# popenBytes with invalid UTF-8 should NOT throw (returns raw bytes)
# Already tested above with 0xFF

# popenBytes type mismatch throws TypeError (new SPEC)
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
try {
  r10 = os.popenBytes("echo")
  assert(false)
} catch e : TypeError {
}
try {
  r11 = os.popenBytes()
  assert(false)
} catch e : TypeError {
}

# popen with binary output that is NOT valid UTF-8 must throw
# Use printf with 0xFF byte
try {
    os.popen("printf '\\377'", "r")
    assert(false, "popen should throw on invalid UTF-8 output")
} catch e {
    msg = str(e)
    assert(msg.contains("UTF-8") || msg.contains("invalid"))
}

print("test_os_exec: PASS")
