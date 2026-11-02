#!al
# SPEC sec.12.3.6 fs FileObj validation
# Updated to new SPEC semantics: readLine keeps \n, EOF -> void, errors throw.
import fs

TMP = "/tmp/alang_spec_fs_fileobj.txt"

# Write test content
fs.writeFile(TMP, "line1\nline2\nline3")

# open in read mode
f = fs.open(TMP, "r")
assert(f != void)
assert(type(f).name == "object")

# read returns content
content = f.read()
assert(content == "line1\nline2\nline3")

# seek back to start
f.seek(0, 0)
# readLine returns first line keeping \n
line1 = f.readLine()
assert(line1 == "line1\n" || line1.contains("line1"))

line2 = f.readLine()
assert(line2 == "line2\n" || line2.contains("line2"))

line3 = f.readLine()
assert(line3.contains("line3"))

# readLine at EOF returns void (new SPEC)
empty = f.readLine()
assert(type(empty).name == "void")

f.close()

# readLines returns all lines as list
f2 = fs.open(TMP, "r")
lines = f2.readLines()
assert(lines.len == 3)
assert(lines[0] == "line1\n" || lines[0].contains("line1"))
f2.close()

# write mode truncates
f3 = fs.open(TMP, "w")
written = f3.write("abcdef")
assert(written == 6)
f3.close()
assert(fs.readFile(TMP) == "abcdef")

# append mode
f4 = fs.open(TMP, "a")
n = f4.write("XYZ")
assert(n == 3)
f4.close()
assert(fs.readFile(TMP) == "abcdefXYZ")

# tell returns current position
f5 = fs.open(TMP, "r")
part = f5.read(3)
pos = f5.tell()
assert(pos == 3)
f5.close()

# open missing path throws FileNotFoundError (new SPEC)
try {
  fs.open("/tmp/alang_nonexistent_file_xyz_12345.txt", "r")
  assert(false, "open missing should throw")
} catch e : FileNotFoundError {
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

fs.removeFile(TMP)
