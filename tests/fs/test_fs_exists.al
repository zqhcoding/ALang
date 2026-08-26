# Test fs.exists - SPEC sec.12.3.6
import fs

TMP = "/tmp/alang_fs_exists_test.txt"
fs.writeFile(TMP, "data")

# Existing file
assert(fs.exists(TMP) == true)

# Non-existent file
assert(fs.exists("/tmp/alang_fs_does_not_exist_xyz_12345.txt") == false)

# Existing directory
assert(fs.exists("/tmp") == true)

# Type mismatch throws TypeError (new SPEC)
try {
  fs.exists(42)
  assert(false, "exists(42) should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}
try {
  fs.exists(void)
  assert(false, "exists(void) should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

fs.removeFile(TMP)
print("test_fs_exists: PASS")
