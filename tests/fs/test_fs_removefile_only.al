# SPEC sec.12.3.6: fs.removeFile only removes files, throws IsADirectoryError on dirs
# (renamed from fs.remove; behavior change: was removing empty dirs via POSIX remove())
import fs

# Test 1: removeFile on file succeeds, returns void
fs.writeFile("/tmp/test_removefile.txt", "x")
result = fs.removeFile("/tmp/test_removefile.txt")
assert(type(result).name == "void", "removeFile should return void")
assert(fs.exists("/tmp/test_removefile.txt") == false)

# Test 2: removeFile on directory throws IsADirectoryError
fs.mkDir("/tmp/test_removefile_dir", existOk=true)
try {
  fs.removeFile("/tmp/test_removefile_dir")
  assert(false, "should throw IsADirectoryError for directory")
} catch e : IsADirectoryError {
  # expected - SPEC says removeFile only removes files
} catch e {
  assert(false, "should throw IsADirectoryError, got: " + type(e).name)
}
# cleanup with removeTree
fs.removeTree("/tmp/test_removefile_dir")

# Test 3: removeFile on non-existent throws FileNotFoundError
try {
  fs.removeFile("/nonexistent_file_xyz123")
  assert(false, "should throw FileNotFoundError")
} catch e : FileNotFoundError {
  # expected
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# Test 4: removeFile on type mismatch throws TypeError
try {
  fs.removeFile(42)
  assert(false, "should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 5: removeTree recursive deletion
fs.mkDir("/tmp/test_removetree/a/b/c", recursive=true)
fs.writeFile("/tmp/test_removetree/file.txt", "x")
fs.writeFile("/tmp/test_removetree/a/b/c/deep.txt", "deep")
fs.removeTree("/tmp/test_removetree")
assert(fs.exists("/tmp/test_removetree") == false)

# Test 6: removeTree on non-existent throws FileNotFoundError
try {
  fs.removeTree("/nonexistent_dir_xyz123")
  assert(false, "should throw FileNotFoundError")
} catch e : FileNotFoundError {
  # expected
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

print("test_fs_removefile_only: all tests passed")
