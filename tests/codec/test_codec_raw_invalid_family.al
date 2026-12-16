#!al
# Guard: the codec encoding family matches the VM decoder and emits
# replacement characters in the TARGET encoding. UTF-8 decode rejects the
# sequences the VM rejects (F5-F7 heads, overlong C0/C1), encoders fed raw
# invalid bytes (readRaw product) write the target encoding's U+FFFD form
# instead of leaking UTF-8 replacement bytes, and the latin-1 encoder marks
# each invalid byte instead of swallowing continuation bytes.
import codec
import fs
import os
import path
import sys
import time

failures = ""

# Arm 1: decode rejects VM-invalid UTF-8 shapes.
d = codec.decode(b"\xf5\x80\x80\x80", "utf-8")
if d.len != 4 {
    failures += "F5-F7 heads passed through as one sequence; got " + str(d.len) + " units; "
}
d = codec.decode(b"\xc0\x80", "utf-8")
if d.len != 2 {
    failures += "overlong C0 80 passed through; got " + str(d.len) + " units; "
}
d = codec.decode(b"abc", "utf-8")
if d != "abc" {
    failures += "ascii decode broke; "
}

# Arms 2-3 run a child that feeds raw invalid bytes to the encoders; the
# child writes each encoded form to a file and the parent checks the bytes.
SCRATCH = path.dirName(fs.realpath(sys.argv[0])) + "/codec_raw_" + str(time.timeNs())
fs.mkDir(SCRATCH)
CHILD = SCRATCH + "/child.al"
fs.writeFile(CHILD, "import codec\nimport fs\nimport path\nimport sys\ndir = path.dirName(sys.argv[0])\ns = readRaw(4)\nfs.writeBytes(dir + \"/u16.bin\", codec.encode(s, \"utf-16le\"))\nfs.writeBytes(dir + \"/gb.bin\", codec.encode(s, \"gb18030\"))\nfs.writeBytes(dir + \"/l1.bin\", codec.encode(s, \"latin-1\"))\n")

# One invalid F5 head and three stray continuation bytes.
encoder = os.spawn([sys.executable, CHILD])
encoder.writeBytes(b"\xf5\x80\x80\x80")
encoder.closeStdin()
rc = encoder.wait()
if rc != 0 {
    failures += "encoder child failed rc=" + str(rc) + "; "
} else {
    u16 = fs.readBytes(SCRATCH + "/u16.bin")
    # 4 replacement units, little-endian fdff, NOT the UTF-8 efbfbd leak.
    if u16.hex() != "fdfffdfffdfffdff" {
        failures += "utf-16le output did not carry U+FFFD units; got: " + u16.hex() + "; "
    }
    gb = fs.readBytes(SCRATCH + "/gb.bin")
    # 4 x GB18030(84 31 a4 37), not efbfbd repeats.
    if gb.hex() != "8431a4378431a4378431a4378431a437" {
        failures += "gb18030 output did not carry GB18030 U+FFFD forms; got: " + gb.hex() + "; "
    }
    l1 = fs.readBytes(SCRATCH + "/l1.bin")
    # One '?' per invalid byte.
    if l1.hex() != "3f3f3f3f" {
        failures += "latin-1 output did not mark each invalid byte; got: " + l1.hex() + "; "
    }
}

fs.removeTree(SCRATCH)

assert(failures == "", failures)
<: "test_codec_raw_invalid_family: PASS"
