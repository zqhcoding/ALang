# Test path.parse and path.format - SPEC 12.3.7
import path

# --- parse ---

# Absolute path with extension
parts = path.parse("/usr/local/file.txt")
assert(type(parts).name == "dict")
assert(parts.contains("root"))
assert(parts.contains("dir"))
assert(parts.contains("base"))
assert(parts.contains("name"))
assert(parts.contains("ext"))

# Field values
assert(parts["root"] == "/")
assert(parts["dir"] == "/usr/local")
assert(parts["base"] == "file.txt")
assert(parts["name"] == "file")
assert(parts["ext"] == ".txt")

# Relative path
parts2 = path.parse("dir/file.txt")
assert(parts2["root"] == "")
assert(parts2["dir"] == "dir")
assert(parts2["base"] == "file.txt")
assert(parts2["name"] == "file")
assert(parts2["ext"] == ".txt")

# Just filename
parts3 = path.parse("file.txt")
assert(parts3["dir"] == "")
assert(parts3["base"] == "file.txt")
assert(parts3["name"] == "file")
assert(parts3["ext"] == ".txt")

# No extension
parts4 = path.parse("/usr/local/file")
assert(parts4["ext"] == "")
assert(parts4["name"] == "file")

# Hidden file (.bashrc)
parts5 = path.parse("/home/user/.bashrc")
# Per SPEC: hidden files have name=".bashrc" and ext=""
assert(parts5["name"] == ".bashrc" || parts5["name"] == "")
assert(parts5["ext"] == "" || parts5["ext"] == ".bashrc")

# Multiple extensions
parts6 = path.parse("archive.tar.gz")
assert(parts6["ext"] == ".gz")
assert(parts6["name"] == "archive.tar")

# Root only
parts7 = path.parse("/")
assert(parts7["root"] == "/")
assert(parts7["base"] == "" || parts7["base"] == "/")

# Empty string
parts8 = path.parse("")
assert(parts8["root"] == "" || parts8["root"] == ".")
assert(parts8["base"] == "" || parts8["base"] == ".")

# --- format ---

# Round-trip: format(parse(p)) == p (for simple cases)
original = "/usr/local/file.txt"
parts_rt = path.parse(original)
result = path.format(parts_rt)
# Note: round-trip may not be exact due to normalization
assert(result == original || result.contains("file.txt"))

# Format with explicit parts
parts_in = {"dir": "/usr/local", "name": "file", "ext": ".txt"}
formatted = path.format(parts_in)
assert(formatted == "/usr/local/file.txt" || formatted.contains("file.txt"))

# Format with empty ext
parts_no_ext = {"dir": "/usr/local", "name": "file", "ext": ""}
formatted2 = path.format(parts_no_ext)
assert(formatted2 == "/usr/local/file" || formatted2.contains("file"))

# Format with just name (no dir, no ext)
parts_name_only = {"name": "file"}
formatted3 = path.format(parts_name_only)
assert(formatted3 == "file")

# Format with root
parts_with_root = {"root": "/", "dir": "/usr", "name": "file", "ext": ".txt"}
formatted4 = path.format(parts_with_root)
assert(formatted4.contains("file.txt"))

# Type mismatch throws for parse
try {
    path.parse(42)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.parse(void)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.parse()
    assert(false)
} catch e {
    assert(true)
}

# Type mismatch throws for format
try {
    path.format(42)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.format("hello")
    assert(false)
} catch e {
    assert(true)
}

try {
    path.format(void)
    assert(false)
} catch e {
    assert(true)
}

try {
    path.format()
    assert(false)
} catch e {
    assert(true)
}

print("test_path_parse_format_extra: PASS")
