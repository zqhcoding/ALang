# SPEC sec.12.3.6: fs.readFile throws typed exceptions on failure (was returning "")
# This test is RED until impl is fixed to throw exceptions
import fs

# Test 1: non-existent file throws FileNotFoundError
try {
  fs.readFile("/nonexistent_file_xyz123.al")
  assert(false, "should throw FileNotFoundError")
} catch e : FileNotFoundError {
  assert(e.path == "/nonexistent_file_xyz123.al")
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# Test 2: directory throws IsADirectoryError
fs.mkDir("/tmp/test_readfile_dir", existOk=true)
try {
  fs.readFile("/tmp/test_readfile_dir")
  assert(false, "should throw IsADirectoryError")
} catch e : IsADirectoryError {
  # expected
} catch e {
  assert(false, "should throw IsADirectoryError, got: " + type(e).name)
}

# Test 3: type mismatch throws TypeError
try {
  fs.readFile(42)
  assert(false, "should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 4: invalid UTF-8 throws ValueError with position
fs.writeBytes("/tmp/test_bad_utf8.bin", b"\xFF\xFE")
try {
  fs.readFile("/tmp/test_bad_utf8.bin")
  assert(false, "should throw ValueError for invalid UTF-8")
} catch e : ValueError {
  # position field should indicate the byte offset
  assert(e.position >= 0)
} catch e {
  assert(false, "should throw ValueError, got: " + type(e).name)
}
fs.removeFile("/tmp/test_bad_utf8.bin")

# Test 5: empty file returns empty string (not exception)
fs.writeFile("/tmp/test_empty.txt", "")
content = fs.readFile("/tmp/test_empty.txt")
assert(content == "")
fs.removeFile("/tmp/test_empty.txt")

# Test 6: multi-byte UTF-8 decoded correctly (codepoint count)
fs.writeFile("/tmp/test_utf8.txt", "你好世界")
content = fs.readFile("/tmp/test_utf8.txt")
assert(content.len == 4)  # 4 codepoints, not 12 bytes
fs.removeFile("/tmp/test_utf8.txt")

print("test_fs_readfile_throws: all tests passed")
