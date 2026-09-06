#!al
import path
import os
import sys

# sep / delimiter
assert(type(path.sep).name == "str")
assert(path.sep == "/")
assert(type(path.delimiter).name == "str")
if sys.platform == "windows" {
  assert(path.delimiter == ";")
} else {
  assert(path.delimiter == ":")
}

# join
assert(path.join("usr", "local") == "usr/local")
assert(path.join("usr", "local", "bin") == "usr/local/bin")
assert(path.join("usr//lib", "../bin") == "usr//lib/../bin")

# normalize (SPEC: trailing separator removed except root; "" -> ".")
assert(path.normalize("usr/lib/../bin") == "usr/bin")
assert(path.normalize("usr/lib/") == "usr/lib")
assert(path.normalize("usr//lib//bin") == "usr/lib/bin")
assert(path.normalize("") == ".")
assert(path.normalize("/") == "/")

# isAbsolute
if sys.platform == "windows" {
  assert(path.isAbsolute("C:\\usr") == true)
  assert(path.isAbsolute("C:/usr") == true)
} else {
  assert(path.isAbsolute("/usr") == true)
}
assert(path.isAbsolute("usr") == false)
assert(path.isAbsolute("./relative") == false)

# dirName
assert(path.dirName("/usr/local/bin") == "/usr/local")
assert(path.dirName("filename.txt") == "")
assert(path.dirName("/root") == "/")

# baseName
assert(path.baseName("/usr/local/bin") == "bin")
assert(path.baseName("/usr/local/file.txt", ".txt") == "file")
assert(path.baseName("/usr/local/file.txt", ".md") == "file.txt")

# extName
assert(path.extName("file.txt") == ".txt")
assert(path.extName("Makefile") == "")
assert(path.extName(".bashrc") == "")

# toSlash / fromSlash (no-op on Linux, converts on Windows)
if sys.platform == "windows" {
  assert(path.toSlash("C:\\Users\\test") == "C:/Users/test")
  assert(path.fromSlash("C:/Users/test") == "C:\\Users\\test")
} else {
  assert(path.toSlash("C:\\Users\\test") == "C:\\Users\\test")
  assert(path.fromSlash("C:/Users/test") == "C:/Users/test")
}

# expandUser
# getEnv returns void for unset vars (SPEC); default "" covers both cases
home = os.getEnv("HOME", "")
if home == "" && sys.platform == "windows" {
  home = os.getEnv("USERPROFILE")
}
assert(path.expandUser("~/file.txt") == path.toSlash(home) + "/file.txt")
assert(path.expandUser("/usr/local/bin") == "/usr/local/bin")

<: "test_path_basic: ALL PASSED"
