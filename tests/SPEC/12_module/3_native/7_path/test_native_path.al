#!al
# SPEC §12.3.7 path module validation
import path
import os

# Module is loaded as object
assert(type(path).name == "object")

# Constants
assert(type(path.sep).name == "str")
assert(path.sep.len == 1)
assert(path.sep == "/" || path.sep == "\\")

assert(type(path.delimiter).name == "str")
assert(path.delimiter.len == 1)
assert(path.delimiter == ":" || path.delimiter == ";")

# join
assert(path.join("a", "b") == "a/b")
assert(path.join("a", "b", "c") == "a/b/c")

# normalize
assert(path.normalize("a/./b") == "a/b")
assert(path.normalize("a/b/../c") == "a/c")

# resolve (absolute)
r = path.resolve("/usr/local", "../bin")
assert(r == "/usr/bin")

# relative
rel = path.relative("/usr/local/bin", "/usr/local/lib")
assert(rel == "../lib" || rel.contains("lib"))

# dirName / baseName / extName
assert(path.dirName("/usr/local/bin") == "/usr/local")
assert(path.baseName("/usr/local/file.txt") == "file.txt")
assert(path.extName("file.txt") == ".txt")

# baseName with ext arg
assert(path.baseName("/path/file.txt", ".txt") == "file")

# parse / format round-trip
parts = path.parse("/usr/local/file.txt")
assert(parts.contains("dir"))
assert(parts.contains("name"))
assert(parts.contains("ext"))
assert(parts["dir"] == "/usr/local")
assert(parts["name"] == "file")
assert(parts["ext"] == ".txt")

# format
formatted = path.format({"dir": "/usr/local", "name": "file", "ext": ".txt"})
assert(formatted == "/usr/local/file.txt" || formatted.contains("file.txt"))

# isAbsolute
assert(path.isAbsolute("/usr/local") == true)
assert(path.isAbsolute("relative/path") == false)

# toSlash / fromSlash
r1 = path.toSlash("/usr/local/bin")
assert(r1 == "/usr/local/bin")

r2 = path.fromSlash("/usr/local/bin")
assert(r2 == "/usr/local/bin")

# expandUser
home = os.getEnv("HOME")
assert(path.expandUser("~/file.txt") == home + "/file.txt")
assert(path.expandUser("/usr/local") == "/usr/local")

# error paths
caught = false
try {
    path.join(42, "b")
} catch e {
    caught = true
}
assert(caught)

caught = false
try {
    path.normalize(42)
} catch e {
    caught = true
}
assert(caught)
