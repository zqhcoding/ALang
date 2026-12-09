#!al
# Write-family edge scenarios beyond the symlink contract: create/overwrite
# semantics, empty payloads, missing parents (no partial artifacts), wrong
# payload types (a failed call must not truncate the target), appending to a
# directory, and bytes content round-trips.
import fs
import os
import sys

BASE = "/tmp/alang_writefam"
if sys.platform == "windows" {
  BASE = os.getEnv("TEMP") + "/alang_writefam"
}
if fs.exists(BASE) {
  fs.removeTree(BASE)
}
fs.mkDir(BASE)

# 1) writeFile: create, overwrite (truncate), empty payload.
fs.writeFile(BASE + "/w.txt", "v1")
assert(fs.readFile(BASE + "/w.txt") == "v1")
fs.writeFile(BASE + "/w.txt", "v2-longer")
assert(fs.readFile(BASE + "/w.txt") == "v2-longer", "overwrite must truncate first")
fs.writeFile(BASE + "/w.txt", "")
assert(fs.readFile(BASE + "/w.txt") == "" && fs.size(BASE + "/w.txt") == 0, "empty content is valid")

# 2) writeFile into a missing parent fails and creates nothing.
threw = false
try {
  fs.writeFile(BASE + "/nope/deeper/x.txt", "x")
} catch e : FileNotFoundError {
  threw = true
}
assert(threw, "missing parent must throw FileNotFoundError")
assert(!fs.exists(BASE + "/nope"), "the failed write must not create the parent chain")

# 3) writeBytes: bytes round-trip, str payload rejected without touching the
#    target, empty bytes valid.
fs.writeBytes(BASE + "/b.bin", b"\x00\xff\x10")
raw = fs.readBytes(BASE + "/b.bin")
assert(raw.len == 3 && raw[0] == 0 && raw[1] == 255, "bytes round-trip must be exact")
fs.writeFile(BASE + "/keep.txt", "original")
threw = false
try {
  fs.writeBytes(BASE + "/keep.txt", "str-not-bytes")
} catch e : TypeError {
  threw = true
}
assert(threw, "writeBytes(str) must throw TypeError")
assert(fs.readFile(BASE + "/keep.txt") == "original", "the failed writeBytes must not truncate the target")
fs.writeBytes(BASE + "/b.bin", b"")
assert(fs.size(BASE + "/b.bin") == 0, "empty bytes truncate the target")

# 4) appendFile: create-if-absent, append to existing, reject a directory.
fs.appendFile(BASE + "/app.txt", "a")
fs.appendFile(BASE + "/app.txt", "b")
assert(fs.readFile(BASE + "/app.txt") == "ab", "append accumulates")
fs.mkDir(BASE + "/dir")
threw = false
try {
  fs.appendFile(BASE + "/dir", "x")
} catch e {
  # POSIX pins the class (OSError/IsADirectoryError); the Windows error
  # mapping for directory opens differs - the contract is failure itself.
  threw = sys.platform == "windows" || type(e).name == "OSError" || type(e).name == "IsADirectoryError"
}
assert(threw, "appending to a directory must fail")

# 5) Bytes content through writeFile matches writeBytes.
fs.writeFile(BASE + "/wb.bin", b"\x01\x02")
raw = fs.readBytes(BASE + "/wb.bin")
assert(raw.len == 2 && raw[0] == 1, "writeFile accepts bytes like writeBytes")

fs.removeTree(BASE)

<: "PASS: write family edges"
