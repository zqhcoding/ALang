#!al
import path
import os

# toSlash (on Linux, backslashes are literal - no conversion)
assert(path.toSlash("C:\\Users\\test\\file.txt") == "C:\\Users\\test\\file.txt")
assert(path.toSlash("/usr/local/bin") == "/usr/local/bin")
assert(path.toSlash("C:\\Users/test\\file") == "C:\\Users/test\\file")

# fromSlash (on Linux, forward slashes are native - no conversion)
assert(path.fromSlash("C:/Users/test/file.txt") == "C:/Users/test/file.txt")
assert(path.fromSlash("/usr/local/bin") == "/usr/local/bin")

# expandUser edge cases
home = os.getEnv("HOME")
assert(path.expandUser("~/file") == home + "/file")
assert(path.expandUser("~/") == home + "/")
assert(path.expandUser("~") == home)
assert(path.expandUser("file.txt") == "file.txt")
assert(path.expandUser("/usr/~/file") == "/usr/~/file")
assert(path.expandUser("~/../other") == home + "/../other")

# baseName with ext edge cases
assert(path.baseName("file.txt", ".txt") == "file")
assert(path.baseName("archive.tar.gz", ".gz") == "archive.tar")
assert(path.baseName("file.txt", ".md") == "file.txt")
assert(path.baseName("file.txt", "") == "file.txt")

# dirName edge cases
assert(path.dirName("/") == "/")
assert(path.dirName("//usr//bin") == "//usr")
assert(path.dirName("file") == "")

<: "test_path_cross_platform: ALL PASSED"
