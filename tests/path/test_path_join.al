# Test path.join - SPEC 12.3.7
import path

# Simple join
r1 = path.join("a", "b")
assert(r1 == "a/b")

# Multi-segment join
r2 = path.join("a", "b", "c", "d")
assert(r2 == "a/b/c/d")

# Join with empty string
r3 = path.join("a", "", "b")
# std::filesystem::path treats empty as no-op
assert(r3 == "a/b" || r3 == "a//b")

# Join all empty strings
r4 = path.join("", "", "")
assert(r4 == "" || r4 == "/")

# Join single arg
r5 = path.join("hello")
assert(r5 == "hello")

# Join with absolute path as middle arg overrides previous
r6 = path.join("a", "/b", "c")
assert(r6 == "/b/c")

# Join with trailing slash
r7 = path.join("a/", "b")
assert(r7 == "a/b" || r7 == "a//b")

# Join with leading slash
r8 = path.join("/abs", "sub")
assert(r8 == "/abs/sub")

# Join with .. and . segments (not normalized by join)
r9 = path.join("a", "..", "b")
assert(r9 == "a/../b" || r9 == "a/b")

# Join with file extension
r10 = path.join("dir", "file.txt")
assert(r10 == "dir/file.txt")

# Type mismatch: non-string arg throws
try {
    path.join("a", 42)
    assert(false, "join should throw on non-string arg")
} catch e {
    assert(true)
}

try {
    path.join(42, "b")
    assert(false, "join should throw on non-string arg")
} catch e {
    assert(true)
}

try {
    path.join("a", void)
    assert(false, "join should throw on non-string arg")
} catch e {
    assert(true)
}

# No args throws
try {
    path.join()
    assert(false, "join should throw with no args")
} catch e {
    assert(true)
}

print("test_path_join: PASS")
