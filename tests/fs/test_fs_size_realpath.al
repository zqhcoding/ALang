# Test fs.size and fs.realpath — SPEC §12.3.6
import fs

TMP = "/tmp/alang_fs_size_test.txt"

# fs.size on small file
fs.writeFile(TMP, "hello")
assert(fs.size(TMP) == 5)

# fs.size on UTF-8 file (byte count, not char count)
fs.writeFile(TMP, "你好")  # 6 bytes in UTF-8
assert(fs.size(TMP) == 6)

# fs.size on empty file
fs.writeFile(TMP, "")
assert(fs.size(TMP) == 0)

# fs.size on missing path returns -1 (per impl)
assert(fs.size("/tmp/alang_fs_does_not_exist_xyz_12345.txt") == -1)

# fs.size on directory returns non-negative (impl-defined, typically > 0)
size_dir = fs.size("/tmp")
assert(size_dir >= 0)

# Type mismatch returns 0 (per impl)
assert(fs.size(42) == 0)
assert(fs.size(void) == 0)

# Wrong arg count returns 0
assert(fs.size() == 0)

# ---- fs.realpath ----

# realpath on existing file returns absolute path
fs.writeFile(TMP, "x")
rp = fs.realpath(TMP)
assert(type(rp).name == "str")
assert(rp == "/tmp/alang_fs_size_test.txt" || rp.endsWith("alang_fs_size_test.txt"))

# realpath on ~ returns home directory (absolute path)
home = fs.realpath("~")
assert(type(home).name == "str")
assert(home.len > 0)
assert(home[0] == "/")  # starts with / on POSIX

# realpath on relative path returns absolute path
cwd = fs.realpath(".")
assert(cwd.len > 0)
assert(cwd[0] == "/")

# realpath on non-string arg throws RuntimeError (per impl)
try {
    fs.realpath(42)
    assert(false, "realpath should throw on non-string arg")
} catch e {
    assert(str(e).contains("string"))
}

# realpath on missing path still returns resolved absolute path (impl just resolves, doesn't require existence)
resolved_missing = fs.realpath("/tmp/alang_fs_does_not_exist_xyz_12345")
assert(type(resolved_missing).name == "str")
assert(resolved_missing.len > 0)

fs.remove(TMP)
print("test_fs_size_realpath: PASS")
