#!al
# Guard: the os temporary-directory family. os.tmpDir() resolves the system
# scratch area deterministically (no trailing separator); os.mkTmpDir() and
# os.mkTmpFile() allocate unique entries inside it (prefix honored, no path
# separators in the prefix), the entries are usable through the fs module,
# and the removal paths round-trip. The family is the shared replacement
# for the hand-rolled TMPDIR/TEMP/TMP fallback chains.

import os
import fs
import path

# tmpDir: deterministic, existing, absolute, canonical (no trailing separator).
d1 = os.tmpDir()
d2 = os.tmpDir()
assert(type(d1).name == "str", "tmpDir must return a string, got " + type(d1).name)
assert(d1 == d2, "tmpDir must be deterministic across calls")
assert(d1.len >= 2, "tmpDir must not be empty")
assert(!d1.endsWith("/") && !d1.endsWith("\\"), "tmpDir must not carry a trailing separator: " + d1)
assert(fs.isDir(d1), "tmpDir must exist on disk")

# mkTmpDir: unique per call, inside the base, prefix honored, removal works.
td1 = os.mkTmpDir()
td2 = os.mkTmpDir()
assert(td1 != td2, "mkTmpDir must allocate unique names")
assert(fs.isDir(td1), "mkTmpDir must exist")
assert(td1.startsWith(d1 + "/") || td1.startsWith(d1 + "\\"), "mkTmpDir must live inside tmpDir")
td3 = os.mkTmpDir("guardpfx_")
assert(td3.startsWith(d1 + "/guardpfx_") || td3.startsWith(d1 + "\\guardpfx_"), "mkTmpDir prefix honored")
fs.removeTree(td1)
fs.removeTree(td2)
fs.removeTree(td3)
assert(!fs.exists(td1), "mkTmpDir removal round-trips")

# mkTmpFile: exclusive creation, unique per call, prefix honored, openable
# through the fs module, removal works.
tf1 = os.mkTmpFile()
tf2 = os.mkTmpFile()
assert(tf1 != tf2, "mkTmpFile must allocate unique names")
assert(fs.exists(tf1), "mkTmpFile must exist")
assert(tf1.startsWith(d1 + "/") || tf1.startsWith(d1 + "\\"), "mkTmpFile must live inside tmpDir")
tf3 = os.mkTmpFile("guardpfx_")
assert(tf3.startsWith(d1 + "/guardpfx_") || tf3.startsWith(d1 + "\\guardpfx_"), "mkTmpFile prefix honored")
fh = fs.open(tf1, "r")
assert(fh != void, "mkTmpFile must be openable in read mode")
fh.close()
fs.writeFile(tf2, "payload")
rb = fs.readFile(tf2)
assert(rb == "payload", "mkTmpFile entry must be writable/readable through fs")
fs.removeFile(tf1)
fs.removeFile(tf2)
fs.removeFile(tf3)
assert(!fs.exists(tf1), "mkTmpFile removal round-trips")

# prefix validation: path separators are rejected so an entry can never be
# planted outside the resolved base.
function ExpectPrefixValueError(thunk) {
    threw = false
    got = ""
    try {
        thunk()
    } catch e {
        threw = true
        got = type(e).name
    }
    assert(threw, "separator prefix must throw, got none")
    assert(got == "ValueError", "separator prefix must be ValueError, got " + got)
}
ExpectPrefixValueError(function() { return os.mkTmpDir("sub/dir") })
ExpectPrefixValueError(function() { return os.mkTmpFile("up\\..") })

# void and omitted prefixes both keep the default al_ shape.
td4 = os.mkTmpDir(void)
assert(td4.startsWith(d1 + "/al_") || td4.startsWith(d1 + "\\al_"), "void prefix keeps the default shape")
tf4 = os.mkTmpFile()
assert(tf4.startsWith(d1 + "/al_") || tf4.startsWith(d1 + "\\al_"), "omitted prefix keeps the default shape")
fs.removeTree(td4)
fs.removeFile(tf4)

# wrong prefix type stays a TypeError.
sawType = false
try {
    os.mkTmpDir(42)
} catch e {
    sawType = type(e).name == "TypeError"
}
assert(sawType, "non-string prefix must be TypeError")

print("test_os_tmpdir passed")
