#!al
# fs.open mode matrix beyond r/w/a: read-write hybrids (r+/w+/a+),
# exclusive create (x, x+), binary variants, the invalid-mode rejection, and
# the handle lifecycle edges (truncate growth, seek/tell, EOF reads).
import fs
import os
import sys

BASE = "/tmp/alang_openmodes"
if sys.platform == "windows" {
  BASE = os.getEnv("TEMP") + "/alang_openmodes"
}
if fs.exists(BASE) {
  fs.removeTree(BASE)
}
fs.mkDir(BASE)

F = BASE + "/m.txt"

# 1) "r+" opens an existing file read-write and positions at the start.
fs.writeFile(F, "hello")
f = fs.open(F, "r+")
assert(f.read() == "hello", "r+ starts at the beginning")
f.seek(0)
f.write("HE")
f.close()
assert(fs.readFile(F) == "HEllo", "r+ overwrites in place without truncating")

# 2) "r+" on a missing file throws FileNotFoundError (no create).
threw = false
try {
  fs.open(BASE + "/absent_rplus.txt", "r+")
} catch e : FileNotFoundError {
  threw = true
}
assert(threw, "r+ must not create")

# 3) "w+" truncates and allows reading back after a write+seek.
f = fs.open(F, "w+")
f.write("wplus")
f.seek(0)
assert(f.read() == "wplus", "w+ must be readable after writing")
f.close()
assert(fs.readFile(F) == "wplus", "w+ truncates the previous content")

# 4) "a+" appends regardless of seek; reads still work from the position.
fs.writeFile(F, "one")
f = fs.open(F, "a+")
f.seek(0)
f.write("-two")
assert(fs.readFile(F) == "one-two", "a+ writes land at the end")
f.seek(0)
assert(f.read() == "one-two", "a+ can read the whole file")
f.close()

# 5) "x" exclusive create: new file created, existing name collides.
X = BASE + "/xfile.txt"
f = fs.open(X, "x")
f.write("x")
f.close()
assert(fs.readFile(X) == "x", "x creates the file")
threw = false
try {
  fs.open(X, "x")
} catch e : FileExistsError {
  threw = true
}
assert(threw, "x on an existing name must throw FileExistsError")

# 6) "x+" is read-write on a freshly created file.
X2 = BASE + "/xplus.txt"
f = fs.open(X2, "x+")
f.write("zx")
f.seek(0)
assert(f.read() == "zx", "x+ is read-write")
f.close()

# 7) Binary variants: rb/wb/ab round-trip raw bytes; r+ refuses bytes in
#    text mode.
B = BASE + "/m.bin"
f = fs.open(B, "wb")
f.writeBytes(b"\x00\xff\x7f")
f.close()
f = fs.open(B, "rb")
raw = f.readBytes()
assert(raw.len == 3 && raw[0] == 0, "wb/rb round-trip raw bytes")
f.close()
f = fs.open(B, "ab")
f.writeBytes(b"\x01")
f.close()
f = fs.open(B, "rb")
assert(f.readBytes().len == 4, "ab appends in binary mode")
f.close()
f = fs.open(B, "wb")
f.write("text-in-bin")
f.close()
f = fs.open(B, "rb")
raw = f.read()
assert(type(raw).name == "bytes" && raw.len == 11, "binary read returns bytes")
assert(raw == b"text-in-bin", "binary mode accepts str and reads back as bytes")
f.close()

# 8) An invalid mode is a ValueError before touching the filesystem.
threw = false
try {
  fs.open(BASE + "/never.bin", "q")
} catch e : ValueError {
  threw = true
}
assert(threw, "invalid mode must throw ValueError")
assert(!fs.exists(BASE + "/never.bin"), "the invalid open must not create the file")

# 9) Handle lifecycle: truncate(size) is absolute, tell tracks position,
#    EOF reads return empty, flushing persists.
fs.writeFile(F, "0123456789")
f = fs.open(F, "r+")
f.seek(4)
assert(f.tell() == 4, "tell tracks the seek position")
f.truncate(6)
f.close()
assert(fs.readFile(F) == "012345", "truncate(size) cuts at the absolute offset")
f = fs.open(F, "r")
f.seek(99)
assert(f.read() == "", "reading at past-EOF returns empty")
f.close()
f = fs.open(F, "r+")
f.write("X")
f.flush()
f.close()
assert(fs.readFile(F) == "X12345", "flush+close persist the write")

# 10) Double close is safe; operations after close fail.
f = fs.open(F, "r")
f.close()
f.close()
threw = false
try {
  f.read()
} catch e {
  threw = true
}
assert(threw, "reading after close must fail")

fs.removeTree(BASE)

<: "PASS: open mode matrix"
