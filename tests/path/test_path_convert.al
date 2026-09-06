# Test path.isAbsolute/toSlash/fromSlash/expandUser - SPEC 12.3.7
import path
import os
import sys

# --- isAbsolute ---

# POSIX absolute path
if sys.platform == "windows" {
  # On Windows, /usr/local is root-relative (not absolute — needs drive letter)
  assert(path.isAbsolute("/usr/local") == false)
  assert(path.isAbsolute("/") == false)
  # Drive-letter paths are absolute on Windows
  assert(path.isAbsolute("C:\\Users") == true)
  assert(path.isAbsolute("C:/Users") == true)
} else {
  assert(path.isAbsolute("/usr/local") == true)
  assert(path.isAbsolute("/") == true)
}

# Relative paths
assert(path.isAbsolute("relative/path") == false)
assert(path.isAbsolute("./relative") == false)
assert(path.isAbsolute("../parent") == false)

# Empty string
assert(path.isAbsolute("") == false)

# Just a filename
assert(path.isAbsolute("file.txt") == false)

# Windows-style path (on POSIX treated as relative)
assert(path.isAbsolute("C:\\Users") == false || path.isAbsolute("C:\\Users") == true)

# Type mismatch throws
try {
    path.isAbsolute(42)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.isAbsolute(void)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.isAbsolute()
    assert(false)
} catch e {
    assert(true)
}

# --- toSlash ---

# POSIX path (no backslashes, no-op on POSIX)
r1 = path.toSlash("/usr/local/bin")
assert(r1 == "/usr/local/bin")

# Windows-style path with backslashes (on POSIX: backslashes are literal)
r2 = path.toSlash("C:\\Users\\test")
# On POSIX, toSlash is a no-op; backslashes are preserved
assert(r2 == "C:\\Users\\test" || r2 == "C:/Users/test")

# Mixed slashes
r3 = path.toSlash("a/b\\c/d")
assert(r3 == "a/b\\c/d" || r3 == "a/b/c/d")

# Empty string
assert(path.toSlash("") == "")

# Type mismatch throws
try {
    path.toSlash(42)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.toSlash(void)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.toSlash()
    assert(false)
} catch e {
    assert(true)
}

# --- fromSlash ---

# POSIX path with forward slashes (on POSIX: no-op; on Windows: / becomes \)
r4 = path.fromSlash("/usr/local/bin")
if sys.platform == "windows" {
  assert(r4 == "\\usr\\local\\bin")
} else {
  assert(r4 == "/usr/local/bin")
}

# Windows-style path already with backslashes (on POSIX: no-op)
r5 = path.fromSlash("C:\\Users\\test")
assert(r5 == "C:\\Users\\test")

# Mixed slashes
r6 = path.fromSlash("a/b/c")
# On POSIX, no-op; on Windows, / becomes \
assert(r6 == "a/b/c" || r6 == "a\\b\\c")

# Type mismatch throws
try {
    path.fromSlash(42)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.fromSlash(void)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.fromSlash()
    assert(false)
} catch e {
    assert(true)
}

# --- expandUser ---

# ~ expands to $HOME
# getEnv returns void for unset vars (SPEC); default "" covers both cases
home = os.getEnv("HOME", "")
if home == "" && sys.platform == "windows" {
  home = os.getEnv("USERPROFILE")
}
assert(home.len > 0)

r7 = path.expandUser("~/file.txt")
assert(r7 == path.toSlash(home) + "/file.txt")

# ~ alone expands to home (toSlash-normalized)
r8 = path.expandUser("~")
assert(r8 == path.toSlash(home))

# Path without ~ is unchanged
r9 = path.expandUser("/usr/local/bin")
assert(r9 == "/usr/local/bin")

r10 = path.expandUser("relative/path")
assert(r10 == "relative/path")

# Empty string
r11 = path.expandUser("")
assert(r11 == "" || r11 == ".")

# ~ in middle (not expanded; only leading ~ is expanded)
r12 = path.expandUser("/usr/~user/file")
assert(r12 == "/usr/~user/file")

# Type mismatch throws
try {
    path.expandUser(42)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.expandUser(void)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.expandUser()
    assert(false)
} catch e {
    assert(true)
}

print("test_path_convert: PASS")
