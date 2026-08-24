# SPEC §12.3.6: fs.listDir throws on error (was returning []), fs.scandir new
import fs

# Test 1: listDir on non-existent throws FileNotFoundError
try {
  fs.listDir("/nonexistent_dir_xyz123")
  assert(false, "should throw FileNotFoundError")
} catch e : FileNotFoundError {
  # expected
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# Test 2: listDir on file throws NotADirectoryError
fs.writeFile("/tmp/test_listdir_file.txt", "x")
try {
  fs.listDir("/tmp/test_listdir_file.txt")
  assert(false, "should throw NotADirectoryError")
} catch e : NotADirectoryError {
  # expected
} catch e {
  assert(false, "should throw NotADirectoryError, got: " + type(e).name)
}
fs.removeFile("/tmp/test_listdir_file.txt")

# Test 3: listDir returns list[str] with entries (excluding . and ..)
fs.mkDir("/tmp/test_listdir_real", existOk=true)
fs.writeFile("/tmp/test_listdir_real/a.txt", "1")
fs.writeFile("/tmp/test_listdir_real/b.txt", "2")
entries = fs.listDir("/tmp/test_listdir_real")
assert(entries.len == 2, "should have 2 entries, got: " + entries.len)
assert(entries.contains("a.txt"))
assert(entries.contains("b.txt"))
assert(entries.contains(".") == false)  # excludes .
assert(entries.contains("..") == false)  # excludes ..
fs.removeTree("/tmp/test_listdir_real")

# Test 4: listDir on type mismatch throws TypeError
try {
  fs.listDir(42)
  assert(false, "should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 5: scandir returns list[dict] with type info
fs.mkDir("/tmp/test_scandir", existOk=true)
fs.writeFile("/tmp/test_scandir/file.txt", "hello")
fs.mkDir("/tmp/test_scandir/subdir", existOk=true)
entries = fs.scandir("/tmp/test_scandir")
assert(entries.len == 2, "should have 2 entries")
foundFile = false
foundDir = false
for entry : entries {
  if entry["name"] == "file.txt" {
    assert(entry["isFile"] == true)
    assert(entry["isDir"] == false)
    assert(entry["size"] == 5)  # "hello" = 5 bytes
    foundFile = true
  }
  if entry["name"] == "subdir" {
    assert(entry["isDir"] == true)
    assert(entry["isFile"] == false)
    foundDir = true
  }
}
assert(foundFile, "file.txt not found in scandir")
assert(foundDir, "subdir not found in scandir")
fs.removeTree("/tmp/test_scandir")

# Test 6: scandir on non-existent throws FileNotFoundError
try {
  fs.scandir("/nonexistent_dir_xyz123")
  assert(false, "should throw FileNotFoundError")
} catch e : FileNotFoundError {
  # expected
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

print("test_fs_listdir_scandir: all tests passed")
