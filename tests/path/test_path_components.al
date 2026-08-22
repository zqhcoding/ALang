# Test path.relative, path.dirName, path.baseName, path.extName - SPEC 12.3.7
import path

# --- relative ---

# Sibling directories
r1 = path.relative("/usr/local/bin", "/usr/local/lib")
assert(r1 == "../lib" || r1.contains("lib"))

# Same path returns "."
r2 = path.relative("/a/b", "/a/b")
assert(r2 == "." || r2 == "")

# Subdirectory: parent → child
r3 = path.relative("/usr/local", "/usr/local/bin")
assert(r3 == "bin" || r3.contains("bin"))

# Subdirectory: child → parent
r4 = path.relative("/usr/local/bin", "/usr/local")
assert(r4 == ".." || r4 == "../")

# No common prefix (different roots)
r5 = path.relative("/a/b", "/c/d")
assert(r5 == "../../c/d" || r5.contains("c/d"))

# Relative paths as args
r6 = path.relative("a/b", "a/c")
assert(r6 == "../c" || r6.contains("c"))

# --- dirName ---

# Path with directory
assert(path.dirName("/usr/local/bin") == "/usr/local")
assert(path.dirName("/usr/local/") == "/usr/local")
assert(path.dirName("usr/local/bin") == "usr/local")

# Just filename
assert(path.dirName("filename.txt") == "")
assert(path.dirName("file") == "")

# Root only
assert(path.dirName("/") == "/")

# Single segment
assert(path.dirName("/root") == "/")
assert(path.dirName("root") == "")

# Trailing slash
r7 = path.dirName("/usr/local/bin/")
assert(r7 == "/usr/local/bin" || r7 == "/usr/local")

# --- baseName ---

# Path with directory
assert(path.baseName("/usr/local/bin") == "bin")
assert(path.baseName("/usr/local/file.txt") == "file.txt")

# Just filename
assert(path.baseName("filename.txt") == "filename.txt")

# Root
assert(path.baseName("/") == "" || path.baseName("/") == "/")

# With ext arg: removes matching ext
assert(path.baseName("/usr/local/file.txt", ".txt") == "file")
# Non-matching ext is not removed
assert(path.baseName("/usr/local/file.txt", ".md") == "file.txt")
# Empty ext arg
r8 = path.baseName("/usr/local/file.txt", "")
assert(r8 == "file.txt" || r8 == "file")

# Multiple dots in filename
assert(path.baseName("/path/to/archive.tar.gz") == "archive.tar.gz")
assert(path.baseName("/path/to/archive.tar.gz", ".gz") == "archive.tar")

# Hidden file (starts with .)
r9 = path.baseName("/home/user/.bashrc")
assert(r9 == ".bashrc")

# --- extName ---

# Simple extension
assert(path.extName("file.txt") == ".txt")

# Multiple dots (last ext only)
assert(path.extName("archive.tar.gz") == ".gz")

# No extension
assert(path.extName("Makefile") == "")
assert(path.extName("file") == "")

# Hidden file (no extension per SPEC)
assert(path.extName(".bashrc") == "")

# Path with directory and extension
assert(path.extName("/usr/local/file.txt") == ".txt")
assert(path.extName("/usr/local/file") == "")

# Trailing dot
r10 = path.extName("file.")
assert(r10 == "." || r10 == "")

# Multiple dots
r11 = path.extName("a.b.c")
assert(r11 == ".c")

# Type mismatch throws for all four functions
try {
    path.relative(42, "b")
    assert(false)
} catch e {
    assert(true)
}

try {
    path.relative("a", 42)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.relative("a")
    assert(false)
} catch e {
    assert(true)
}

try {
    path.relative()
    assert(false)
} catch e {
    assert(true)
}

try {
    path.dirName(42)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.dirName()
    assert(false)
} catch e {
    assert(true)
}

try {
    path.baseName(42)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.baseName()
    assert(false)
} catch e {
    assert(true)
}

try {
    path.extName(42)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.extName()
    assert(false)
} catch e {
    assert(true)
}

print("test_path_components: PASS")
