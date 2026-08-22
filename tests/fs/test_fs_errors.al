# Test fs error paths and type/arg-count mismatches — SPEC §12.3.6
import fs

TMP = "/tmp/alang_fs_errors_test.txt"
fs.writeFile(TMP, "data")

# --- Type mismatches return safe defaults (false / 0 / empty / void) ---

# readFile with non-string returns ""
assert(fs.readFile(42) == "")
assert(fs.readFile(void) == "")
assert(fs.readFile(true) == "")

# readBytes with non-string returns empty bytes
assert(fs.readBytes(42).len == 0)
assert(fs.readBytes(void).len == 0)

# writeFile returns false on bad types
assert(fs.writeFile(42, "x") == false)
assert(fs.writeFile(TMP, 42) == false)
assert(fs.writeFile(void, "x") == false)

# exists returns false on bad types
assert(fs.exists(42) == false)
assert(fs.exists(void) == false)
assert(fs.exists(true) == false)

# remove returns false on bad types
assert(fs.remove(42) == false)
assert(fs.remove(void) == false)

# rename returns false on bad types
assert(fs.rename(42, "x") == false)
assert(fs.rename(TMP, 42) == false)

# copy returns false on bad types
assert(fs.copy(42, "x") == false)
assert(fs.copy(TMP, 42) == false)

# mkDir returns false on bad types
assert(fs.mkDir(42) == false)
assert(fs.mkDir(void) == false)

# rmDir returns false on bad types
assert(fs.rmDir(42) == false)
assert(fs.rmDir(void) == false)

# listDir returns empty list on bad types
assert(fs.listDir(42).len == 0)
assert(fs.listDir(void).len == 0)

# isDir/isFile return false on bad types
assert(fs.isDir(42) == false)
assert(fs.isFile(42) == false)

# size returns 0 (type mismatch) or -1 (missing)
assert(fs.size(42) == 0)
assert(fs.size(void) == 0)

# --- realpath throws on non-string arg (per impl) ---
try {
    fs.realpath(42)
    assert(false, "realpath should throw on non-string arg")
} catch e {
    assert(str(e).contains("string"))
}

try {
    fs.realpath(void)
    assert(false, "realpath should throw on non-string arg")
} catch e {
    assert(str(e).contains("string"))
}

# --- Wrong arg counts return safe defaults ---
assert(fs.readFile() == "")
assert(fs.readBytes().len == 0)
assert(fs.writeFile() == false)
assert(fs.exists() == false)
assert(fs.remove() == false)
assert(fs.rename() == false)
assert(fs.copy() == false)
assert(fs.mkDir() == false)
assert(fs.rmDir() == false)
assert(fs.listDir().len == 0)
assert(fs.isDir() == false)
assert(fs.isFile() == false)
assert(fs.size() == 0)

fs.remove(TMP)
print("test_fs_errors: PASS")
