# Test path constants - SPEC 12.3.7
import path

# path.sep is a string of length 1
assert(type(path.sep).name == "str")
assert(path.sep.len == 1)

# On POSIX, sep is "/"
# On Windows, sep is "\\"
assert(path.sep == "/" || path.sep == "\\")

# path.delimiter is a string of length 1
assert(type(path.delimiter).name == "str")
assert(path.delimiter.len == 1)

# On POSIX, delimiter is ":"
# On Windows, delimiter is ";"
assert(path.delimiter == ":" || path.delimiter == ";")

# Constants are accessed as attributes, not called
s1 = path.sep
s2 = path.sep
assert(s1 == s2)

d1 = path.delimiter
d2 = path.delimiter
assert(d1 == d2)

# Verify sep matches the platform's actual separator
# (On POSIX, "/" is the separator)
import os
if os.uname()["sysname"] == "Darwin" || os.uname()["sysname"] == "Linux" {
    assert(path.sep == "/")
    assert(path.delimiter == ":")
}

print("test_path_constants: PASS")
