# SPEC sec.12.3.6: FileObj methods - read from current position, write accepts bytes, readLine keeps \n
import fs
import sys
import os

if sys.platform == "windows" {
  tmpBase = os.getEnv("TEMP")
  if tmpBase == "" { tmpBase = "C:\\Windows\\Temp" }
  readMode = "rb"
} else {
  tmpBase = "/tmp"
  readMode = "r"
}

# Test 1: f.read() without args reads from CURRENT position to EOF (fix bug: was resetting to 0)
fs.writeFile(tmpBase + "/test_fo_read.txt", "hello world")
f = fs.open(tmpBase + "/test_fo_read.txt", readMode)
chunk = f.read(5)        # read 5 bytes -> "hello"
assert(chunk == "hello", "first read should be 'hello', got: " + chunk)
assert(f.tell() == 5, "position should be 5 after read(5)")
rest = f.read()          # read from position 5 to EOF -> " world"
assert(rest == " world", "rest should be ' world', got: " + rest)
assert(f.tell() == 11, "position should be 11 after read()")
empty = f.read()         # at EOF, returns ""
assert(empty == "", "read at EOF should return empty string")
f.close()
fs.removeFile(tmpBase + "/test_fo_read.txt")

# Test 2: f.read(0) throws ValueError (size <= 0)
fs.writeFile(tmpBase + "/test_fo_read0.txt", "hello")
f = fs.open(tmpBase + "/test_fo_read0.txt", readMode)
try {
  f.read(0)
  assert(false, "read(0) should throw ValueError")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + type(e).name)
}
f.close()
fs.removeFile(tmpBase + "/test_fo_read0.txt")

# Test 3: f.read(-1) throws ValueError (negative size)
fs.writeFile(tmpBase + "/test_fo_readneg.txt", "hello")
f = fs.open(tmpBase + "/test_fo_readneg.txt", readMode)
try {
  f.read(-1)
  assert(false, "read(-1) should throw ValueError")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + type(e).name)
}
f.close()
fs.removeFile(tmpBase + "/test_fo_readneg.txt")

# Test 4: f.readLine() keeps trailing \n by default (fix bug: was stripping)
fs.writeFile(tmpBase + "/test_fo_readline.txt", "line1\nline2\nline3")
f = fs.open(tmpBase + "/test_fo_readline.txt", readMode)
line1 = f.readLine()
assert(line1 == "line1\n", "readLine should keep \\n, got: " + line1)
line2 = f.readLine()
assert(line2 == "line2\n", "second readLine, got: " + line2)
line3 = f.readLine()
assert(line3 == "line3", "third readLine (no \\n), got: " + line3)
eof = f.readLine()
assert(type(eof).name == "void", "readLine at EOF should return void")
f.close()
fs.removeFile(tmpBase + "/test_fo_readline.txt")

# Test 5: f.readLine(keepNewline=false) strips trailing \n
fs.writeFile(tmpBase + "/test_fo_readline_strip.txt", "line1\nline2\n")
f = fs.open(tmpBase + "/test_fo_readline_strip.txt", readMode)
stripped = f.readLine(keepNewline=false)
assert(stripped == "line1", "stripped line should not have \\n, got: " + stripped)
f.close()
fs.removeFile(tmpBase + "/test_fo_readline_strip.txt")

# Test 6: f.readLines() keeps \n by default
fs.writeFile(tmpBase + "/test_fo_readlines.txt", "a\nb\nc\n")
f = fs.open(tmpBase + "/test_fo_readlines.txt", readMode)
lines = f.readLines()
assert(lines.len == 3, "should have 3 lines")
assert(lines[0] == "a\n", "first line should keep \\n, got: " + lines[0])
assert(lines[1] == "b\n")
assert(lines[2] == "c\n")
f.close()
fs.removeFile(tmpBase + "/test_fo_readlines.txt")

# Test 7: f.seek returns new position; bad whence throws ValueError
fs.writeFile(tmpBase + "/test_fo_seek.txt", "0123456789")
f = fs.open(tmpBase + "/test_fo_seek.txt", readMode)
pos = f.seek(5)
assert(pos == 5, "seek should return new position")
assert(f.tell() == 5)
pos = f.seek(2, 1)  # SEEK_CUR from 5
assert(pos == 7, "seek(2,1) should be at 7")
pos = f.seek(0, 2)  # SEEK_END
assert(pos == 10, "seek(0,2) should be at end (10)")
try {
  f.seek(0, 99)  # invalid whence
  assert(false, "seek with bad whence should throw ValueError")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + type(e).name)
}
f.close()
fs.removeFile(tmpBase + "/test_fo_seek.txt")

# Test 8: binary mode - read returns bytes, write accepts bytes
fs.writeBytes(tmpBase + "/test_fo_binary.bin", b"\x00\xFF\x42")
b = fs.open(tmpBase + "/test_fo_binary.bin", "rb")
raw = b.read()
assert(type(raw).name == "bytes", "binary read should return bytes")
assert(raw.len == 3)
assert(raw[1] == 255)
b.close()

# write in binary mode
b = fs.open(tmpBase + "/test_fo_write_bin.bin", "wb")
n = b.writeBytes(b"\x01\x02\xFF")
assert(n == 3, "writeBytes should return 3 bytes written")
b.close()
raw = fs.readBytes(tmpBase + "/test_fo_write_bin.bin")
assert(raw.len == 3)
assert(raw[2] == 255)
fs.removeFile(tmpBase + "/test_fo_binary.bin")
fs.removeFile(tmpBase + "/test_fo_write_bin.bin")

print("test_fileobj_behavior: all tests passed")
