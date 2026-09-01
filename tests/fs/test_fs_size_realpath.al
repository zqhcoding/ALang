# Test fs.size and fs.realpath - SPEC sec.12.3.6
# Updated to new SPEC semantics: errors throw typed exceptions; realpath no ~ expansion.
import fs
import sys
import os

if sys.platform == "windows" {
  tmpBase = os.getEnv("TEMP")
  if tmpBase == "" { tmpBase = "C:\\Windows\\Temp" }
} else {
  tmpBase = "/tmp"
}
TMP = tmpBase + "/alang_fs_size_test.txt"

# fs.size on small file
fs.writeFile(TMP, "hello")
assert(fs.size(TMP) == 5)

# fs.size on UTF-8 file (byte count, not char count)
fs.writeFile(TMP, "你好")  # 6 bytes in UTF-8
assert(fs.size(TMP) == 6)

# fs.size on empty file
fs.writeFile(TMP, "")
assert(fs.size(TMP) == 0)

# fs.size on missing path throws FileNotFoundError (new SPEC)
try {
  fs.size("/tmp/alang_fs_does_not_exist_xyz_12345.txt")
  assert(false, "size missing should throw")
} catch e : FileNotFoundError {
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# fs.size on directory returns -1 (impl-defined per SPEC)
assert(fs.size("/tmp") == -1)

# Type mismatch throws TypeError
try {
  fs.size(42)
  assert(false)
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# ---- fs.realpath ----

# realpath on existing file returns absolute path
fs.writeFile(TMP, "x")
rp = fs.realpath(TMP)
assert(type(rp).name == "str")
assert(rp.endsWith("alang_fs_size_test.txt"))

# realpath returns absolute path. On Windows, absolute starts with drive letter.
rp2 = fs.realpath("~")
assert(type(rp2).name == "str")
if sys.platform == "windows" {
  assert(rp2.len >= 2 && rp2[1] == ":", "realpath returns absolute path")
} else {
  assert(rp2.startsWith("/"), "realpath returns absolute path")
}

# realpath on relative path returns absolute path
cwd = fs.realpath(".")
assert(cwd.len > 0)
if sys.platform == "windows" {
  assert(cwd.len >= 2 && cwd[1] == ":")
} else {
  assert(cwd[0] == "/")
}

# realpath on non-string arg throws TypeError
try {
    fs.realpath(42)
    assert(false, "realpath should throw TypeError on non-string arg")
} catch e : TypeError {
} catch e {
    assert(false, "should throw TypeError, got: " + type(e).name)
}

# realpath on missing path still returns resolved absolute path (no exception)
resolved_missing = fs.realpath(tmpBase + "/alang_fs_does_not_exist_xyz_12345")
assert(type(resolved_missing).name == "str")
assert(resolved_missing.len > 0)

fs.removeFile(TMP)
print("test_fs_size_realpath: PASS")
