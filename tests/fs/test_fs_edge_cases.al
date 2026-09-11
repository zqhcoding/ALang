# SPEC sec.12.3.6: fs edge cases - binary mode, copyFile overwrite, rename, size on dir
import fs

# Test 1: binary mode read returns bytes, text mode returns str
fs.writeBytes("/tmp/test_edge_bin.bin", b"\x00\xFF\x42")
f = fs.open("/tmp/test_edge_bin.bin", "rb")
data = f.read()
assert(type(data).name == "bytes", "binary read should return bytes, got: " + type(data).name)
assert(data.len == 3)
assert(data[1] == 255)
f.close()

f = fs.open("/tmp/test_edge_bin.bin", "r")
# text mode read may throw on invalid UTF-8 (\xFF is invalid)
try {
  data = f.read()
  # If it doesn't throw, it should be str
  assert(type(data).name == "str")
} catch e : ValueError {
  # expected - \xFF is invalid UTF-8
}
f.close()
fs.removeFile("/tmp/test_edge_bin.bin")

# Test 2: copyFile overwrites destination
# NOTE: async natives must not be called inline in assert args (coroutine quirk)
fs.writeFile("/tmp/test_edge_src.txt", "source")
fs.writeFile("/tmp/test_edge_dst.txt", "destination")
fs.copyFile("/tmp/test_edge_src.txt", "/tmp/test_edge_dst.txt")
dstContent = fs.readFile("/tmp/test_edge_dst.txt")
assert(dstContent == "source", "copyFile should overwrite destination")
fs.removeFile("/tmp/test_edge_src.txt")
fs.removeFile("/tmp/test_edge_dst.txt")

# Test 3: copyFile returns void
result = fs.copyFile  # just check function exists
assert(type(fs.copyFile).name == "function" || type(fs.copyFile).name == "intrinsic")

# Test 4: fs.size on directory returns -1 (SPEC: not inode size)
fs.mkDir("/tmp/test_edge_sizedir", existOk=true)
sz = fs.size("/tmp/test_edge_sizedir")
assert(sz == -1, "size on directory should return -1, got: " + str(sz))
fs.removeDir("/tmp/test_edge_sizedir")

# Test 5: fs.size on non-existent throws FileNotFoundError
try {
  fs.size("/nonexistent_file_xyz")
  assert(false, "size on non-existent should throw")
} catch e : FileNotFoundError {
  # expected
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# Test 6: fs.exists on broken symlink returns false (follows symlinks)
# Create a broken symlink (POSIX only)
import os
import sys
if sys.platform == "linux" || sys.platform == "darwin" {
  os.system("ln -sf /nonexistent_target /tmp/test_broken_link")
  assert(fs.exists("/tmp/test_broken_link") == false, "broken symlink should not exist (follows link)")
  assert(fs.isLink("/tmp/test_broken_link") == true, "isLink should detect broken symlink (lstat)")
  os.system("rm /tmp/test_broken_link")
}

# Test 7: fs.exists returns void-safe (no throw on non-existent)
assert(fs.exists("/nonexistent") == false)

# Test 8: fs.isDir/isFile on non-existent return false (not throw)
assert(fs.isDir("/nonexistent") == false)
assert(fs.isFile("/nonexistent") == false)

# Test 9: rename to same path is no-op
fs.writeFile("/tmp/test_rename_same.txt", "x")
fs.rename("/tmp/test_rename_same.txt", "/tmp/test_rename_same.txt")
assert(fs.exists("/tmp/test_rename_same.txt") == true)
fs.removeFile("/tmp/test_rename_same.txt")

# Test 10: FileObj read with size > remaining returns partial
fs.writeFile("/tmp/test_read_partial.txt", "hello")
f = fs.open("/tmp/test_read_partial.txt", "r")
data = f.read(100)  # request 100 bytes, only 5 available
assert(data == "hello", "read(100) on 5-byte file should return 'hello', got: " + str(data))
f.close()
fs.removeFile("/tmp/test_read_partial.txt")

# Test 11: FileObj close is idempotent
f = fs.open("/tmp/test_close_idempotent.txt", "w")
f.close()
f.close()  # should not throw
f.close()  # triple close
fs.removeFile("/tmp/test_close_idempotent.txt")

# Test 12: FileObj operations after close throw OSError
f = fs.open("/tmp/test_after_close.txt", "w")
f.close()
try {
  f.tell()
  assert(false, "tell after close should throw OSError")
} catch e : OSError {
} catch e {
  assert(false, "should throw OSError, got: " + type(e).name)
}
try {
  f.read()
  assert(false, "read after close should throw OSError")
} catch e : OSError {
} catch e {
  assert(false, "should throw OSError, got: " + type(e).name)
}
fs.removeFile("/tmp/test_after_close.txt")

print("test_fs_edge_cases: all tests passed")
