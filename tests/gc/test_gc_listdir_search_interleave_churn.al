#!al
# Repro: interleaving fs.listDir with re.search inside a recursive walk
# corrupts the VM slab heap; a later allocation faults on a poisoned
# freelist node.
#
# Trigger shape (single-threaded, main coroutine only): a recursive
# directory walk that compiles one regex, then at every level iterates
# fs.listDir and runs rg.search(name) per file. After roughly 50-60
# interleaved listDir/search operations the next allocation faults.
#
# Observed (3/3 runs, deterministic):
#   [CRASH] why: SIGSEGV (or SIGBUS on some runs)
#   backtrace: FsListdir -> ApiMakeList -> GcNew<Object>
#              -> SlabAllocator::Alloc
#   fault addr example: 0x8710000000000000 (poisoned freelist pointer)
#   "gc rounds: (none collected yet)" in the crash dump
#
# Expected: the walk completes, all 120 fixture files match, prints
# PASS and exits 0.
#
# Isolation notes:
#   - the same walk WITHOUT rg.search survives 240+ entries
#   - 300 rg.search calls in a flat loop survive
#   - 120 rg.search calls inside a recursive function survive
#   - only listDir+search interleaved across recursion frames crashes
import fs
import os
import re

DIR = "tmp_walk_search_churn"

function RmTreeRetry(p) {
    i = 0
    while i < 10 {
        if !fs.exists(p) {
            return true
        }
        try {
            fs.removeTree(p)
            return true
        } catch e {
            os.sleep(0.05)
            i = i + 1
        }
    }
    return !fs.exists(p)
}

function Collect(rootPath, rg, out, cap) {
    if out.len >= cap { return }
    try {
        for name : fs.listDir(rootPath) {
            if out.len >= cap { return }
            full = rootPath + "/" + name
            isDir = false
            try {
                isDir = fs.isDir(full)
            } catch e {
                isDir = false
            }
            if isDir {
                skipIt = false
                for d : IGNORE_DIRS {
                    if name == d {
                        skipIt = true
                        break
                    }
                }
                if !skipIt {
                    Collect(full, rg, out, cap)
                }
                continue
            }
            matched = false
            try {
                m = rg.search(name)
                if m != void {
                    matched = true
                }
            } catch e {
                matched = false
            }
            if matched {
                out.append(full)
            }
        }
    } catch e {
        <: "FAIL: walk error at " + rootPath + ": " + str(e) + "\n"
        exit(1)
    }
}

IGNORE_DIRS = ["node_modules", ".git", ".alc"]

if !RmTreeRetry(DIR) {
    <: "FAIL: fixture " + DIR + " could not be removed\n"
    exit(1)
}
fs.mkDir(DIR, true, true)
d = 0
while d < 5 {
    sub = DIR + "/dir" + str(d)
    fs.mkDir(sub, true, true)
    nested = sub + "/nested"
    fs.mkDir(nested, true, true)
    i = 0
    while i < 8 {
        fs.writeFile(nested + "/n" + str(i) + ".al", "x = " + str(i))
        i = i + 1
    }
    i = 0
    while i < 16 {
        fs.writeFile(sub + "/f" + str(i) + ".al", "x = " + str(i))
        i = i + 1
    }
    d = d + 1
}

rg = re.compile("^[^/]*\\.al$")
out = []
Collect(DIR, rg, out, 200)
ok = RmTreeRetry(DIR)
if out.len != 120 {
    <: "FAIL: expected 120 matches, got " + str(out.len) + "\n"
    exit(1)
}
if !ok {
    <: "FAIL: fixture " + DIR + " still locked after walk\n"
    exit(1)
}
<: "PASS: listDir/search interleave walk survived, 120 matches\n"
exit(0)
