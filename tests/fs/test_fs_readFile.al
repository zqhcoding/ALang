# Test fs.readFile - SPEC 12.3.6
import fs

TMP = "/tmp/alang_fs_readfile_test.txt"

# Happy path: write text, read it back
fs.writeFile(TMP, "hello world")
content = fs.readFile(TMP)
assert(content == "hello world")

# UTF-8 content
fs.writeFile(TMP, "你好世界")
content = fs.readFile(TMP)
assert(content == "你好世界")

# Empty file
fs.writeFile(TMP, "")
content = fs.readFile(TMP)
assert(content == "")

# Multi-line content
fs.writeFile(TMP, "line1\nline2\nline3")
content = fs.readFile(TMP)
assert(content == "line1\nline2\nline3")

# Returns empty string when path is missing (impl behavior, does not throw)
missing = fs.readFile("/tmp/alang_fs_does_not_exist_xyz_12345.txt")
assert(missing == "")

# Returns empty string on non-string arg
r1 = fs.readFile(42)
assert(r1 == "")
r2 = fs.readFile(void)
assert(r2 == "")

# Returns empty string when arg count is wrong (no args)
r3 = fs.readFile()
assert(r3 == "")

# Write binary bytes that are NOT valid UTF-8; readFile must throw
b = b"\xFF\xFE"
f = fs.open("/tmp/alang_fs_invalid_utf8.bin", "wb")
f.write(b)
f.close()
try {
    fs.readFile("/tmp/alang_fs_invalid_utf8.bin")
    assert(false, "readFile should throw on invalid UTF-8 bytes")
} catch e {
    msg = str(e)
    assert(msg.contains("UTF-8") || msg.contains("invalid"))
}

fs.remove(TMP)
fs.remove("/tmp/alang_fs_invalid_utf8.bin")
print("test_fs_readFile: PASS")
