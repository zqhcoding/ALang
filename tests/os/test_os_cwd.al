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
os.chDir("/tmp")
newCwd = os.getCwd()
# /tmp may be a symlink (e.g., /private/tmp on macOS); check realpath equivalence
rp1 = fs.realpath("/tmp")
rp2 = fs.realpath(newCwd)
assert(rp1 == rp2)

# chDir back to original
os.chDir(origCwd)
restoredCwd = os.getCwd()
rp3 = fs.realpath(origCwd)
rp4 = fs.realpath(restoredCwd)
assert(rp3 == rp4)

# chDir to non-existent path throws FileNotFoundError (new SPEC)
try {
  r1 = os.chDir("/tmp/alang_os_nonexistent_dir_xyz_12345")
  assert(false, "should throw FileNotFoundError")
} catch e : FileNotFoundError {
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# chDir to a file (not directory) throws NotADirectoryError
fs.writeFile("/tmp/alang_os_chdir_file.txt", "x")
try {
  r2 = os.chDir("/tmp/alang_os_chdir_file.txt")
  assert(false, "chDir to file should throw NotADirectoryError")
} catch e : NotADirectoryError {
} catch e {
  assert(false, "got: " + type(e).name)
}
fs.removeFile("/tmp/alang_os_chdir_file.txt")

# Type mismatch: chDir throws TypeError (new SPEC)
try {
  r3 = os.chDir(42)
  assert(false)
} catch e : TypeError {
}
# Wrong arg count throws TypeError (new SPEC)
try {
  r6 = os.chDir()
  assert(false)
} catch e : TypeError {
}
