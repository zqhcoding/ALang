# Test fs.mkDir, fs.removeDir, fs.isDir, fs.isFile - SPEC sec.12.3.6
# Updated to new SPEC semantics: void returns, typed exceptions on error.
import fs

DIR = "/tmp/alang_fs_mkdir_test"
SUBDIR = "/tmp/alang_fs_mkdir_test/sub"

# Cleanup if exists from prior run
if fs.exists(DIR) {
    fs.removeTree(DIR)
}

# mkDir happy path (returns void)
fs.mkDir(DIR)
assert(fs.isDir(DIR) == true)
assert(fs.isFile(DIR) == false)

# mkDir on existing dir throws FileExistsError (existOk defaults false)
try {
  fs.mkDir(DIR)
  assert(false, "mkDir existing should throw FileExistsError")
} catch e : FileExistsError {
} catch e {
  assert(false, "should throw FileExistsError, got: " + type(e).name)
}
# existOk=true succeeds on existing dir
fs.mkDir(DIR, existOk=true)

# mkDir cannot create nested dir if parent missing -> FileNotFoundError
NESTED = "/tmp/alang_fs_mkdir_no_parent_xyz/child"
try {
  fs.mkDir(NESTED)
  assert(false, "mkDir nested without parent should throw")
} catch e : FileNotFoundError {
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}
assert(fs.exists(NESTED) == false)

# But mkDir on sub-path of existing dir succeeds
fs.mkDir(SUBDIR)
assert(fs.isDir(SUBDIR) == true)
fs.removeDir(SUBDIR)

# isDir/isFile on file
F = "/tmp/alang_fs_mkdir_test/file.txt"
fs.writeFile(F, "x")
assert(fs.isFile(F) == true)
assert(fs.isDir(F) == false)
fs.removeFile(F)

# removeDir happy path (returns void)
fs.removeDir(DIR)
assert(fs.exists(DIR) == false)

# rmDir on non-existent throws FileNotFoundError
try {
  fs.removeDir(DIR)
  assert(false, "removeDir missing should throw")
} catch e : FileNotFoundError {
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# removeDir on non-empty dir throws OSError
fs.mkDir(DIR)
fs.writeFile(DIR + "/file.txt", "x")
try {
  fs.removeDir(DIR)
  assert(false, "removeDir non-empty should throw OSError")
} catch e : OSError {
} catch e {
  assert(false, "should throw OSError, got: " + type(e).name)
}
fs.removeFile(DIR + "/file.txt")
fs.removeDir(DIR)

# removeDir on file (not dir) throws NotADirectoryError
fs.writeFile("/tmp/alang_fs_rmdir_file.txt", "x")
try {
  fs.removeDir("/tmp/alang_fs_rmdir_file.txt")
  assert(false, "removeDir on file should throw NotADirectoryError")
} catch e : NotADirectoryError {
} catch e {
  assert(false, "should throw NotADirectoryError, got: " + type(e).name)
}
fs.removeFile("/tmp/alang_fs_rmdir_file.txt")

# Type mismatch throws TypeError
try {
  fs.mkDir(42)
  assert(false)
} catch e : TypeError {
} catch e {
  assert(false, "mkDir(42) should throw TypeError, got: " + type(e).name)
}
try {
  fs.removeDir(42)
  assert(false)
} catch e : TypeError {
} catch e {
  assert(false, "removeDir(42) should throw TypeError, got: " + type(e).name)
}
try {
  fs.isDir(42)
  assert(false)
} catch e : TypeError {
} catch e {
  assert(false, "isDir(42) should throw TypeError, got: " + type(e).name)
}
try {
  fs.isFile(void)
  assert(false)
} catch e : TypeError {
} catch e {
  assert(false, "isFile(void) should throw TypeError, got: " + type(e).name)
}

# isDir/isFile on missing path return false
assert(fs.isDir("/tmp/alang_fs_does_not_exist_xyz") == false)
assert(fs.isFile("/tmp/alang_fs_does_not_exist_xyz") == false)

print("test_fs_dirs: PASS")
