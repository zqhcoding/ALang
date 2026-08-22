# Test fs.mkDir, fs.rmDir, fs.isDir, fs.isFile — SPEC §12.3.6
import fs

DIR = "/tmp/alang_fs_mkdir_test"
SUBDIR = "/tmp/alang_fs_mkdir_test/sub"

# Cleanup if exists from prior run (recursive)
if fs.exists(DIR) {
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

# mkDir happy path
assert(fs.mkDir(DIR) == true)
assert(fs.isDir(DIR) == true)
assert(fs.isFile(DIR) == false)

# mkDir on existing dir returns false
assert(fs.mkDir(DIR) == false)

# mkDir cannot create nested dir if parent missing (mkdir semantics, not mkdir -p)
NESTED = "/tmp/alang_fs_mkdir_no_parent_xyz/child"
ok = fs.mkDir(NESTED)
assert(ok == false)
assert(fs.exists(NESTED) == false)

# But mkDir on sub-path of existing dir succeeds (parent exists, child does not)
SUBDIR = "/tmp/alang_fs_mkdir_test/sub"
ok2 = fs.mkDir(SUBDIR)
assert(ok2 == true)
assert(fs.isDir(SUBDIR) == true)
fs.rmDir(SUBDIR)

# isDir/isFile on file
F = "/tmp/alang_fs_mkdir_test/file.txt"
fs.writeFile(F, "x")
assert(fs.isFile(F) == true)
assert(fs.isDir(F) == false)
fs.remove(F)

# rmDir happy path
assert(fs.rmDir(DIR) == true)
assert(fs.exists(DIR) == false)

# rmDir on non-existent returns false
assert(fs.rmDir(DIR) == false)

# rmDir on non-empty dir returns false
fs.mkDir(DIR)
fs.writeFile(DIR + "/file.txt", "x")
assert(fs.rmDir(DIR) == false)
fs.remove(DIR + "/file.txt")
assert(fs.rmDir(DIR) == true)

# rmDir on file (not dir) returns false
fs.writeFile("/tmp/alang_fs_rmdir_file.txt", "x")
assert(fs.rmDir("/tmp/alang_fs_rmdir_file.txt") == false)
fs.remove("/tmp/alang_fs_rmdir_file.txt")

# Type mismatch
assert(fs.mkDir(42) == false)
assert(fs.rmDir(42) == false)
assert(fs.isDir(42) == false)
assert(fs.isFile(42) == false)
assert(fs.isDir(void) == false)
assert(fs.isFile(void) == false)

# Wrong arg count
assert(fs.mkDir() == false)
assert(fs.rmDir() == false)
assert(fs.isDir() == false)
assert(fs.isFile() == false)

# isDir/isFile on missing path return false
assert(fs.isDir("/tmp/alang_fs_does_not_exist_xyz") == false)
assert(fs.isFile("/tmp/alang_fs_does_not_exist_xyz") == false)

print("test_fs_dirs: PASS")
