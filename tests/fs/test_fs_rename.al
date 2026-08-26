# Test fs.rename - SPEC 12.3.6
# Updated to new SPEC semantics: rename returns void, errors throw typed exceptions.
import fs

SRC = "/tmp/alang_fs_rename_src.txt"
DST = "/tmp/alang_fs_rename_dst.txt"

# Happy path: rename file (returns void)
fs.writeFile(SRC, "content")
fs.rename(SRC, DST)
assert(fs.exists(SRC) == false)
assert(fs.exists(DST) == true)
content = fs.readFile(DST)
assert(content == "content")
fs.removeFile(DST)

# Rename to overwrite existing destination
fs.writeFile(SRC, "first")
fs.writeFile(DST, "second")
fs.rename(SRC, DST)
content = fs.readFile(DST)
assert(content == "first")
assert(fs.exists(SRC) == false)
fs.removeFile(DST)

# Rename missing source throws FileNotFoundError
try {
  fs.rename("/tmp/alang_fs_nonexistent_src.txt", DST)
  assert(false, "rename missing source should throw")
} catch e : FileNotFoundError {
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# Rename directory
SRC_DIR = "/tmp/alang_fs_rename_srcdir"
DST_DIR = "/tmp/alang_fs_rename_dstdir"
if fs.exists(SRC_DIR) { fs.removeTree(SRC_DIR) }
if fs.exists(DST_DIR) { fs.removeTree(DST_DIR) }
fs.mkDir(SRC_DIR)
fs.rename(SRC_DIR, DST_DIR)
assert(fs.exists(SRC_DIR) == false)
assert(fs.exists(DST_DIR) == true)
fs.removeDir(DST_DIR)

# Type mismatch throws TypeError
try {
  fs.rename(42, DST)
  assert(false, "rename(42, ...) should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}
try {
  fs.rename(SRC, 42)
  assert(false, "rename(..., 42) should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

print("test_fs_rename: PASS")
