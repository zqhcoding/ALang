#!al
# Guard (fs error identity, Windows sharing violations): renaming over or
# removing a file that another handle holds open is a transient resource
# conflict (Win32 ERROR_SHARING_VIOLATION/ERROR_LOCK_VIOLATION), not an ACL
# denial. The mapping layer reports FileInUseError for that identity and
# keeps PermissionError for genuine access problems, so callers can
# distinguish "retry after the holder closes" from "fix the permissions".
# POSIX allows rename-over-open and removes open files, so the POSIX arm
# asserts the success path; the Windows arm asserts the typed conflict.
import fs
import os
import sys
import time

root = os.getEnv("TMPDIR")
if root == void || root == "" {
    root = os.getEnv("TEMP")
    if root == void || root == "" {
        root = "/tmp"
    }
}
dir = root + "/al_fs_inuse_" + str(time.timeMs())
fs.mkDir(dir, true)
isWin = sys.platform == "windows"

target = dir + "/target.txt"
staged = dir + "/staged.txt"
fs.writeBytes(target, "v1".bytes())
fs.writeBytes(staged, "v2".bytes())

# Hold the target open (the sharing-violation holder on Windows).
h = fs.open(target, "r")

renamed = false
inUse = false
try {
    fs.rename(staged, target)
    renamed = true
} catch e : FileInUseError {
    inUse = true
} catch e {
    assert(false, "rename over an open file raised an unrelated error: " + e.message)
}
if isWin {
    assert(inUse, "windows rename over an open file reports FileInUseError")
    assert(!renamed, "windows rename over an open file does not replace the target")
} else {
    assert(renamed, "posix rename over an open file succeeds")
}

removed = false
inUseRemove = false
if !renamed {
    # Windows arm: the target is still the open file.
    try {
        fs.removeFile(target)
        removed = true
    } catch e : FileInUseError {
        inUseRemove = true
    } catch e {
        assert(false, "removeFile on an open file raised an unrelated error: " + e.message)
    }
    assert(inUseRemove, "windows removeFile on an open file reports FileInUseError")
    assert(!removed, "windows removeFile on an open file does not delete it")
}

h.close()

# After the holder closes, both operations succeed (transient, retryable).
if !renamed {
    fs.rename(staged, target)
    assert(fs.readBytes(target) == "v2".bytes(), "rename after close succeeds")
} else {
    # The POSIX rename consumed staged as the new target.
    fs.removeFile(target)
    assert(!fs.exists(target), "removeFile after close succeeds")
}
fs.removeTree(dir)
print("PASS fs sharing violation identity")
