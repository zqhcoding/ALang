# Test fs.listDir — SPEC §12.3.6
import fs

# Set up a known directory with known entries
DIR = "/tmp/alang_fs_listdir_test"
if fs.exists(DIR) {
    # Clean prior contents
    for name : fs.listDir(DIR) {
        full = DIR + "/" + name
        if fs.isDir(full) {
            fs.rmDir(full)
        } else {
            fs.remove(full)
        }
    }
    fs.rmDir(DIR)
}

fs.mkDir(DIR)
fs.writeFile(DIR + "/file_a.txt", "a")
fs.writeFile(DIR + "/file_b.txt", "b")
fs.mkDir(DIR + "/subdir")

# Happy path: listDir returns a list of names (not paths)
entries = fs.listDir(DIR)
assert(entries.len == 3)

# Each entry is a string name (no "/" prefix, no . or ..)
for e : entries {
    assert(type(e).name == "str")
    assert(e != ".")
    assert(e != "..")
}

# Verify expected entries present (order not guaranteed)
names = {}
for e : entries {
    names[e] = true
}
assert(names["file_a.txt"] == true)
assert(names["file_b.txt"] == true)
assert(names["subdir"] == true)

# listDir on missing path returns empty list
missing = fs.listDir("/tmp/alang_fs_does_not_exist_xyz_12345")
assert(missing.len == 0)

# listDir on file (not dir) returns empty list
F = "/tmp/alang_fs_listdir_file.txt"
fs.writeFile(F, "x")
assert(fs.listDir(F).len == 0)
fs.remove(F)

# Type mismatch returns empty list
assert(fs.listDir(42).len == 0)
assert(fs.listDir(void).len == 0)

# Wrong arg count returns empty list
assert(fs.listDir().len == 0)

# Cleanup
fs.remove(DIR + "/file_a.txt")
fs.remove(DIR + "/file_b.txt")
fs.rmDir(DIR + "/subdir")
fs.rmDir(DIR)

print("test_fs_listDir: PASS")
