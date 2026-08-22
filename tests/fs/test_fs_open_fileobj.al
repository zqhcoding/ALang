# Test fs.open + FileObj methods — SPEC §12.3.6
import fs

TMP = "/tmp/alang_fs_fileobj_test.txt"

# --- open in write mode, write content ---
fs.writeFile(TMP, "line1\nline2\nline3")
f = fs.open(TMP, "r")
assert(type(f).name == "object")

# --- read all content (no size arg) ---
content = f.read()
assert(content == "line1\nline2\nline3")

# --- readLine after seeking to start ---
f.seek(0, 0)
line = f.readLine()
assert(line == "line1")

# --- readLine next ---
line2 = f.readLine()
assert(line2 == "line2")

# --- readLine next ---
line3 = f.readLine()
assert(line3 == "line3")

# --- readLine at EOF returns empty string ---
empty_line = f.readLine()
assert(empty_line == "")

f.close()

# --- readLines returns list of all lines ---
f2 = fs.open(TMP, "r")
lines = f2.readLines()
assert(lines.len == 3)
assert(lines[0] == "line1")
assert(lines[1] == "line2")
assert(lines[2] == "line3")
f2.close()

# --- read with size argument ---
f3 = fs.open(TMP, "r")
# Read first 5 bytes ("line1")
part = f3.read(5)
assert(part == "line1")
# Tell should be at 5
pos = f3.tell()
assert(pos == 5)
# Seek forward to byte 6 (skip \n) and read next 5 bytes ("line2")
f3.seek(6, 0)
part2 = f3.read(5)
assert(part2 == "line2")
f3.close()

# --- write mode (w) creates/truncates ---
f_w = fs.open(TMP, "w")
written = f_w.write("abcdef")
assert(written == 6)
f_w.close()
w_content = fs.readFile(TMP)
assert(w_content == "abcdef")

# --- append mode (a) ---
f_a = fs.open(TMP, "a")
n = f_a.write("XYZ")
assert(n == 3)
f_a.close()
a_content = fs.readFile(TMP)
assert(a_content == "abcdefXYZ")

# --- seek with whence=1 (current) and whence=2 (end) ---
f4 = fs.open(TMP, "r")
# Seek to end using SEEK_END (2)
f4.seek(0, 2)
# Tell should be at end position (9 bytes total)
end_pos = f4.tell()
assert(end_pos == 9)
# Read at end returns empty
assert(f4.read(1) == "")
# Seek back using SEEK_CUR (1) negative offset
f4.seek(-3, 1)
last3 = f4.read(3)
assert(last3 == "XYZ")
f4.close()

# --- write returns 0 on type mismatch ---
f5 = fs.open(TMP, "w")
assert(f5.write(42) == 0)
assert(f5.write(void) == 0)
f5.close()

# --- open missing path returns void ---
missing = fs.open("/tmp/alang_fs_does_not_exist_xyz_12345.txt", "r")
assert(missing == void)

# --- open with wrong arg count returns void ---
assert(fs.open(TMP) == void)
assert(fs.open() == void)

# --- open with non-string arg returns void ---
assert(fs.open(42, "r") == void)
assert(fs.open(TMP, 42) == void)

# --- operations on closed file: read returns "", write returns 0, seek/tell return -1 ---
f6 = fs.open(TMP, "r")
f6.close()
assert(f6.read() == "")
assert(f6.read(10) == "")
assert(f6.readLine() == "")
assert(f6.readLines().len == 0)
assert(f6.write("x") == 0)
assert(f6.tell() == -1)
assert(f6.seek(0, 0) == -1)

fs.remove(TMP)
print("test_fs_open_fileobj: PASS")
