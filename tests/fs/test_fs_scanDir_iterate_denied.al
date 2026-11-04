# fs.scanDir on a directory that can be stat'ed but cannot be iterated
# (EACCES on opendir) must throw the SPEC 12.3.6 error taxonomy.
#
# Intended behavior (SPEC 12.3.6 exception table): PermissionError on EACCES.
# Observed behavior before the fix: the directory_iterator error_code is
# never checked after construction, so the iteration failure is swallowed
# and scanDir returns an EMPTY list with no exception. Downstream callers
# then render a fake "empty directory" for a directory that actually has
# files, with no error surfaced anywhere.
#
# The stat/readdir asymmetry that triggers this: stat(path) needs only
# execute permission on the parent chain, while opendir(path) needs read
# permission on the directory itself. A mode-000 directory reproduces it
# deterministically without any platform permission framework.
#
# fs.chmod is applied asynchronously, so every permission transition is
# followed by a bounded poll on fs.stat before the next step relies on it.
# scanDir is a synchronous operation, so the error assertion runs on the
# calling coroutine directly (no `co`) to keep the state transitions
# strictly ordered.
import fs
import os
import sys
import time

tmp = ".tmp_scandir_denied"

# A previous failed run may have left the locked subtree with mode 0;
# restore read access before removing so cleanup itself cannot fail.
# POSIX-only: fs.chmod is a recorded platform gap on Windows (the OSError
# arm), where nothing was locked in the first place.
if sys.platform != "windows" {
    try {
        fs.chmod(tmp + "/locked", 448)
    } catch e : FileNotFoundError {
        # nothing to restore
    }
}
try {
    fs.removeTree(tmp)
} catch e : FileNotFoundError {
    # first run: nothing to clean
}
fs.mkDir(tmp)
fs.mkDir(tmp + "/locked")
fs.writeFile(tmp + "/locked/x.txt", "data")

# Wait until `mode & 0o777` equals `want` (fs.chmod lands asynchronously).
function WaitMode(p, want, mask) {
    i = 0
    while i < 500 {
        st = fs.stat(p)
        if (st["mode"] & mask) == want {
            return true
        }
        time.sleep(0.01)
        i += 1
    }
    return false
}

# The mode-000 denial semantics are POSIX: on Windows fs.chmod maps to the
# read-only attribute, the directory stays listable, and mode bits are not
# reported the POSIX way, so the whole denial scenario must not run there
# (the error taxonomy itself is exercised on the POSIX platforms of the
# suite).
if sys.platform != "windows" {
    fs.chmod(tmp + "/locked", 0)
    if !WaitMode(tmp + "/locked", 0, 511) {
        # Some mounts ignore permission bits entirely (fuseblk/NTFS data
        # partitions keep every chmod a no-op): the denial scenario's
        # precondition cannot be established there. Skip instead of failing
        # - the semantics are exercised on mounts where chmod lands.
        <: "SKIP: chmod 0 never became visible on this mount (permission bits not enforced)"
        fs.removeTree(tmp)
        exit(0)
    }

    privileged = os.uid() == 0

    function ExpectScandirError() {
        try {
            fs.scanDir(tmp + "/locked")
            return "should_have_thrown"
        } catch e : PermissionError {
            return "permission_denied"
        } catch e : OSError {
            return "os_error"
        } catch e : RuntimeError {
            return "runtime_error"
        }
    }

    # The pre-check inside scanDir stats the directory itself, which must
    # still succeed for a mode-000 dir (stat does not need read permission
    # on the target). Document that precondition explicitly.
    info = fs.stat(tmp + "/locked")
    assert(type(info).name == "dict", "stat on a mode-000 dir should succeed, got: " + type(info).name)

    if !privileged {
        r = ExpectScandirError()
        assert(r == "permission_denied",
               "scanDir on a stat-able but unreadable dir must throw PermissionError, got: " + r)
    }

    fs.chmod(tmp + "/locked", 448)
    if !WaitMode(tmp + "/locked", 448, 511) {
        throw RuntimeError("chmod restore never became visible on the locked dir")
    }
}

entries = fs.scanDir(tmp + "/locked")
assert(entries.len == 1, "readable dir must list exactly its entry, got: " + str(entries.len))
assert(entries[0]["name"] == "x.txt", "scanDir entry name mismatch: " + entries[0]["name"])

fs.removeTree(tmp)
<: "PASS"
