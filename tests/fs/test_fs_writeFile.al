# Test fs.writeFile - SPEC 12.3.6
import fs

TMP = "/tmp/alang_fs_writefile_test.txt"

# Happy path: new file
ok = fs.writeFile(TMP, "hello")
assert(ok == true)
content = fs.readFile(TMP)
assert(content == "hello")

# Overwrite existing file
ok = fs.writeFile(TMP, "world")
assert(ok == true)
content = fs.readFile(TMP)
assert(content == "world")

# UTF-8 content
ok = fs.writeFile(TMP, "你好")
assert(ok == true)
content = fs.readFile(TMP)
assert(content == "你好")

# Empty content
ok = fs.writeFile(TMP, "")
assert(ok == true)
content = fs.readFile(TMP)
assert(content == "")
assert(fs.size(TMP) == 0)

# Multi-line content
ok = fs.writeFile(TMP, "a\nb\nc")
assert(ok == true)
content = fs.readFile(TMP)
assert(content == "a\nb\nc")

# Type mismatch: non-string path returns false
r1 = fs.writeFile(42, "x")
assert(r1 == false)
# Non-string content returns false
r2 = fs.writeFile(TMP, 42)
assert(r2 == false)
# Wrong arg count returns false
r3 = fs.writeFile(TMP)
assert(r3 == false)
r4 = fs.writeFile()
assert(r4 == false)

# Invalid path (directory does not exist) returns false
r5 = fs.writeFile("/tmp/alang_nonexistent_dir_xyz/test.txt", "x")
assert(r5 == false)

fs.remove(TMP)
print("test_fs_writeFile: PASS")
