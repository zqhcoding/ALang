#!al
# Repro: SlabAllocator::Refill faults walking the shared freelist chain.
#
# Downstream trigger shape (FreeAccess file manager): clicking the A-pane
# fans out into fs.scanDir -> per-entry row dicts + a preview read, all on
# M:N executor workers while the UI frame keeps allocating. The access
# violation lands in SlabAllocator::Refill's bounded-batch walk of the
# bucket's shared freelist (the cut->next chain loop) on an executor
# thread - a freed slot's next pointer was overwritten before the chain
# walk reached it, i.e. heap corruption, not an allocator bug by itself.
#
# stdlib-only load shape pinned here (mirrors the app's runtime surface):
#   - AL_CO_MAXPROCS=4 executor workers run five coroutine families,
#     ticked per round through channels: a scanner (fs.scanDir -> row
#     dicts + strings), a preview reader (fs.readFile -> string building),
#     a bytes reader (fs.readBytes -> GcBytes churn), an instance/dict/
#     list churner with fat multi-attr objects (UI cell shapes), and a
#     file-handle churner whose FsContext finalizers fire inside the GC
#     sweep while the other workers allocate.
#   - a signal-waiter coroutine parks/unparks through the event loop
#     (SIGWINCH arm + timeout), matching the app's main-thread pump.
#   - the main frame churns the same slab size classes between rounds
#     (status strings, row dicts, cell instances) and mutates a shared
#     model dict the scanner also writes into.
#   - AL_GC_THRESHOLD=1 (sidecar .env) requests a GC barrier on every
#     allocation, so the sweep frees on one executor while the others
#     allocate and drain the shared freelist - the Refill/ReturnSurplus
#     contention window. AL_CO_SCHED_STRESS=on collapses slices and
#     forces worker hand-offs.
#
# Expected: every round's integrity checks hold (entry count, size sum,
# derived string lengths, churn checksums) and the script prints PASS on
# every run. A corrupted freelist shows up as an access violation in
# Refill/ReturnSurplus; corrupted slot values show up as checksum
# failures with a FAIL line and exit 1.
#
# Observed: 20/20 rounds hold every integrity check. Rounds 1..19 drop two
# open handles each; the NEXT round's body overwrites the parked frame's
# stale receiver slots, releasing those lists so their FsContext finalizers
# fire inside a sweep. The last round's drops would stay pinned forever by
# the conservative root scan of the parked frame, so the final round is a
# drain round (tick 0: close all eight). The cleanup helper still retries
# removeTree with backoff as a belt-and-braces window.

import fs
import os
import signal

# fs.removeTree fails while the dropped handles' FsContext finalizers have
# not yet run (file still open). Retry with backoff: the threshold=1 GC
# fires a sweep per allocation, so the finalizers land within a few
# hundred milliseconds; a still-locked tree after ~4s is a real failure.
function RmTreeRetry(p) {
    n = 0
    while n < 20 {
        if !fs.exists(p) {
            return true
        }
        try {
            fs.removeTree(p)
            return true
        } catch e {
            os.sleep(0.2)
        }
        n = n + 1
    }
    return false
}

class Row {
    name = ""
    icon = ""
    size = 0
    tag = void
}

class Cell {
    id = 0
    label = ""
    kind = ""
    w = 0
    h = 0
    x = 0
    y = 0
    fg = ""
    bg = ""
    tag = void
    attrs = void
    kids = void
}

function Scanner(dir, model, tick, out) {
    while true {
        tick.recv()
        entries = fs.scanDir(dir)
        rows = []
        total = 0
        for e : entries {
            row = Row()
            row.name = e["name"]
            if e["isDir"] {
                row.icon = "dir"
            } else {
                row.icon = "file"
            }
            row.size = e["size"]
            row.tag = {"n": e["name"], "s": e["size"], "pad": "x".repeat(24)}
            total = total + e["size"]
            rows.append(row)
        }
        model["lastCount"] = rows.len
        model["history"].append(rows.len)
        out.send([rows.len, total])
    }
}

function Reader(dir, names, tick, out) {
    while true {
        tick.recv()
        idx = 0
        acc = 0
        for i : range(12) {
            text = fs.readFile(dir + "/" + names[idx])
            up = text.upper()
            joined = text + "|" + up
            acc = acc + joined.len - text.len
            idx = (idx + 7) % names.len
        }
        out.send(acc)
    }
}

function BytesReader(dir, names, tick, out) {
    while true {
        tick.recv()
        idx = 3
        acc = 0
        for i : range(10) {
            data = fs.readBytes(dir + "/" + names[idx])
            acc = acc + data.len
            idx = (idx + 11) % names.len
        }
        out.send(acc)
    }
}

function Churner(tick, out) {
    while true {
        tick.recv()
        sum = 0
        for i : range(200) {
            c = Cell()
            c.id = i
            c.label = "cell-" + str(i) + "-" + "y".repeat(20)
            c.kind = "row"
            c.w = i % 40
            c.h = 1
            c.x = i % 80
            c.y = i % 24
            c.fg = "white"
            c.bg = "black"
            c.tag = {"i": i, "pad": "t".repeat(16)}
            c.attrs = {"a": i, "b": "v".repeat(16), "c": [i, i + 1, i + 2]}
            c.kids = [Cell(), Cell(), Cell()]
            sum = sum + c.id
        }
        out.send(sum)
    }
}

# Open file handles every tick: six close explicitly, two are dropped with
# the list so their FsContext finalizers fire inside the sweep pass while
# the other workers keep allocating. A tick value of 0 is the drain round:
# close all eight, because the parked coroutine's dead stack slots pin the
# last round's dropped handles (conservative root scan) and their finalizers
# would never run before fixture cleanup.
function HandleChurner(dir, names, tick, out) {
    while true {
        n = tick.recv()
        handles = []
        for i : range(8) {
            f = fs.open(dir + "/" + names[i * 3], "r")
            handles.append(f)
        }
        closeCount = 6
        if n == 0 {
            closeCount = 8
        }
        for i : range(closeCount) {
            handles[i].close()
        }
        out.send(handles.len)
        handles = void
        # `f` still roots the LAST opened object (names[21]): without clearing
        # it the parked coroutine keeps that FsContext alive and the fixture
        # cleanup fails on a locked file.
        f = void
    }
}

# Event-loop pump shape: arm SIGWINCH, then park on a timed wait each tick
# (the timeout path goes through the same pump the app's main thread uses).
function SignalWaiter(tick, out) {
    signal.enableSignals(["SIGWINCH"])
    while true {
        tick.recv()
        signal.waitSignal("SIGWINCH", 1)
        out.send(1)
    }
}

# ---- fixture: 100 files with deterministic sizes ----
DIR = "tmp_refill_churn"
if !RmTreeRetry(DIR) {
    <: "FAIL: stale fixture " + DIR + " could not be cleared\n"
    assert(false)
}
fs.mkDir(DIR)
names = []
expectedBytes = 0
for i : range(100) {
    n = "f" + str(i) + ".txt"
    bodyLen = i % 97
    fs.writeFile(DIR + "/" + n, "x".repeat(bodyLen))
    names.append(n)
    expectedBytes = expectedBytes + bodyLen
}

# reader walk checksum: 12 reads, idx steps by 7 over 100 names,
# each read contributes len(text) + 1 to acc
expectedReader = 0
idx = 0
for i : range(12) {
    expectedReader = expectedReader + (idx % 97) + 1
    idx = (idx + 7) % 100
}

# bytes walk checksum: 10 reads, idx starts at 3, steps by 11
expectedData = 0
idx = 3
for i : range(10) {
    expectedData = expectedData + (idx % 97)
    idx = (idx + 11) % 100
}

model = {"lastCount": 0, "history": []}

tickS = channel(1)
tickR = channel(1)
tickB = channel(1)
tickC = channel(1)
tickH = channel(1)
tickW = channel(1)
outS = channel(1)
outR = channel(1)
outB = channel(1)
outC = channel(1)
outH = channel(1)
outW = channel(1)

co Scanner(DIR, model, tickS, outS)
co Reader(DIR, names, tickR, outR)
co BytesReader(DIR, names, tickB, outB)
co Churner(tickC, outC)
co HandleChurner(DIR, names, tickH, outH)
co SignalWaiter(tickW, outW)

rounds = 20
for r : range(rounds) {
    tickS.send(1)
    tickR.send(1)
    tickB.send(1)
    tickC.send(1)
    # tick value 0 tells the handle churner this is the drain round (close
    # all eight handles) so cleanup never waits on finalizers for handles
    # the parked coroutine's stack still pins.
    if r == rounds - 1 {
        tickH.send(0)
    } else {
        tickH.send(1)
    }
    tickW.send(1)

    # main-frame churn between dispatches (status bar / render model)
    j = 0
    while j < 40 {
        s = "status-" + str(r) + "-" + "z".repeat(12 + j % 5)
        d = {"r": r, "j": j, "s": s, "pad": "w".repeat(24)}
        lst = [d, s, r]
        j = j + 1
    }

    sc = outS.recv()
    rd = outR.recv()
    bd = outB.recv()
    ch = outC.recv()
    hc = outH.recv()
    wc = outW.recv()

    if sc[0] != 100 || sc[1] != expectedBytes {
        <: "FAIL: scanner integrity broken in round " + str(r) + ": count=" + str(sc[0]) + " bytes=" + str(sc[1]) + "\n"
        assert(false)
    }
    if rd != expectedReader {
        <: "FAIL: reader integrity broken in round " + str(r) + ": acc=" + str(rd) + " expected=" + str(expectedReader) + "\n"
        assert(false)
    }
    if bd != expectedData {
        <: "FAIL: bytes reader integrity broken in round " + str(r) + ": acc=" + str(bd) + " expected=" + str(expectedData) + "\n"
        assert(false)
    }
    if ch != 19900 {
        <: "FAIL: churner integrity broken in round " + str(r) + ": sum=" + str(ch) + "\n"
        assert(false)
    }
    if hc != 8 || wc != 1 {
        <: "FAIL: handle/signal worker broken in round " + str(r) + ": hc=" + str(hc) + " wc=" + str(wc) + "\n"
        assert(false)
    }
    if model["lastCount"] != 100 {
        <: "FAIL: shared model corrupted in round " + str(r) + ": lastCount=" + str(model["lastCount"]) + "\n"
        assert(false)
    }
}

# let pending sweep finalizers close the implicitly dropped handles
os.sleep(0.1)
if !RmTreeRetry(DIR) {
    <: "FAIL: fixture " + DIR + " still locked after finalizer window\n"
    assert(false)
}
<: "PASS: slab refill churn survived " + str(rounds) + " rounds\n"
exit(0)
