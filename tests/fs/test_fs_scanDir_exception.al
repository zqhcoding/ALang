import fs

dir = "alang_repo"
bullet = chr(8226)
bad = dir + "/bad" + bullet + "name.txt"
badName = "bad" + bullet + "name.txt"

fs.mkDir(dir, true, true)
fs.writeFile(bad, "x")

<: %"scanning: {dir}"

# The bullet (U+2022) is not representable in the Windows ANSI codepage
# (CP936): the listing path must round-trip the name as UTF-8 instead of
# throwing std::system_error (Win32 1113) and crashing the process. The
# round-trip assert covers both directions: writeFile constructing the
# path from a UTF-8 string, and the listing converting the native name
# back to UTF-8.
entries = fs.scanDir(dir)
found = false
for e : entries {
    if e["name"] == badName {
        found = true
    }
}
assert(found)

# walk exercises the recursive listing path (same conversion family):
# root entry construction, per-child names, and the directory path.
walkFound = false
for entry : fs.walk(dir) {
    for name : entry[2] {
        if name == badName {
            walkFound = true
        }
    }
}
assert(walkFound)

fs.removeFile(bad)
fs.removeDir(dir)
<: "Test fs scan dir ok\n"
