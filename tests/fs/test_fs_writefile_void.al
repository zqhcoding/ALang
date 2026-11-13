# SPEC sec.12.3.6: fs.writeFile returns void (was bool), accepts str|bytes, throws on error
import fs
import sys
import os

if sys.platform == "windows" {
  tmpBase = os.getEnv("TEMP")
  if tmpBase == "" { tmpBase = "C:\\Windows\\Temp" }
} else {
  tmpBase = "/tmp"
}

# Test 1: writeFile returns void
result = fs.writeFile(tmpBase + "/test_writefile_void.txt", "hello")
assert(type(result).name == "void", "writeFile should return void, got: " + type(result).name)
fs.removeFile(tmpBase + "/test_writefile_void.txt")

# Test 2: writeFile accepts bytes
fs.writeFile(tmpBase + "/test_writefile_bytes.bin", b"\x00\xFF\x42")
raw = fs.readBytes(tmpBase + "/test_writefile_bytes.bin")
assert(raw.len == 3)
assert(raw[0] == 0)
assert(raw[1] == 255)
assert(raw[2] == 66)
fs.removeFile(tmpBase + "/test_writefile_bytes.bin")

# Test 3: writeFile with embedded NUL bytes
# Both payload kinds write byte-for-byte: str stages through the slot's
# strLen tail field (length-aware native string staging), bytes literals
# carry their length natively. Dedicated forms: tests/fs/test_fs_write_str_nul.al.
fs.writeFile(tmpBase + "/test_writefile_nul.bin", "a\x00b")
raw = fs.readBytes(tmpBase + "/test_writefile_nul.bin")
assert(raw.len == 3, "embedded NUL in str should preserve 3 bytes, got: " + str(raw.len))
assert(raw[0] == 97)
assert(raw[1] == 0)
assert(raw[2] == 98)
fs.writeFile(tmpBase + "/test_writefile_nul.bin", b"a\x00b")
raw = fs.readBytes(tmpBase + "/test_writefile_nul.bin")
assert(raw.len == 3, "embedded NUL in bytes should preserve 3 bytes, got: " + str(raw.len))
assert(raw[0] == 97)
assert(raw[1] == 0)
assert(raw[2] == 98)
fs.removeFile(tmpBase + "/test_writefile_nul.bin")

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
fs.writeFile(tmpBase + "/test_overwrite.txt", "first")
fs.writeFile(tmpBase + "/test_overwrite.txt", "second")
assert(fs.readFile(tmpBase + "/test_overwrite.txt") == "second")
fs.removeFile(tmpBase + "/test_overwrite.txt")

# Test 7: appendFile adds content without overwriting
fs.writeFile(tmpBase + "/test_append.txt", "line1\n")
fs.appendFile(tmpBase + "/test_append.txt", "line2\n")
assert(fs.readFile(tmpBase + "/test_append.txt") == "line1\nline2\n")
fs.removeFile(tmpBase + "/test_append.txt")

# Test 8: writeBytes writes raw bytes
fs.writeBytes(tmpBase + "/test_writebytes.bin", b"\x00\x01\x02\xFF")
raw = fs.readBytes(tmpBase + "/test_writebytes.bin")
assert(raw.len == 4)
assert(raw[3] == 255)
fs.removeFile(tmpBase + "/test_writebytes.bin")

print("test_fs_writefile_void: all tests passed")
