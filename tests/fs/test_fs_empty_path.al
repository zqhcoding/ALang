#!al
# Guard: fs path predicates and open reject the empty path (SPEC 12.3.6).
#
# ResolvePath used to run weakly_canonical("") which yields the current
# directory, so exists("")/isDir("")/isFile("") reported true and open("")
# opened the cwd. The empty path must stay empty: predicates report false
# and open/stat fail with a guiding error instead of touching the cwd.
import fs

assert(fs.exists("") == false, "exists(\"\") must be false")
assert(fs.isDir("") == false, "isDir(\"\") must be false")
assert(fs.isFile("") == false, "isFile(\"\") must be false")

openFailed = false
try {
    f = fs.open("", "r")
} catch e {
    openFailed = true
}
assert(openFailed, "open(\"\") must fail instead of opening the cwd")

statFailed = false
try {
    s = fs.stat("")
} catch e {
    statFailed = true
}
assert(statFailed, "stat(\"\") must fail instead of stat-ing the cwd")

# Sanity: non-empty relative paths still resolve against the cwd.
assert(fs.exists(".") == true, "exists(\".\") stays true")
assert(fs.isDir(".") == true, "isDir(\".\") stays true")

<: "test_fs_empty_path: PASS"
