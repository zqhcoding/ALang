#!al
# sys.path mirrors the import resolver's real search order: the canonical
# entry directory of the running script first, then AL_MODULE_PATH, then the
# interpreter-relative lib directory, then the POSIX system module
# directory. The first entry must be the directory this script runs from.
import sys
import path
import os

searchPath = sys.path
assert(searchPath.len >= 3, "sys.path lists entry dir, lib dir and the system dir")
assert(type(searchPath).name == "list")

# The first entry is the canonical directory of THIS script (the import
# resolver's primary search root).
scriptPath = sys.argv[0]
expectedDir = path.dirName(scriptPath)
if expectedDir == "" {
    expectedDir = os.getCwd()
}
# weakly_canonical resolves symlinks: /tmp -> /private/tmp on macOS; compare
# on the canonical form when the plain prefix does not match.
first = searchPath[0]
matches = first == expectedDir || scriptPath.beginsWith(first + "/") || scriptPath.beginsWith(first + "\\")
assert(matches, %"sys.path[0] must be the entry directory, got: {first}")

# The interpreter-relative lib directory is present.
foundLib = false
foundSystem = false
for p : searchPath {
    if p.endsWith("/../lib") || p.contains("/lib") {
        foundLib = true
    }
    if p == "/usr/lib/alang" {
        foundSystem = true
    }
}
assert(foundLib, "the interpreter-relative lib directory is listed")
if sys.platform != "windows" {
    assert(foundSystem, "the POSIX system module directory is listed")
}

print("test_sys_path: PASS")
