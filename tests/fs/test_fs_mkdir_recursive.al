# SPEC sec.12.3.6: fs.mkDir with recursive and existOk params; fs.removeDir only empty dirs
import fs

# Test 1: mkDir with recursive=true creates intermediate dirs
if fs.exists("/tmp/test_mkdir_recursive") { fs.removeTree("/tmp/test_mkdir_recursive") }
fs.mkDir("/tmp/test_mkdir_recursive/a/b/c", recursive=true)
assert(fs.exists("/tmp/test_mkdir_recursive/a/b/c") == true)
fs.removeTree("/tmp/test_mkdir_recursive")

# Test 2: mkDir without recursive fails when parent missing
try {
  fs.mkDir("/tmp/test_mkdir_noparent/sub")
  assert(false, "should throw FileNotFoundError for missing parent")
} catch e : FileNotFoundError {
  # expected
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# Test 3: mkDir with existOk=false (default) throws FileExistsError
fs.mkDir("/tmp/test_mkdir_exist", existOk=true)
try {
  fs.mkDir("/tmp/test_mkdir_exist", existOk=false)
  assert(false, "should throw FileExistsError")
} catch e : FileExistsError {
  # expected
} catch e {
  assert(false, "should throw FileExistsError, got: " + type(e).name)
}
fs.removeDir("/tmp/test_mkdir_exist")

# Test 4: mkDir with existOk=true succeeds on existing
fs.mkDir("/tmp/test_mkdir_existok", existOk=true)
fs.mkDir("/tmp/test_mkdir_existok", existOk=true)  # no throw
fs.removeDir("/tmp/test_mkdir_existok")

# Test 5: removeDir on empty dir succeeds
fs.mkDir("/tmp/test_removedir_empty")
fs.removeDir("/tmp/test_removedir_empty")
assert(fs.exists("/tmp/test_removedir_empty") == false)

# Test 6: removeDir on non-empty dir throws OSError
fs.mkDir("/tmp/test_removedir_nonempty", existOk=true)
fs.writeFile("/tmp/test_removedir_nonempty/file.txt", "x")
try {
  fs.removeDir("/tmp/test_removedir_nonempty")
  assert(false, "should throw OSError for non-empty dir")
} catch e : OSError {
  # expected - ENOTEMPTY
} catch e {
  assert(false, "should throw OSError, got: " + type(e).name)
}
fs.removeTree("/tmp/test_removedir_nonempty")

# Test 7: removeDir on file throws NotADirectoryError
fs.writeFile("/tmp/test_removedir_file.txt", "x")
try {
  fs.removeDir("/tmp/test_removedir_file.txt")
  assert(false, "should throw NotADirectoryError")
} catch e : NotADirectoryError {
  # expected
} catch e {
  assert(false, "should throw NotADirectoryError, got: " + type(e).name)
}
fs.removeFile("/tmp/test_removedir_file.txt")

# Test 8: removeDir on non-existent throws FileNotFoundError
try {
  fs.removeDir("/nonexistent_dir_xyz123")
  assert(false, "should throw FileNotFoundError")
} catch e : FileNotFoundError {
  # expected
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

print("test_fs_mkdir_recursive: all tests passed")
