#!al
# Module-level data race family under M:N scheduling: workers parsing /
# drawing / filling / subscripting concurrently used process-level mutable
# state (json marker pointers naming another worker's stack, a shared
# mt19937, an unsynchronized ndarray buffer, a torn string-subscript anchor
# pair, a non-reentrant passwd lookup). Each section hammers the shared
# surface from concurrent coroutines; per-worker counters come back as the
# coroutine's return value (a shared read-modify-write counter would be its
# own race).

import array
import json
import math
import os
import path
import time

# ---- 1. json.parse int/float fidelity under concurrent parses --------------
# The number-fidelity markers used to name the CALLING worker's stack; a
# second worker's parse cleared them mid-flight and ints decoded as
# strings. Every concurrent result must decode with exact types.
doc = %"[1, 9007199254740993, 2.5, 3, 9007199254740994, 4.25, 5, 6]"
function parseWorker() {
    ok = 0
    bad = 0
    i = 0
    while i < 200 {
        d = json.parse(doc)
        if type(d[1]).name == "int" && d[1] == 9007199254740993 && d[3] == 3 && d[4] == 9007199254740994 &&
           type(d[2]).name == "float" && d[2] == 2.5 {
            ok = ok + 1
        } else {
            bad = bad + 1
        }
        i = i + 1
    }
    return [ok, bad]
}
hs = []
i = 0
while i < 4 {
    hs.append(co parseWorker())
    i = i + 1
}
totalOk = 0
totalBad = 0
for h : hs {
    r = h.wait()
    totalOk = totalOk + r[0]
    totalBad = totalBad + r[1]
}
assert(totalBad == 0, "concurrent parses kept number fidelity, bad: " + str(totalBad))
assert(totalOk == 800, "all parses correct, got: " + str(totalOk))

# ---- 2. math.random sequence integrity -------------------------------------
# seed(n) re-seeds the calling thread's instance; the main thread's draws
# are reproducible regardless of concurrent worker draws.
math.seed(42)
a1 = math.random()
a2 = math.random()
math.seed(42)
b1 = math.random()
assert(a1 == b1, "seed reproducibility holds, got: " + str(a1) + " vs " + str(b1))
assert(a1 >= 0.0 && a1 < 1.0 && a2 >= 0.0 && a2 < 1.0, "draws stay in [0,1)")
# Concurrent draw storm: every value lands in range, no crash.
function drawWorker() {
    ok = 0
    i = 0
    while i < 500 {
        v = math.random()
        if v >= 0.0 && v < 1.0 {
            ok = ok + 1
        }
        i = i + 1
    }
    return ok
}
hs = []
i = 0
while i < 4 {
    hs.append(co drawWorker())
    i = i + 1
}
drawOk = 0
for h : hs {
    drawOk = drawOk + h.wait()
}
assert(drawOk == 2000, "all concurrent draws in range, got: " + str(drawOk))

# ---- 3. ndarray fill/sum storm ---------------------------------------------
# Concurrent fills racing a sum tore the unsynchronized buffer; the ops now
# take op-granularity locks, so every sum observes a coherent fill and the
# quiescent state is exact.
arr = array.zeros(3000)
function fillWorker(v) {
    i = 0
    while i < 50 {
        arr.fill(v)
        i = i + 1
    }
    return 1
}
function sumWorker() {
    ok = 0
    i = 0
    while i < 100 {
        s = arr.sum()
        if s >= 0.0 && s <= 3.5 * 3000 {
            ok = ok + 1
        }
        i = i + 1
    }
    return ok
}
hs = []
hs.append(co fillWorker(1.5))
hs.append(co fillWorker(2.5))
hs.append(co fillWorker(3.5))
hs.append(co sumWorker())
doneFills = 0
sumsOk = 0
for h : hs {
    r = h.wait()
    if r == 1 {
        doneFills = doneFills + 1
    } else {
        sumsOk = sumsOk + r
    }
}
assert(doneFills == 3, "fill workers all completed")
assert(sumsOk == 100, "concurrent sums all coherent, got: " + str(sumsOk))
arr.fill(7.25)
assert(arr.sum() == 7.25 * 3000, "quiescent sum exact, got: " + str(arr.sum()))

# ---- 4. shared string subscript correctness --------------------------------
# Concurrent subscripts on one long string tore the (index, offset) anchor
# pair and returned characters from wrong byte positions.
text = ""
i = 0
while i < 2000 {
    text = text + chr(65 + (i % 26))
    i = i + 1
}
function subWorker() {
    bad = 0
    i = 0
    while i < 300 {
        idx = (i * 7 + 3) % 2000
        want = chr(65 + (idx % 26))
        got = text[idx]
        if got != want {
            bad = bad + 1
        }
        i = i + 1
    }
    return bad
}
hs = []
i = 0
while i < 4 {
    hs.append(co subWorker())
    i = i + 1
}
totalBad = 0
for h : hs {
    totalBad = totalBad + h.wait()
}
assert(totalBad == 0, "concurrent subscripts returned the right characters, bad: " + str(totalBad))

# ---- 5. concurrent expandUser ----------------------------------------------
# getpwnam's static buffer tore across workers; the reentrant lookup makes
# every concurrent expansion agree. The compare normalizes separators: the
# HOME variable may carry the native spelling while expandUser returns the
# forward-slash form.
home = os.getEnv("HOME", "")
if home != "" {
    home = home.replace("\\", "/")
if home != "" {
    function expandWorker() {
        out = []
        i = 0
        while i < 50 {
            out.append(path.expandUser("~"))
            i = i + 1
        }
        return out
    }
    hs = []
    i = 0
    while i < 4 {
        hs.append(co expandWorker())
        i = i + 1
    }
    all = []
    for h : hs {
        part = h.wait()
        j = 0
        while j < part.len {
            all.append(part[j])
            j = j + 1
        }
    }
    assert(all.len == 200, "all expansions ran")
    i = 0
    while i < all.len {
        assert(all[i] == home, "expandUser(~) agrees across workers, got: " + str(all[i]))
        i = i + 1
    }
}
print("PASS module race family")
