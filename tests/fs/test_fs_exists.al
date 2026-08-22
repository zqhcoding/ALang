# Test fs.exists — SPEC §12.3.6
import fs

TMP = "/tmp/alang_fs_exists_test.txt"
fs.writeFile(TMP, "data")

# Existing file
assert(fs.exists(TMP) == true)

# Non-existent file
assert(fs.exists("/tmp/alang_fs_does_not_exist_xyz_12345.txt") == false)

# Existing directory
assert(fs.exists("/tmp") == true)

# Type mismatch returns false
assert(fs.exists(42) == false)
assert(fs.exists(void) == false)

# Wrong arg count returns false
assert(fs.exists() == false)

# Path with ~ expansion (realpath supports it; exists uses same ResolvePath)
# Note: ~ may expand to home dir
assert(fs.exists("~") == true)

fs.remove(TMP)
print("test_fs_exists: PASS")
