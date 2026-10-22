# Test fs.isWritable - SPEC sec.12.3.6
import fs
import os

TMP = "/tmp/alang_fs_iswritable_test.txt"
fs.writeFile(TMP, "data")

# Writable file (freshly created under the user's umask)
assert(fs.isWritable(TMP) == true)

# Strip write bits -> not writable (292 = 0o444)
fs.chmod(TMP, 292)
assert(fs.isWritable(TMP) == false)

# Restore write bits -> writable again (420 = 0o644)
fs.chmod(TMP, 420)
assert(fs.isWritable(TMP) == true)

# Writable directory (may create entries inside)
assert(fs.isWritable("/tmp") == true)

# Non-existent path: predicate family, false without throwing
assert(fs.isWritable("/tmp/alang_fs_iswritable_missing_xyz.txt") == false)

# Broken symlink target: follows to a missing path
os.system("ln -sf /tmp/alang_fs_iswritable_missing_xyz.txt /tmp/alang_fs_iswritable_link.txt")
assert(fs.isWritable("/tmp/alang_fs_iswritable_link.txt") == false)
fs.removeFile("/tmp/alang_fs_iswritable_link.txt")

# Type mismatch throws TypeError
try {
  fs.isWritable(42)
  assert(false, "isWritable(42) should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}
try {
  fs.isWritable(void)
  assert(false, "isWritable(void) should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

fs.removeFile(TMP)
print("test_fs_iswritable: PASS")
