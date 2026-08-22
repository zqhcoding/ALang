# Test fs.readBytes — SPEC §12.3.6
import fs

TMP = "/tmp/alang_fs_readbytes_test.txt"

# Happy path: ASCII content
fs.writeFile(TMP, "hello")
b = fs.readBytes(TMP)
assert(b.len == 5)
# Subscript returns int (byte value)
assert(b[0] == 104)  # 'h'
assert(b[4] == 111)  # 'o'

# UTF-8 content: bytes count > char count
fs.writeFile(TMP, "你好")  # each char is 3 bytes in UTF-8
b2 = fs.readBytes(TMP)
assert(b2.len == 6)
# First byte of 你 is 0xE4
assert(b2[0] == 0xE4)

# Empty file
fs.writeFile(TMP, "")
b3 = fs.readBytes(TMP)
assert(b3.len == 0)

# .decode() returns the UTF-8 string
b4 = fs.readBytes(TMP)  # empty
# read non-empty for decode test
fs.writeFile(TMP, "abc")
b5 = fs.readBytes(TMP)
assert(b5.decode() == "abc")

# .hex() returns hex string
fs.writeFile(TMP, "AB")
b6 = fs.readBytes(TMP)
# 'A' = 0x41, 'B' = 0x42
assert(b6.hex() == "4142")

# Missing path: impl returns empty bytes (len 0)
b7 = fs.readBytes("/tmp/alang_fs_does_not_exist_xyz_12345.txt")
assert(b7.len == 0)

# Non-string arg returns empty bytes
assert(fs.readBytes(42).len == 0)
assert(fs.readBytes(void).len == 0)
assert(fs.readBytes().len == 0)

fs.remove(TMP)
print("test_fs_readBytes: PASS")
