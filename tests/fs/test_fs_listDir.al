# Test fs.listDir - SPEC sec.12.3.6
# Updated to new SPEC semantics: errors throw typed exceptions.
import fs

# Set up a known directory with known entries
DIR = "/tmp/alang_fs_listdir_test"
if fs.exists(DIR) {
    fs.removeTree(DIR)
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
assert(names["file_a.txt"])
assert(names["file_b.txt"])
assert(names["subdir"])

# listDir on missing path throws FileNotFoundError
try {
  fs.listDir("/tmp/alang_fs_does_not_exist_xyz_12345")
  assert(false)
} catch e : FileNotFoundError {
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# listDir on file (not dir) throws NotADirectoryError
F = "/tmp/alang_fs_listdir_file.txt"
fs.writeFile(F, "x")
try {
  fs.listDir(F)
  assert(false)
} catch e : NotADirectoryError {
} catch e {
  assert(false, "should throw NotADirectoryError, got: " + type(e).name)
}
fs.removeFile(F)

# Type mismatch throws TypeError
try {
  fs.listDir(42)
  assert(false)
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Cleanup
fs.removeTree(DIR)

print("test_fs_listDir: PASS")
