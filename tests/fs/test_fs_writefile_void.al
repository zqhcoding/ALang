# SPEC §12.3.6: fs.writeFile returns void (was bool), accepts str|bytes, throws on error
import fs

# Test 1: writeFile returns void
result = fs.writeFile("/tmp/test_writefile_void.txt", "hello")
assert(type(result).name == "void", "writeFile should return void, got: " + type(result).name)
fs.removeFile("/tmp/test_writefile_void.txt")

# Test 2: writeFile accepts bytes
fs.writeFile("/tmp/test_writefile_bytes.bin", b"\x00\xFF\x42")
raw = fs.readBytes("/tmp/test_writefile_bytes.bin")
assert(raw.len == 3)
assert(raw[0] == 0)
assert(raw[1] == 255)
assert(raw[2] == 66)
fs.removeFile("/tmp/test_writefile_bytes.bin")

# Test 3: writeFile with embedded NUL bytes (not truncated by strlen)
fs.writeFile("/tmp/test_writefile_nul.bin", "a\x00b")
raw = fs.readBytes("/tmp/test_writefile_nul.bin")
# SPEC says embedded NULs should be preserved (fix bug: was truncated by strlen)
assert(raw.len == 3, "embedded NUL should preserve 3 bytes, got: " + raw.len)
fs.removeFile("/tmp/test_writefile_nul.bin")

# Test 4: parent directory missing throws FileNotFoundError
try {
  fs.writeFile("/no/such/dir/file.txt", "x")
  assert(false, "should throw FileNotFoundError")
} catch e : FileNotFoundError {
  # expected
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# Test 5: type mismatch throws TypeError
try {
  fs.writeFile(42, "x")
  assert(false, "should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 6: overwrite existing file
fs.writeFile("/tmp/test_overwrite.txt", "first")
fs.writeFile("/tmp/test_overwrite.txt", "second")
assert(fs.readFile("/tmp/test_overwrite.txt") == "second")
fs.removeFile("/tmp/test_overwrite.txt")

# Test 7: appendFile adds content without overwriting
fs.writeFile("/tmp/test_append.txt", "line1\n")
fs.appendFile("/tmp/test_append.txt", "line2\n")
assert(fs.readFile("/tmp/test_append.txt") == "line1\nline2\n")
fs.removeFile("/tmp/test_append.txt")

# Test 8: writeBytes writes raw bytes
fs.writeBytes("/tmp/test_writebytes.bin", b"\x00\x01\x02\xFF")
raw = fs.readBytes("/tmp/test_writebytes.bin")
assert(raw.len == 4)
assert(raw[3] == 255)
fs.removeFile("/tmp/test_writebytes.bin")

print("test_fs_writefile_void: all tests passed")
