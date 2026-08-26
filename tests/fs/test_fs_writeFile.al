# Test fs.writeFile - SPEC 12.3.6
# Updated to new SPEC semantics: void return, typed exceptions on error.
import fs

TMP = "/tmp/alang_fs_writefile_test.txt"

# Happy path: new file (returns void)
fs.writeFile(TMP, "hello")
content = fs.readFile(TMP)
assert(content == "hello")

# Overwrite existing file
fs.writeFile(TMP, "world")
content = fs.readFile(TMP)
assert(content == "world")

# UTF-8 content
fs.writeFile(TMP, "你好")
content = fs.readFile(TMP)
assert(content == "你好")

# Empty content
fs.writeFile(TMP, "")
content = fs.readFile(TMP)
assert(content == "")
assert(fs.size(TMP) == 0)

# Multi-line content
fs.writeFile(TMP, "a\nb\nc")
content = fs.readFile(TMP)
assert(content == "a\nb\nc")

# Type mismatch: non-string path throws TypeError
try {
  fs.writeFile(42, "x")
  assert(false)
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}
# Non-string content throws TypeError
try {
  fs.writeFile(TMP, 42)
  assert(false)
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Invalid path (parent dir does not exist) throws FileNotFoundError
try {
  fs.writeFile("/tmp/alang_nonexistent_dir_xyz/test.txt", "x")
  assert(false, "writeFile missing parent should throw")
} catch e : FileNotFoundError {
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# writeFile accepts bytes
fs.writeFile(TMP, b"\x01\x02\xFF")
raw = fs.readBytes(TMP)
assert(raw.len == 3)
assert(raw[2] == 255)

fs.removeFile(TMP)
print("test_fs_writeFile: PASS")
