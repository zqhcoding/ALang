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

# BOM: a leading UTF-8 BOM (EF BB BF) is stripped per SPEC 12.3.6
fs.writeBytes(TMP, b"\xEF\xBB\xBFhello bom")
bomContent = fs.readFile(TMP)
assert(bomContent == "hello bom", "readFile must strip the UTF-8 BOM, got: " + bomContent)

# Empty file
fs.writeFile(TMP, "")
content = fs.readFile(TMP)
assert(content == "")

# Multi-line content
fs.writeFile(TMP, "line1\nline2\nline3")
content = fs.readFile(TMP)
assert(content == "line1\nline2\nline3")

# Missing path throws FileNotFoundError (new SPEC)
try {
  fs.readFile("/tmp/alang_fs_does_not_exist_xyz_12345.txt")
  assert(false, "readFile missing should throw")
} catch e : FileNotFoundError {
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# Non-string arg throws TypeError
try {
  fs.readFile(42)
  assert(false)
} catch e : TypeError {
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Write binary bytes that are NOT valid UTF-8; readFile must throw ValueError
b = b"\xFF\xFE"
f = fs.open("/tmp/alang_fs_invalid_utf8.bin", "wb")
f.write(b)
f.close()
try {
    fs.readFile("/tmp/alang_fs_invalid_utf8.bin")
    assert(false, "readFile should throw on invalid UTF-8 bytes")
} catch e : ValueError {
    assert(e.position == 0, "position should point at first invalid byte")
} catch e {
    assert(false, "should throw ValueError, got: " + type(e).name)
}

fs.removeFile(TMP)
fs.removeFile("/tmp/alang_fs_invalid_utf8.bin")
print("test_fs_readFile: PASS")
