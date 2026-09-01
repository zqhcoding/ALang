#!al
import path
import os
import sys

# toSlash — converts \ to / on Windows, no-op on POSIX
if sys.platform == "windows" {
  assert(path.toSlash("C:\\Users\\test\\file.txt") == "C:/Users/test/file.txt")
  assert(path.toSlash("C:\\Users/test\\file") == "C:/Users/test/file")
} else {
  assert(path.toSlash("C:\\Users\\test\\file.txt") == "C:\\Users\\test\\file.txt")
  assert(path.toSlash("C:\\Users/test\\file") == "C:\\Users/test\\file")
}
assert(path.toSlash("/usr/local/bin") == "/usr/local/bin")

# fromSlash — converts / to \ on Windows, no-op on POSIX
if sys.platform == "windows" {
  assert(path.fromSlash("C:/Users/test/file.txt") == "C:\\Users\\test\\file.txt")
} else {
  assert(path.fromSlash("C:/Users/test/file.txt") == "C:/Users/test/file.txt")
}
# fromSlash on POSIX-only path (on Windows: / becomes \)
if sys.platform == "windows" {
  assert(path.fromSlash("/usr/local/bin") == "\\usr\\local\\bin")
} else {
  assert(path.fromSlash("/usr/local/bin") == "/usr/local/bin")
}

# expandUser edge cases
home = os.getEnv("HOME")
if home == "" && sys.platform == "windows" {
  home = os.getEnv("USERPROFILE")
}
homeSlash = path.toSlash(home)
assert(path.expandUser("~/file") == homeSlash + "/file")
assert(path.expandUser("~/") == homeSlash + "/")
assert(path.expandUser("~") == homeSlash)
assert(path.expandUser("file.txt") == "file.txt")
assert(path.expandUser("/usr/~/file") == "/usr/~/file")
assert(path.expandUser("~/../other") == homeSlash + "/../other")

# baseName with ext edge cases
assert(path.baseName("file.txt", ".txt") == "file")
assert(path.baseName("archive.tar.gz", ".gz") == "archive.tar")
assert(path.baseName("file.txt", ".md") == "file.txt")
assert(path.baseName("file.txt", "") == "file.txt")

# dirName edge cases
assert(path.dirName("/") == "/")
# On Windows, //usr//bin may be interpreted as UNC path
dn = path.dirName("//usr//bin")
assert(dn == "//usr" || dn == "\\\\usr", "dirName(//usr//bin) should be //usr or \\\\usr, got: " + dn)
assert(path.dirName("file") == "")

<: "test_path_cross_platform: ALL PASSED"
