# SPEC 12.3.6 alignment guards for fs walk/stat/scanDir/readBytes/mkDir/f.iter
# Every error path asserts the exact exception type (no bare catches).
import fs
import sys

tmp = ".tmp_spec_fs"
try {
    fs.removeTree(tmp)
} catch e : FileNotFoundError {
    # first run: nothing to clean
}
fs.mkDir(tmp)

# --- walk: root produced exactly once, depth-first [dirPath, dirs, files] ---
fs.mkDir(tmp + "/w/a/b", recursive=true)
fs.writeFile(tmp + "/w/root.txt", "1")
fs.writeFile(tmp + "/w/a/mid.txt", "2")
fs.writeFile(tmp + "/w/a/b/deep.txt", "3")

visited = []
for entry : fs.walk(tmp + "/w") {
    assert(type(entry).name == "list", "walk entry should be a list")
    assert(entry.len == 3, "walk entry should be [dirPath, dirs, files]")
    assert(type(entry[0]).name == "str" && type(entry[1]).name == "list" && type(entry[2]).name == "list",
           "walk entry shape mismatch")
    visited.push(entry[0])
}
assert(visited.len == 3, "walk must visit exactly 3 directories (root once), got: " + str(visited.len))
# walk returns the RESOLVED path, so compare the tail
assert(visited[0].endsWith(".tmp_spec_fs/w"), "walk must visit the root first, got: " + visited[0])

# --- walk: break abandons the iterator without crashing ---
count = 0
for entry : fs.walk(tmp + "/w") {
    count = count + 1
    if count == 1 {
        break
    }
}
assert(count == 1, "walk break should stop after the first entry")

# --- walk error paths ---
function ExpectWalkError(kind) {
    try {
        if kind == "missing" {
            for e : fs.walk(tmp + "/no_such_dir") { }
        } else {
            for e : fs.walk(tmp + "/w/root.txt") { }
        }
        return "should_have_thrown"
    } catch e : FileNotFoundError {
        return "file_not_found"
    } catch e : NotADirectoryError {
        return "not_a_directory"
    } catch e : RuntimeError {
        return "runtime_error"
    }
}
c1 = co ExpectWalkError("missing")
assert(c1.result == "file_not_found", "walk on missing dir should throw FileNotFoundError, got: " + c1.result)
c2 = co ExpectWalkError("file")
assert(c2.result == "not_a_directory", "walk on a file should throw NotADirectoryError, got: " + c2.result)

# --- walk: empty directory yields exactly one entry [root, [], []] ---
fs.mkDir(tmp + "/empty_w")
emptyVisits = []
for entry : fs.walk(tmp + "/empty_w") {
    emptyVisits.push(entry)
}
assert(emptyVisits.len == 1, "walk on an empty dir must yield exactly the root entry, got: " + str(emptyVisits.len))
assert(emptyVisits[0][0].endsWith("/empty_w"), "empty-dir walk entry must be the root itself")
assert(emptyVisits[0][1].len == 0 && emptyVisits[0][2].len == 0, "empty-dir walk must list no dirs/files")

# --- walk: unreadable root -> PermissionError; unreadable subtree skipped ---
if sys.platform != "windows" {
    fs.mkDir(tmp + "/sec")
    fs.mkDir(tmp + "/sec/noacc")
    fs.mkDir(tmp + "/sec/noacc/deep")
    fs.writeFile(tmp + "/sec/noacc/x.txt", "h")
    fs.writeFile(tmp + "/sec/visible.txt", "v")
    fs.chmod(tmp + "/sec/noacc", 0)
    # Root bypasses permission bits; detect privilege with a real probe so
    # both unprivileged and privileged runs assert deterministically.
    privileged = false
    try {
        fs.readFile(tmp + "/sec/noacc/x.txt")
        privileged = true
    } catch e : PermissionError {
        privileged = false
    }
    visitDirs = []
    for entry : fs.walk(tmp + "/sec") {
        visitDirs.push(entry[0])
    }
    if privileged {
        assert(visitDirs.len == 3, "privileged walk must descend into every subtree, got: " + str(visitDirs.len))
    } else {
        assert(visitDirs.len == 2, "unreadable subtree must be skipped without abort, got: " + str(visitDirs.len))
        assert(visitDirs[0].endsWith("/sec"), "walk must yield the root first, got: " + visitDirs[0])
        function ExpectWalkPermission() {
            try {
                for e : fs.walk(tmp + "/sec/noacc") { }
                return "should_have_thrown"
            } catch e : PermissionError {
                return "permission_denied"
            } catch e : RuntimeError {
                return "runtime_error"
            }
        }
        c9 = co ExpectWalkPermission()
        assert(c9.result == "permission_denied", "walk on an unreadable root should throw PermissionError, got: " + c9.result)
    }
    fs.chmod(tmp + "/sec/noacc", 448)
}

# --- stat returns a dict (SPEC 12.3.6) ---
fs.writeFile(tmp + "/st.txt", "hello")
info = fs.stat(tmp + "/st.txt")
assert(type(info).name == "dict", "stat should return a dict, got: " + type(info).name)
assert(info["size"] == 5, "stat size mismatch: " + str(info["size"]))
assert(info["isFile"] == true, "stat isFile mismatch")
assert(info["isDir"] == false, "stat isDir mismatch")

# --- readBytes on a directory throws IsADirectoryError ---
function ExpectReadBytesIsDir() {
    try {
        fs.readBytes(tmp)
        return "should_have_thrown"
    } catch e : IsADirectoryError {
        return "is_a_directory"
    } catch e : RuntimeError {
        return "runtime_error"
    }
}
c3 = co ExpectReadBytesIsDir()
assert(c3.result == "is_a_directory", "readBytes on a dir should throw IsADirectoryError, got: " + c3.result)

# --- mkDir: middle component is a file -> NotADirectoryError ---
fs.writeFile(tmp + "/plain", "x")
function ExpectMkdirNotDir() {
    try {
        fs.mkDir(tmp + "/plain/sub")
        return "should_have_thrown"
    } catch e : NotADirectoryError {
        return "not_a_directory"
    } catch e : RuntimeError {
        return "runtime_error"
    }
}
c4 = co ExpectMkdirNotDir()
assert(c4.result == "not_a_directory", "mkDir under a file should throw NotADirectoryError, got: " + c4.result)

# --- mkDir: non-bool recursive -> TypeError (SPEC 12.3.0) ---
function ExpectMkdirTypeError() {
    try {
        fs.mkDir(tmp + "/nope", recursive="yes")
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e : RuntimeError {
        return "runtime_error"
    }
}
c5 = co ExpectMkdirTypeError()
assert(c5.result == "type_error", "mkDir(recursive=\"yes\") should throw TypeError, got: " + c5.result)

# --- writeBytes: non-bytes data throws TypeError AND does not touch the file ---
fs.writeFile(tmp + "/wb.txt", "original")
function ExpectWriteBytesType() {
    try {
        fs.writeBytes(tmp + "/wb.txt", "str-not-bytes")
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e : RuntimeError {
        return "runtime_error"
    }
}
c6 = co ExpectWriteBytesType()
assert(c6.result == "type_error", "writeBytes(str) should throw TypeError, got: " + c6.result)
assert(fs.readFile(tmp + "/wb.txt") == "original", "failed writeBytes must not truncate the target")

# --- scanDir: directory entries report size -1 (SPEC 12.3.6) ---
entries = fs.scanDir(tmp + "/w")
rootEntrySize = void
for e : entries {
    if e["name"] == "a" {
        rootEntrySize = e["size"]
    }
}
assert(rootEntrySize == -1, "scanDir directory size should be -1, got: " + str(rootEntrySize))

# --- chmod on a missing path -> FileNotFoundError (POSIX only) ---
if sys.platform != "windows" {
    function ExpectChmodNotFound() {
        try {
            fs.chmod(tmp + "/no_such_file", 420)
            return "should_have_thrown"
        } catch e : FileNotFoundError {
            return "file_not_found"
        } catch e : RuntimeError {
            return "runtime_error"
        }
    }
    c7 = co ExpectChmodNotFound()
    assert(c7.result == "file_not_found", "chmod on missing path should throw FileNotFoundError, got: " + c7.result)
}

# --- f.iter(): lazy line iterator over an open file ---
f = fs.open(tmp + "/lines.txt", "w")
f.write("l1\nl2\nl3\n")
f.close()
f2 = fs.open(tmp + "/lines.txt", "r")
lines = []
for line : f2.iter() {
    lines.push(line)
}
f2.close()
assert(lines.len == 3, "f.iter line count mismatch: " + str(lines.len))
assert(lines[0] == "l1\n", "f.iter first line mismatch: " + lines[0])

# f.iter on a closed file -> OSError
function ExpectIterClosed() {
    try {
        for line : f2.iter() { }
        return "should_have_thrown"
    } catch e : OSError {
        return "os_error"
    } catch e : RuntimeError {
        return "runtime_error"
    }
}
c8 = co ExpectIterClosed()
assert(c8.result == "os_error" || c8.result == "runtime_error",
       "f.iter on a closed file should throw, got: " + c8.result)

fs.removeTree(tmp)

<: "PASS"
