# Pin: dual-mode fs operations inside coroutines with platform-branched
# paths (drive-letter/backslash forms on Windows). Reference values
# round-trip through coroutine boundaries and the FILE* sync methods run
# inside a coroutine without starving siblings (SPEC 13.11 FILE* note).
import fs
import sys
import os
import time

base = "win_coro_fs_tmp"
if fs.exists(base) {
    fs.removeTree(base)
}
fs.mkDir(base)

sep = "\\"
if sys.platform != "windows" {
    sep = "/"
}
nested = base + sep + "inner"
fs.mkDir(nested)

fileA = nested + sep + "a.txt"
fs.writeFile(fileA, "alpha-1\nalpha-2")

# coroutine reads and writes
function FsWorker(path) {
    data = fs.readFile(path)
    lines = data.split("\n")
    return lines.len
}
fw = co FsWorker(fileA)
assert(fw.wait(5000) == 2, "coro read the 2-line file")

function FsWriter(path, text) {
    fs.writeFile(path, text)
    return fs.exists(path)
}
fileB = nested + sep + "b.txt"
fw2 = co FsWriter(fileB, "bravo")
assert(fw2.wait(5000) == true, "coro-written file exists")
assert(fs.readFile(fileB) == "bravo", "coro write round-trip")

# copyFile between coroutines while a spinner runs (dual-mode pump parity)
progress = atomic(0)
gate = atomic(0)
function Spinner(g) {
    while g.get() == 0 {
        progress.add(1)
        yield
    }
    return 1
}
sp = co Spinner(gate)
fileC = nested + sep + "c.txt"
function Copier(src, dst) {
    fs.copyFile(src, dst)
    return fs.readFile(dst)
}
cp = co Copier(fileA, fileC)
got = cp.wait(5000)
gate.set(1)
assert(progress.get() > 0, "spinner progressed during fs coros")
assert(got.find("alpha-2") != -1, "copyFile delivered content")

# open()/FILE* sync methods inside a coroutine do not wedge siblings
gate2 = atomic(0)
progress2 = atomic(0)
sp2 = co Spinner(gate2)
function FileHandleWorker(path) {
    f = fs.open(path, "r")
    first = f.readLine()
    f.close()
    return first
}
hw = co FileHandleWorker(fileA)
first = hw.wait(5000)
gate2.set(1)
assert(first == "alpha-1\n", "FILE* readLine inside coro: " + first)
assert(sp2.wait(5000) == 1, "spinner finished after handle worker")

fs.removeTree(base)
assert(!fs.exists(base), "cleanup complete")

<: "PASS win coro fs paths"
