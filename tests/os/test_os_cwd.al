# Test os.getCwd and os.chDir - SPEC 12.3.8
import os
import fs

# getCwd returns a non-empty string (the current working directory)
cwd = os.getCwd()
assert(type(cwd).name == "str")
assert(cwd.len > 0)
# Should be an absolute path starting with / on POSIX
assert(cwd[0] == "/")

# Save the original cwd so we can restore it
origCwd = os.getCwd()

# chDir to /tmp
ok = os.chDir("/tmp")
assert(ok == true)
newCwd = os.getCwd()
# /tmp may be a symlink (e.g., /private/tmp on macOS); check realpath equivalence
rp1 = fs.realpath("/tmp")
rp2 = fs.realpath(newCwd)
assert(rp1 == rp2)

# chDir back to original
ok2 = os.chDir(origCwd)
assert(ok2 == true)
restoredCwd = os.getCwd()
rp3 = fs.realpath(origCwd)
rp4 = fs.realpath(restoredCwd)
assert(rp3 == rp4)

# chDir to non-existent path returns false
r1 = os.chDir("/tmp/alang_os_nonexistent_dir_xyz_12345")
assert(r1 == false)

# chDir to a file (not directory) returns false
fs.writeFile("/tmp/alang_os_chdir_file.txt", "x")
r2 = os.chDir("/tmp/alang_os_chdir_file.txt")
assert(r2 == false)
fs.remove("/tmp/alang_os_chdir_file.txt")

# Type mismatch
r3 = os.chDir(42)
assert(r3 == false)
r4 = os.chDir(void)
assert(r4 == false)
r5 = os.chDir(true)
assert(r5 == false)

# Wrong arg count returns false
r6 = os.chDir()
assert(r6 == false)

print("test_os_cwd: PASS")
