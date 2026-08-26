# Test fs.removeFile (renamed from fs.remove) - SPEC sec.12.3.6
# Updated to new SPEC semantics: void return, typed exceptions.
import fs

TMP = "/tmp/alang_fs_remove_test.txt"

# Happy path: remove existing file (returns void)
fs.writeFile(TMP, "x")
fs.removeFile(TMP)
assert(fs.exists(TMP) == false)

# Remove missing path throws FileNotFoundError
try {
  fs.removeFile(TMP)
  assert(false, "removeFile missing should throw")
} catch e : FileNotFoundError {
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# Cannot remove a directory with removeFile - throws IsADirectoryError
DIR = "/tmp/alang_fs_remove_dir_test"
if fs.exists(DIR) { fs.removeTree(DIR) }
fs.mkDir(DIR)
try {
  fs.removeFile(DIR)
  assert(false, "removeFile on dir should throw IsADirectoryError")
} catch e : IsADirectoryError {
} catch e {
  assert(false, "should throw IsADirectoryError, got: " + type(e).name)
}
assert(fs.exists(DIR) == true)
fs.removeDir(DIR)

# Type mismatch throws TypeError
try {
  fs.removeFile(42)
  assert(false)
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

print("test_fs_remove: PASS")
