# Test fs.copy - SPEC 12.3.6
import fs

SRC = "/tmp/alang_fs_copy_src.txt"
DST = "/tmp/alang_fs_copy_dst.txt"

# Happy path: copy file
fs.writeFile(SRC, "hello")
ok = fs.copy(SRC, DST)
assert(ok == true)
assert(fs.exists(DST) == true)
content = fs.readFile(DST)
assert(content == "hello")
# Source remains intact
assert(fs.exists(SRC) == true)
src_content = fs.readFile(SRC)
assert(src_content == "hello")
fs.remove(SRC)
fs.remove(DST)

# Copy to overwrite destination
fs.writeFile(SRC, "first")
fs.writeFile(DST, "second")
ok = fs.copy(SRC, DST)
assert(ok == true)
content = fs.readFile(DST)
assert(content == "first")
fs.remove(SRC)
fs.remove(DST)

# Copy missing source returns false
ok = fs.copy("/tmp/alang_fs_nonexistent_copy_src.txt", DST)
assert(ok == false)

# Copy UTF-8 content
fs.writeFile(SRC, "你好世界")
ok = fs.copy(SRC, DST)
assert(ok == true)
content = fs.readFile(DST)
assert(content == "你好世界")
fs.remove(SRC)
fs.remove(DST)

# Copy binary content
fs.writeFile(SRC, "AB")
b = fs.readBytes(SRC)
assert(b.len == 2)
ok = fs.copy(SRC, DST)
assert(ok == true)
b2 = fs.readBytes(DST)
assert(b2.len == 2)
assert(b2[0] == 65)  # 'A'
assert(b2[1] == 66)  # 'B'
fs.remove(SRC)
fs.remove(DST)

# Type mismatch returns false
r1 = fs.copy(42, DST)
assert(r1 == false)
r2 = fs.copy(SRC, 42)
assert(r2 == false)

# Wrong arg count returns false
r3 = fs.copy(SRC)
assert(r3 == false)
r4 = fs.copy()
assert(r4 == false)

print("test_fs_copy: PASS")
