# Test fs.remove — SPEC §12.3.6
import fs

TMP = "/tmp/alang_fs_remove_test.txt"

# Happy path: remove existing file
fs.writeFile(TMP, "x")
assert(fs.remove(TMP) == true)
assert(fs.exists(TMP) == false)

# Remove twice (second time path doesn't exist) returns false
assert(fs.remove(TMP) == false)

# Cannot remove a directory with remove() — returns false
DIR = "/tmp/alang_fs_remove_dir_test"
fs.mkDir(DIR)
assert(fs.remove(DIR) == false)
assert(fs.exists(DIR) == true)
fs.rmDir(DIR)

# Type mismatch returns false
assert(fs.remove(42) == false)
assert(fs.remove(void) == false)

# Wrong arg count returns false
assert(fs.remove() == false)

print("test_fs_remove: PASS")
