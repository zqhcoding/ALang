# Test fs.copyFile - SPEC 12.3.6
# Updated to new SPEC semantics: copy returns void, errors throw typed exceptions.
import fs

SRC = "/tmp/alang_fs_copy_src.txt"
DST = "/tmp/alang_fs_copy_dst.txt"

# Happy path: copy file (returns void)
fs.writeFile(SRC, "hello")
fs.copyFile(SRC, DST)
assert(fs.exists(DST) == true)
content = fs.readFile(DST)
assert(content == "hello")
# Source remains intact
assert(fs.exists(SRC) == true)
src_content = fs.readFile(SRC)
assert(src_content == "hello")
fs.removeFile(SRC)
fs.removeFile(DST)

# Copy to overwrite destination
fs.writeFile(SRC, "first")
fs.writeFile(DST, "second")
fs.copyFile(SRC, DST)
content = fs.readFile(DST)
assert(content == "first")
fs.removeFile(SRC)
fs.removeFile(DST)

# Copy missing source throws FileNotFoundError
try {
  fs.copyFile("/tmp/alang_fs_nonexistent_copy_src.txt", DST)
  assert(false, "copyFile missing source should throw")
} catch e : FileNotFoundError {
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# Copy UTF-8 content
fs.writeFile(SRC, "你好世界")
fs.copyFile(SRC, DST)
content = fs.readFile(DST)
assert(content == "你好世界")
fs.removeFile(SRC)
fs.removeFile(DST)

# Copy binary content
fs.writeFile(SRC, "AB")
b = fs.readBytes(SRC)
assert(b.len == 2)
fs.copyFile(SRC, DST)
b2 = fs.readBytes(DST)
assert(b2.len == 2)
assert(b2[0] == 65)  # 'A'
assert(b2[1] == 66)  # 'B'
fs.removeFile(SRC)
fs.removeFile(DST)

# Type mismatch throws TypeError
try {
  fs.copyFile(42, DST)
  assert(false, "copyFile(42, ...) should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

print("test_fs_copy: PASS")
