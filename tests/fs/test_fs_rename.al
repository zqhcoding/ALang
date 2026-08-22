# Test fs.rename - SPEC 12.3.6
import fs

SRC = "/tmp/alang_fs_rename_src.txt"
DST = "/tmp/alang_fs_rename_dst.txt"

# Happy path: rename file
fs.writeFile(SRC, "content")
ok = fs.rename(SRC, DST)
assert(ok == true)
assert(fs.exists(SRC) == false)
assert(fs.exists(DST) == true)
content = fs.readFile(DST)
assert(content == "content")
fs.remove(DST)

# Rename to overwrite existing destination
fs.writeFile(SRC, "first")
fs.writeFile(DST, "second")
ok = fs.rename(SRC, DST)
assert(ok == true)
content = fs.readFile(DST)
assert(content == "first")
assert(fs.exists(SRC) == false)
fs.remove(DST)

# Rename missing source returns false
ok = fs.rename("/tmp/alang_fs_nonexistent_src.txt", DST)
assert(ok == false)

# Rename directory
SRC_DIR = "/tmp/alang_fs_rename_srcdir"
DST_DIR = "/tmp/alang_fs_rename_dstdir"
fs.mkDir(SRC_DIR)
ok = fs.rename(SRC_DIR, DST_DIR)
assert(ok == true)
assert(fs.exists(SRC_DIR) == false)
assert(fs.exists(DST_DIR) == true)
fs.rmDir(DST_DIR)

# Type mismatch returns false
r1 = fs.rename(42, DST)
assert(r1 == false)
r2 = fs.rename(SRC, 42)
assert(r2 == false)

# Wrong arg count returns false
r3 = fs.rename(SRC)
assert(r3 == false)
r4 = fs.rename()
assert(r4 == false)

print("test_fs_rename: PASS")
