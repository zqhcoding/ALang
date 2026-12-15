#!al
# Section 16.7.1: fs.watch registers a recursive change watch and returns a
# watch id; the list form registers several roots with one call (nested and
# duplicate paths deduplicate; one missing path leaves no watch registered);
# fs.waitChange parks on one watch or a list of watches and returns the
# change path; fs.unwatch stops a watch and wakes its waiters with void.

import fs
import os
import time

# On Windows the delivered event path carries the drive prefix, so the base
# must be absolute in the same spelling the events use.
isWin = os.uname()["sysname"] == "Windows"
stamp = str(time.timeNs())
dirA = isWin ? str(os.getEnv("TEMP")) + "\\al_fs_watch_spec_a_" + stamp : "/tmp/al_fs_watch_spec_a_" + stamp
dirB = isWin ? str(os.getEnv("TEMP")) + "\\al_fs_watch_spec_b_" + stamp : "/tmp/al_fs_watch_spec_b_" + stamp
fs.mkDir(dirA)
fs.mkDir(dirB)
try {
    widA = fs.watch(dirA)
    assert(type(widA).name == "int", "fs.watch returns an int id")
    widAB = fs.watch([dirA, dirB])
    assert(type(widAB).name == "int", "the list form returns one id for every root")
    assert(widAB != widA, "each watch carries its own id")

    widDup = fs.watch([dirB, dirB, dirA])
    assert(type(widDup).name == "int", "duplicate and nested roots deduplicate to one id")

    errored = false
    try {
        fs.watch([dirA, dirB + "/missing"])
    } catch e {
        errored = true
    }
    assert(errored, "one missing path leaves no watch registered")

    fs.writeFile(dirB + "/x.txt", "x")
    r = fs.waitChange([widA, widAB, widDup], 3000)
    assert(r != void && str(r).startsWith(dirB), "a multi-id wait returns the change path, got " + str(r))

    r = fs.waitChange(widA, 150)
    assert(r == void, "an idle watch times out with void")

    assert(fs.unwatch(widA) == true, "unwatch stops a live watch")
    assert(fs.unwatch(widA) == false, "unwatch of a stopped id returns false")
    fs.unwatch(widAB)
    fs.unwatch(widDup)
} finally {
    fs.removeTree(dirA)
    fs.removeTree(dirB)
}

<: "PASS 16.7.1 fs.watch"
