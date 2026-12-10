#!al
# FA (FreeAccess) click-path crash morphology, VM-level repro: the atui event
# bus under the M:N runtime. Producer coroutines flood a buffered event
# channel with dict payloads (mouse-move flood shape); the main frame's
# bounded channelSelect dispatches every event into a SyncAll-like handler
# that rebuilds dict/list/string trees (fs.listDir + f-strings + entry-by-entry
# compare + preview concat + per-dispatch closure upvalues), while copy-like
# background coroutines churn file-buffer allocations and post progress dicts.
#
# Signal: a corrupted allocator heap surfaces as an access-violation inside
# SlabAllocator freelist walks (slab slots have no intra-page redzones, so
# ASan only sees the delayed fault); a corrupted event surfaces as the FIFO /
# payload-integrity asserts below. A lost event trips the stall guard.

import fs
import sys
import os

TMPDIR = void

if sys.platform == "windows" {
    TMPDIR = os.getEnv("TEMP")
} else {
    TMPDIR = "/tmp"
}

PRODUCERS = 3
EVENTS_PER_PRODUCER = 120
COPIERS = 2
PROGRESS_PER_COPIER = 15
TOTAL_EVENTS = PRODUCERS * EVENTS_PER_PRODUCER + COPIERS * PROGRESS_PER_COPIER

evCh = channel(64)
nextSeq = {}
dispatched = {"n": 0}
timeouts = {"n": 0}

# ---- fixture: a big content blob for copy-like allocation churn -----------
bigContent = ""
i = 0
while i < 1700 {
    bigContent = bigContent + %"[{i}] The quick brown fox jumps over the lazy dog. "
    i = i + 1
}
assert(bigContent.len > 80000, "fixture blob should be ~84KB")
SRC = TMPDIR + "/al_gc_mn_churn_src.txt"
fs.writeFile(SRC, bigContent)

# The listing fixture must be a DEDICATED seeded directory: listing the
# shared TMPDIR root makes the per-event load scale with whatever the host
# happens to keep there (hundreds of stray files quadruple the churn and
# make the budget machine-dependent).
SEEDED_ENTRIES = 24
FS_DIR = TMPDIR + "/al_gc_mn_churn_fs"
try {
    fs.mkDir(FS_DIR)
} catch e {
    # already exists from a previous run - the seed below rewrites in place
}
i = 0
while i < SEEDED_ENTRIES {
    fs.writeFile(FS_DIR + "/entry_" + str(i) + ".txt", %"entry {i} payload")
    i = i + 1
}

# ---- producers: mouse-move flood shape ------------------------------------
function Producer(pid, n) {
    sent = 0
    while sent < n {
        ev = {"who": pid, "seq": sent, "tag": 3, "pad": %"mousemove-payload-{pid}-{sent}-abcdefghijklmnopqrstuvwxyz"}
        evCh.send(ev)
        sent += 1
    }
    return n
}

# ---- copy-like background coroutines: file churn + progress posts ---------
function Copier(cid, steps) {
    blob = fs.readFile(SRC)
    assert(blob.len > 80000, "copier fixture must be readable")
    done = 0
    while done < steps {
        out = ""
        j = 0
        while j < 5 {
            out = out + blob + str(j) + "\n"
            j += 1
        }
        assert(out.len > blob.len, "copy output must grow")
        evCh.send({"who": 100 + cid, "seq": done, "tag": 2, "pct": done * 100 / steps, "pad": out.len})
        done += 1
    }
    return steps
}

# ---- SyncAll-like dispatch handler ----------------------------------------
function Sync(ev) {
    # per-dispatch closure upvalue churn (FA handlers are closures)
    captured = ev["seq"]
    probe = function() {
        return captured
    }
    assert(probe() == ev["seq"], "upvalue must capture the event seq")

    # model rebuild: list the seeded fixture directory, build entry dicts
    names = fs.listDir(FS_DIR)
    entries = []
    k = 0
    while k < names.len {
        name = names[k]
        entries.append({"name": name, "abs": FS_DIR + "/" + name, "isDir": false, "idx": k})
        k += 1
    }
    assert(entries.len == SEEDED_ENTRIES, %"listing count: {entries.len}")

    # pane SetData shape: entry-by-entry compare against the previous listing
    # (directories shared with other processes may legitimately change, so
    # this only mirrors FA's changed-detection, it does not assert equality)
    same = entries.len == prevEntries.len
    if same {
        m = 0
        while m < entries.len {
            if entries[m]["abs"] != prevEntries[m]["abs"] {
                same = false
                break
            }
            m += 1
        }
    }
    if !same {
        prevEntries = entries
    }

    # preview + status rendering: f-string per entry, then concat build
    lines = []
    k = 0
    while k < entries.len {
        nm = entries[k]["name"]
        lines.append(%"{k}  {nm}  ev={ev["seq"]}")
        k += 1
    }
    preview = ""
    k = 0
    while k < lines.len {
        preview = preview + lines[k] + "\n"
        k += 1
    }
    assert(preview.len > 0, "preview must render")

    # payload integrity: the channel handoff must not corrupt event fields
    assert(ev["who"] != void && ev["seq"] >= 0, "event payload must stay intact")
    return void
}

# ---- main-frame dispatch loop (bounded channelSelect, atui shape) ----------
pids = []
expectedResults = []
p = 1
while p <= PRODUCERS {
    nextSeq[p] = 0
    pids.append(co Producer(p, EVENTS_PER_PRODUCER))
    expectedResults.append(EVENTS_PER_PRODUCER)
    p += 1
}
c = 1
while c <= COPIERS {
    nextSeq[100 + c] = 0
    pids.append(co Copier(c, PROGRESS_PER_COPIER))
    expectedResults.append(PROGRESS_PER_COPIER)
    c += 1
}

# compare baseline for the SetData-shaped diff in Sync
prevEntries = []
baseline = fs.listDir(FS_DIR)
k = 0
while k < baseline.len {
    nm = baseline[k]
    prevEntries.append({"name": nm, "abs": FS_DIR + "/" + nm, "isDir": false, "idx": k})
    k += 1
}

while dispatched["n"] < TOTAL_EVENTS {
    r = channelSelect([[evCh, "recv"]], 50)
    if r[0] == 0 {
        ev = r[1]
        pid = ev["who"]
        seq = ev["seq"]
        assert(seq == nextSeq[pid], %"FIFO violated: who={pid} seq={seq} expected={nextSeq[pid]}")
        nextSeq[pid] = seq + 1
        Sync(ev)
        dispatched["n"] += 1
        timeouts["n"] = 0
    } else {
        timeouts["n"] += 1
        if timeouts["n"] > 40 {
            assert(false, %"stall: lost events, dispatched={dispatched["n"]}/{TOTAL_EVENTS}")
        }
    }
}

p = 0
while p < pids.len {
    got = pids[p].wait(30000)
    assert(got == expectedResults[p], %"coroutine {p} result: {got}")
    p += 1
}

assert(dispatched["n"] == TOTAL_EVENTS, %"dispatch count: {dispatched["n"]}")
total = 0
p = 1
while p <= PRODUCERS {
    assert(nextSeq[p] == EVENTS_PER_PRODUCER, %"producer {p} fully consumed")
    total += nextSeq[p]
    p += 1
}
c = 1
while c <= COPIERS {
    assert(nextSeq[100 + c] == PROGRESS_PER_COPIER, %"copier {c} fully consumed")
    total += nextSeq[100 + c]
    c += 1
}
assert(total == TOTAL_EVENTS, "no event lost or duplicated")

print("PASS gc mn event bus churn: " + str(TOTAL_EVENTS) + " events dispatched")
