#!al
# Guard (cycle-collector round cost under mass purple): dropping a temporary
# container whose members were adopted by a live container is ordinary ALang
# (walk a walker listing into a kept list) - every adopted member takes one
# decrement from 2 to 1, which is exactly the purple condition, so one
# ordinary loop drop buffers tens of thousands of candidates at once. The
# trial-deletion round then walks the candidate closure while every VM
# thread is parked, so the per-round work must stay bounded or one plain
# list drop turns into a multi-second stop-the-world stall. The child runs
# two phases (one mass-purple drop, then repeated member re-purple passes
# over the live container) and prints phase wall times; the parent spawns it
# with the GC stats trace on and asserts the phases complete inside generous
# caps that only a runaway round storm can breach.
import os
import sys
import time

childMode = os.getEnv("AL_MASS_PURPLE_CHILD", "") == "1"

function MakeRows(n) {
    src = []
    i = 0
    while i < n {
        src.append({"abs": "/repo/dir" + str(i % 97) + "/file" + str(i) + ".txt",
            "rel": "dir" + str(i % 97) + "/file" + str(i) + ".txt",
            "name": "f" + str(i % 10)})
        i += 1
    }
    return src
}

function RowChecksum(rows) {
    s = 0
    for d : rows {
        s += d["name"].len
    }
    return s
}

function LeadingInt(s) {
    v = 0
    i = 0
    while i < s.len {
        if !"0123456789".contains(s[i]) {
            break
        }
        v = v * 10 + int(s[i])
        i += 1
    }
    return v
}

if childMode {
    files = []
    t0 = time.monotonicMs()
    for it : MakeRows(40000) {
        files.append(it)
    }
    t1 = time.monotonicMs()
    # The temporary listing dies here; its members survive in `files` and
    # every one of them takes the 2->1 purple decrement at this point.
    assert(len(files) == 40000, "adopt count")
    # Settle window: the pending barrier rounds must land here. The collector
    # rate-limits rounds, so give the drain enough wall time to empty the
    # candidate buffer instead of leaving it all to teardown.
    ck = RowChecksum(files)
    t2 = time.monotonicMs()
    assert(ck == 40000 * 2, "checksum: " + str(ck))
    s = 0
    while s < 8 {
        time.sleep(0.2)
        s += 1
    }
    t2b = time.monotonicMs()
    # Recurring shape: re-purple the live members in passes through a
    # container slot overwrite (each store releases the slot's previous
    # value, taking it from 2 references to 1 while `files` still holds it).
    scratch = [void]
    p = 0
    while p < 6 {
        j = 0
        while j < 40000 {
            scratch[0] = files[j]
            j += 1
        }
        p += 1
    }
    t3 = time.monotonicMs()
    assert(RowChecksum(files) == 40000 * 2, "checksum after passes")
    print("TIMING drop_ms=" + str(t1 - t0) + " settle_ms=" + str(t2b - t1) +
        " repurple_ms=" + str(t3 - t2b))
    print("PASS gc/mass-purple-container-drop\n")
} else {
    os.setEnv("AL_MASS_PURPLE_CHILD", "1")
    os.setEnv("AL_GC_STATS", "1")
    # Keep the debug FULL-collector threshold path quiet so the run exercises
    # exactly the production candidate-driven cycle rounds. The purple-drop
    # round assertions need the trial-deletion collector, which the RC-only
    # process default never runs - pin the production collector.
    os.setEnv("AL_GC_MODE", "cycle")
    os.setEnv("AL_GC_THRESHOLD", "600000")
    cmd = %"{sys.executable} {sys.argv[0]} 2>&1"
    text = os.popen(cmd, "r")
    assert(text.contains("PASS gc/mass-purple-container-drop"),
        %"child did not pass:\n{text}")

    dropMs = -1
    settleMs = -1
    repurpleMs = -1
    worstRoundMs = 0
    worstVisited = 0
    roundCount = 0
    for ln : text.split("\n") {
        if ln.contains("TIMING drop_ms=") {
            for f : ln.split(" ") {
                if f.startsWith("drop_ms=") {
                    dropMs = LeadingInt(f.replace("drop_ms=", ""))
                } elif f.startsWith("settle_ms=") {
                    settleMs = LeadingInt(f.replace("settle_ms=", ""))
                } elif f.startsWith("repurple_ms=") {
                    repurpleMs = LeadingInt(f.replace("repurple_ms=", ""))
                }
            }
        }
        if ln.contains("[GCROUND]") {
            roundCount += 1
            for f : ln.split(" ") {
                if f.startsWith("total=") {
                    ms = LeadingInt(f.replace("total=", ""))
                    if ms > worstRoundMs {
                        worstRoundMs = ms
                    }
                } elif f.startsWith("visited=") {
                    v = LeadingInt(f.replace("visited=", ""))
                    if v > worstVisited {
                        worstVisited = v
                    }
                }
            }
        }
    }
    print(%"dropMs={dropMs} settleMs={settleMs} repurpleMs={repurpleMs} rounds={roundCount} worstRoundMs={worstRoundMs} worstVisited={worstVisited}")
    assert(dropMs >= 0, "child TIMING line missing")
    # Structural caps on per-round work, machine-independent. The slice cap
    # bounds a round's candidate count (a mass-drop slice walks ~5 nodes per
    # candidate - about 20k here), and the visited budget bounds the closure
    # of any single candidate with a huge reachable subtree (65536 plus the
    # one-expansion overshoot). Pre-fix a single round walked the whole
    # buffer's closure unbounded (200k+ nodes here).
    assert(worstVisited >= 0 && worstVisited <= 70000,
        %"worst round visited {worstVisited} nodes - unbounded round closure")
    assert(roundCount >= 1, "no GC rounds observed")
    # Caps are machine-tolerant by design: the pure ALang work here is tens of
    # milliseconds; only an unbounded stop-the-world round storm (tens of
    # thousands of visited nodes per round, seconds per round) can breach a
    # ten-second phase. Breach = the guard's red state.
    assert(settleMs >= 0 && settleMs < 10000, %"settle phase took {settleMs}ms")
    assert(repurpleMs >= 0 && repurpleMs < 10000, %"repurple phase took {repurpleMs}ms")
    print("mass purple container drop guard complete")
}
