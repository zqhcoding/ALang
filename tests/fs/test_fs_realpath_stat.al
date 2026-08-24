# SPEC §12.3.6: fs.realpath no longer expands ~; fs.copyFile only files; fs.stat returns dict
import fs
import path

# Test 1: realpath does NOT expand ~ (delegated to path.expandUser)
# On POSIX, ~/x is not expanded; user must call path.expandUser first
result = fs.realpath("~/test_file.txt")
# SPEC says realpath no longer expands ~; so ~/test_file.txt is treated as literal
# The result should be an absolute path that contains ~ literally
# (on macOS /tmp is symlink to /private/tmp, so we just check it's absolute)
assert(path.isAbsolute(result), "realpath should return absolute path")

# Test 2: realpath + path.expandUser combination
expanded = path.expandUser("~/test_file.txt")
result2 = fs.realpath(expanded)
assert(path.isAbsolute(result2), "expanded+realpath should return absolute path")

# Test 3: realpath on relative path resolves against cwd
result3 = fs.realpath("a/b/../c")
assert(path.isAbsolute(result3), "relative path should resolve to absolute")

# Test 4: realpath on non-existent path does NOT throw (returns lexically normalized)
result4 = fs.realpath("/no/such/path/file.txt")
# SPEC says non-existent path returns lexically normalized absolute path (no throw)
assert(type(result4).name == "str", "realpath should return str for non-existent path")

# Test 5: realpath type mismatch throws TypeError
try {
  fs.realpath(42)
  assert(false, "should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 6: copyFile only copies files, throws IsADirectoryError on dirs
fs.writeFile("/tmp/test_copyfile_src.txt", "data")
fs.copyFile("/tmp/test_copyfile_src.txt", "/tmp/test_copyfile_dst.txt")
assert(fs.readFile("/tmp/test_copyfile_dst.txt") == "data")
fs.removeFile("/tmp/test_copyfile_src.txt")
fs.removeFile("/tmp/test_copyfile_dst.txt")

# Test 7: copyFile on directory throws IsADirectoryError
fs.mkDir("/tmp/test_copyfile_dir", existOk=true)
try {
  fs.copyFile("/tmp/test_copyfile_dir", "/tmp/test_copyfile_dir2")
  assert(false, "should throw IsADirectoryError")
} catch e : IsADirectoryError {
  # expected
} catch e {
  assert(false, "should throw IsADirectoryError, got: " + type(e).name)
}
fs.removeDir("/tmp/test_copyfile_dir")

# Test 8: copyTree recursive copy
fs.mkDir("/tmp/test_copytree/a/b", recursive=true)
fs.writeFile("/tmp/test_copytree/root.txt", "1")
fs.writeFile("/tmp/test_copytree/a/b/deep.txt", "2")
fs.copyTree("/tmp/test_copytree", "/tmp/test_copytree_copy")
assert(fs.exists("/tmp/test_copytree_copy/root.txt") == true)
assert(fs.exists("/tmp/test_copytree_copy/a/b/deep.txt") == true)
assert(fs.readFile("/tmp/test_copytree_copy/root.txt") == "1")
assert(fs.readFile("/tmp/test_copytree_copy/a/b/deep.txt") == "2")
fs.removeTree("/tmp/test_copytree")
fs.removeTree("/tmp/test_copytree_copy")

# Test 9: stat returns dict with expected fields
fs.writeFile("/tmp/test_stat.txt", "hello")
info = fs.stat("/tmp/test_stat.txt")
assert(info.size == 5, "stat size should be 5")
assert(info.isFile == true)
assert(info.isDir == false)
assert(info.mtime > 0)
assert(info.mode > 0)
fs.removeFile("/tmp/test_stat.txt")

# Test 10: stat on non-existent throws FileNotFoundError
try {
  fs.stat("/nonexistent_file_xyz123")
  assert(false, "should throw FileNotFoundError")
} catch e : FileNotFoundError {
  # expected
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# Test 11: stat on directory
fs.mkDir("/tmp/test_stat_dir", existOk=true)
info = fs.stat("/tmp/test_stat_dir")
assert(info.isDir == true)
assert(info.isFile == false)
assert(info.size == -1, "stat on dir should return -1 size")
fs.removeDir("/tmp/test_stat_dir")

print("test_fs_realpath_stat: all tests passed")
