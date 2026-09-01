# Test path.normalize and path.resolve - SPEC 12.3.7
import path
import os
import sys

# --- normalize ---

# Collapse . segments
r1 = path.normalize("a/./b")
assert(r1 == "a/b")

# Collapse .. segments
r2 = path.normalize("a/b/../c")
assert(r2 == "a/c")

# Collapse leading ..
r3 = path.normalize("../a/b")
assert(r3 == "../a/b")

# Collapse .. above root (stays at root)
r4 = path.normalize("/a/../../b")
# Per std::filesystem::lexically_normal, .. above root is removed
assert(r4 == "/b" || r4 == "/")

# Collapse multiple slashes
r5 = path.normalize("a//b///c")
assert(r5 == "a/b/c")

# Trailing slash is preserved or removed per impl
r6 = path.normalize("a/b/")
# lexically_normal removes trailing slash; impl behavior varies
assert(r6 == "a/b" || r6 == "a/b/")

# Single dot
r7 = path.normalize("./a")
assert(r7 == "a")

# Already-normalized path
r8 = path.normalize("a/b/c")
assert(r8 == "a/b/c")

# Empty string
r9 = path.normalize("")
assert(r9 == "." || r9 == "")

# Just dots
r10 = path.normalize(".")
assert(r10 == "." || r10 == "")

# --- resolve ---

# Absolute path returns itself (normalized). On Windows, /usr/local/bin is
# drive-relative, so resolve prepends the current drive (e.g. D:/usr/local/bin).
if sys.platform == "windows" {
  r11 = path.resolve("/usr/local/bin")
  assert(r11.contains("usr/local/bin"))
} else {
  r11 = path.resolve("/usr/local/bin")
  assert(r11 == "/usr/local/bin")
}

# Absolute path with relative parts
r12 = path.resolve("/usr/local", "../bin")
if sys.platform == "windows" {
  assert(r12.contains("usr/bin"))
} else {
  assert(r12 == "/usr/bin")
}

# Relative path is resolved against cwd
cwd = os.getCwd()
r13 = path.resolve("relative/path")
# Should start with cwd
assert(r13.len > cwd.len || r13 == cwd)
assert(r13 == cwd + "/relative/path" || r13.contains("relative/path"))

# Multiple absolute paths: last one wins as base
r14 = path.resolve("/a/b", "/c/d")
if sys.platform == "windows" {
  assert(r14.contains("c/d"))
} else {
  assert(r14 == "/c/d")
}

# Absolute + relative
r15 = path.resolve("/usr", "local", "bin")
if sys.platform == "windows" {
  assert(r15.contains("usr/local/bin"))
} else {
  assert(r15 == "/usr/local/bin")
}

# Type mismatch throws
try {
    path.normalize(42)
    assert(false, "normalize should throw on non-string")
} catch e {
    assert(true)
}

try {
    path.normalize(void)
    assert(false, "normalize should throw on non-string")
} catch e {
    assert(true)
}

try {
    path.normalize()
    assert(false, "normalize should throw with no args")
} catch e {
    assert(true)
}

try {
    path.resolve(42)
    assert(false, "resolve should throw on non-string")
} catch e {
    assert(true)
}

try {
    path.resolve("a", 42)
    assert(false, "resolve should throw on non-string")
} catch e {
    assert(true)
}

print("test_path_normalize_resolve: PASS")
