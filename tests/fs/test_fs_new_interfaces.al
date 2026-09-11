# SPEC sec.12.3.6: fs new interfaces - writeBytes, isLink, walk, stat, chmod, touch, FileObj new methods
# TODO: impl pending - all tests RED until new interfaces are implemented
import fs
import path
import sys
import os
import time

# Platform-appropriate temp directory
if sys.platform == "windows" {
  tmpDir = os.getEnv("TEMP")
  if tmpDir == "" { tmpDir = "C:\\Windows\\Temp" }
} else {
  tmpDir = "/tmp"
}

# Test 1: fs.isLink - checks if path is a symbolic link (uses lstat, not following)
# On POSIX without symlinks, should return false for regular files
fs.writeFile(tmpDir + "/test_islink_file.txt", "x")
assert(fs.isLink(tmpDir + "/test_islink_file.txt") == false, "regular file is not a link")

# Test 2: fs.isLink on non-existent returns false (not throw, it's a boolean check)
assert(fs.isLink("/nonexistent_link_xyz") == false)

# Test 3: fs.touch creates empty file or updates mtime
if fs.exists(tmpDir + "/test_touch.txt") { fs.removeFile(tmpDir + "/test_touch.txt") }
fs.touch(tmpDir + "/test_touch.txt")
assert(fs.exists(tmpDir + "/test_touch.txt") == true)
assert(fs.size(tmpDir + "/test_touch.txt") == 0)
fs.removeFile(tmpDir + "/test_touch.txt")

# Test 4: fs.touch on existing file updates mtime (no error; stat mtime has
# 1s resolution, hence the sleep)
fs.writeFile(tmpDir + "/test_touch2.txt", "hello")
mtimeBefore = fs.stat(tmpDir + "/test_touch2.txt")["mtime"]
time.sleep(1.1)
fs.touch(tmpDir + "/test_touch2.txt")
assert(fs.stat(tmpDir + "/test_touch2.txt")["mtime"] > mtimeBefore, "touch must update mtime")
assert(fs.readFile(tmpDir + "/test_touch2.txt") == "hello")  # content unchanged
fs.removeFile(tmpDir + "/test_touch2.txt")

# Test 5: fs.walk yields [dirPath, dirs, files] tuples
fs.mkDir(tmpDir + "/test_walk/a/b", recursive=true, existOk=true)
fs.writeFile(tmpDir + "/test_walk/root.txt", "1")
fs.writeFile(tmpDir + "/test_walk/a/file.txt", "2")
fs.writeFile(tmpDir + "/test_walk/a/b/deep.txt", "3")

walkCount = 0
for entry : fs.walk(tmpDir + "/test_walk") {
  walkCount = walkCount + 1
  dirPath = entry[0]
  dirs = entry[1]
  files = entry[2]
  assert(type(dirPath).name == "str", "dirPath should be str")
  assert(type(dirs).name == "list", "dirs should be list")
  assert(type(files).name == "list", "files should be list")
}
assert(walkCount >= 3, "should visit at least 3 directories")
fs.removeTree(tmpDir + "/test_walk")

# Test 6: fs.chmod changes file permissions (POSIX only)
if sys.platform != "windows" {
  fs.writeFile(tmpDir + "/test_chmod.txt", "x")
  fs.chmod(tmpDir + "/test_chmod.txt", 384)  # rw for owner only (0o600)
  info = fs.stat(tmpDir + "/test_chmod.txt")
  assert(info.mode > 0)
  fs.chmod(tmpDir + "/test_chmod.txt", 420)  # restore (0o644)
  fs.removeFile(tmpDir + "/test_chmod.txt")
}

# Test 7: fs.stat returns dict with all expected fields
fs.writeFile(tmpDir + "/test_stat_full.txt", "hello world")
info = fs.stat(tmpDir + "/test_stat_full.txt")
assert(info.size == 11)
assert(info.isFile == true)
assert(info.isDir == false)
assert(info.isLink == false)
assert(type(info.mode).name == "int")
assert(info.mtime > 0)
assert(type(info.ctime).name == "float")
assert(type(info.atime).name == "float")
fs.removeFile(tmpDir + "/test_stat_full.txt")

# Test 8: FileObj.flush - flushes write buffer
f = fs.open(tmpDir + "/test_flush.txt", "w")
f.write("buffered data")
f.flush()  # should not throw
f.close()
assert(fs.readFile(tmpDir + "/test_flush.txt") == "buffered data")
fs.removeFile(tmpDir + "/test_flush.txt")

# Test 9: FileObj.truncate
f = fs.open(tmpDir + "/test_truncate.txt", "w")
f.write("hello world")
f.close()
f = fs.open(tmpDir + "/test_truncate.txt", "r+")
f.truncate(5)  # truncate to 5 bytes
f.close()
assert(fs.readFile(tmpDir + "/test_truncate.txt") == "hello")
fs.removeFile(tmpDir + "/test_truncate.txt")

# Test 10: FileObj.fileno returns int fd
f = fs.open(tmpDir + "/test_fileno.txt", "w")
fd = f.fileno()
assert(type(fd).name == "int", "fileno should return int, got: " + type(fd).name)
f.close()
fs.removeFile(tmpDir + "/test_fileno.txt")

print("test_fs_new_interfaces: all tests passed")
