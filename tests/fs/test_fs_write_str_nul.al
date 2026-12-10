#!al
# fs str-payload writes must honor embedded U+0000. The str branches of
# writeFile/appendFile/file.write/file.writeBytes stage their length from
# the slot's strLen tail field (LangSlotStrLen), so a string with NUL bytes
# lands on disk byte-for-byte - the str|bytes signatures
# have no truncation carve-out. Repro family for reviews/issues/issue_283:
# the same C-string staging that truncated codec.encode cut these to the
# first NUL byte (strlen staging) before the length-aware native string
# staging landed.
#
# Covers the sync fwrite path, the coroutine writeFile path (payload is
# malloc+memcpy'd into the async context before the park - NUL bytes must
# survive that copy too), appendFile, and the file-object write methods.
import fs
import os
import sys

tmpBase = void
tmpBase = void

if sys.platform == "windows" {
    tmpBase = os.getEnv("TEMP")
    if tmpBase == "" {
        tmpBase = "C:\\Windows\\Temp"
    }
} else {
    tmpBase = "/tmp"
}

# --- writeFile, sync path (main coroutine): 4 bytes incl. NUL ---
# Payload stays ASCII+NUL on purpose: str writes encode codepoints as UTF-8
# (a codepoint >= U+0080 becomes a multi-byte sequence - byte-exact high
# bytes are latin-1 encode territory, see tests/codec/).
p1 = tmpBase + "/test_fs_write_str_nul_sync.bin"
payload = "A\x00B\x7f"
fs.writeFile(p1, payload)
raw = fs.readBytes(p1)
assert(raw.len == 4, %"writeFile str keeps NUL: len={raw.len} hex={raw.hex()}")
assert(raw.hex() == "4100427f", "writeFile str bytes exact")
fs.removeFile(p1)

# --- writeFile, coroutine path: the async context copy is length-aware ---
p2 = tmpBase + "/test_fs_write_str_nul_async.bin"
function AsyncWriter() {
    fs.writeFile(p2, "a\x00b\x00c")
    return "done"
}
h = co AsyncWriter()
assert(h.result == "done", "async writeFile completes")
raw = fs.readBytes(p2)
assert(raw.len == 5, %"writeFile co-path keeps NULs: len={raw.len} hex={raw.hex()}")
assert(raw.hex() == "6100620063", "writeFile co-path bytes exact")
fs.removeFile(p2)

# --- appendFile: str payload appends every byte ---
p3 = tmpBase + "/test_fs_write_str_nul_append.bin"
fs.writeFile(p3, "head\x00")
fs.appendFile(p3, "tail\x01")
raw = fs.readBytes(p3)
assert(raw.len == 10, %"appendFile str keeps NUL: len={raw.len} hex={raw.hex()}")
assert(raw.hex() == "68656164007461696c01", "appendFile str bytes exact")
fs.removeFile(p3)

# --- file object: write + writeBytes with str payloads ---
p4 = tmpBase + "/test_fs_write_str_nul_fileobj.bin"
f = fs.open(p4, "wb")
n1 = f.write("x\x00y")
n2 = f.writeBytes("z\x00")
f.close()
assert(n1 == 3, %"file.write str sent 3 bytes, got: {n1}")
assert(n2 == 2, %"file.writeBytes str sent 2 bytes, got: {n2}")
raw = fs.readBytes(p4)
assert(raw.len == 5, %"file object str writes keep NULs: len={raw.len} hex={raw.hex()}")
assert(raw.hex() == "7800797a00", "file object str bytes exact")
fs.removeFile(p4)

print("test_fs_write_str_nul: all assertions passed")
