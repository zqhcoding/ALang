# Test fs.open + FileObj methods - SPEC sec.12.3.6
# Updated to new SPEC semantics: readLine keeps \n, EOF -> void, errors throw.
import fs
import sys
import os

if sys.platform == "windows" {
  tmpBase = os.getEnv("TEMP")
  if tmpBase == "" { tmpBase = "C:\\Windows\\Temp" }
} else {
  tmpBase = "/tmp"
}
TMP = tmpBase + "/alang_fs_fileobj_test.txt"

# --- open in write mode, write content ---
fs.writeFile(TMP, "line1\nline2\nline3")
f = fs.open(TMP, "r")
assert(type(f).name == "object")

# --- read all content (no size arg): from current position to EOF ---
content = f.read()
assert(content == "line1\nline2\nline3")

# --- read at EOF returns "" ---
assert(f.read() == "")

# --- readLine after seeking to start keeps \n by default ---
f.seek(0, 0)
line = f.readLine()
assert(line == "line1\n", "readLine should keep \\n, got: [" + line + "]")

line2 = f.readLine()
assert(line2 == "line2\n")

line3 = f.readLine()
assert(line3 == "line3", "last line has no trailing newline")

# --- readLine at EOF returns void ---
empty_line = f.readLine()
assert(type(empty_line).name == "void", "readLine at EOF should be void")

f.close()

# --- readLines returns list of all lines keeping \n ---
f2 = fs.open(TMP, "r")
lines = f2.readLines()
assert(lines.len == 3)
assert(lines[0] == "line1\n")
assert(lines[1] == "line2\n")
assert(lines[2] == "line3")
f2.close()

# --- read with size argument ---
# Use binary mode so tell()/seek() byte offsets are exact on all platforms
# (Windows text-mode ftell is unreliable due to \r\n translation).
if sys.platform == "windows" {
  readMode = "rb"
  writeMode = "wb"
} else {
  readMode = "r"
  writeMode = "w"
}
f3 = fs.open(TMP, readMode)
part = f3.read(5)
assert(part == "line1")
pos = f3.tell()
assert(pos == 5)
f3.seek(6, 0)
part2 = f3.read(5)
assert(part2 == "line2")
# size <= 0 throws ValueError
try {
  f3.read(0)
  assert(false, "read(0) should throw ValueError")
} catch e : ValueError {
} catch e {
  assert(false, "read(0) should throw ValueError, got: " + type(e).name)
}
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

# --- seek with whence=1 (current) and whence=2 (end); seek returns new pos ---
f4 = fs.open(TMP, "r")
end_pos = f4.seek(0, 2)
assert(end_pos == 9, "seek(0,2) returns end position")
assert(f4.read() == "")
back_pos = f4.seek(-3, 1)
assert(back_pos == 6)
last3 = f4.read(3)
assert(last3 == "XYZ")
# invalid whence throws ValueError
try {
  f4.seek(0, 99)
  assert(false, "seek bad whence should throw")
} catch e : ValueError {
} catch e {
  assert(false, "seek bad whence should throw ValueError, got: " + type(e).name)
}
f4.close()

# --- write type mismatch throws TypeError ---
f5 = fs.open(TMP, "w")
try {
  f5.write(42)
  assert(false, "write(42) should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "write(42) should throw TypeError, got: " + type(e).name)
}
f5.close()

# --- open missing path throws FileNotFoundError ---
try {
  fs.open("/tmp/alang_fs_does_not_exist_xyz_12345.txt", "r")
  assert(false, "open missing should throw")
} catch e : FileNotFoundError {
} catch e {
  assert(false, "open missing should throw FileNotFoundError, got: " + type(e).name)
}

# --- open with non-string arg throws TypeError ---
try {
  fs.open(42, "r")
  assert(false, "open(42) should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "open(42) should throw TypeError, got: " + type(e).name)
}

# --- operations on closed file throw OSError ---
f6 = fs.open(TMP, "r")
f6.close()
try {
  f6.read()
  assert(false, "read after close should throw OSError")
} catch e : OSError {
} catch e {
  assert(false, "read after close should throw OSError, got: " + type(e).name)
}
# close is idempotent
f6.close()
f6.close()

fs.removeFile(TMP)
print("test_fs_open_fileobj: PASS")
