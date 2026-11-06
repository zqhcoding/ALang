#!al
# Guard (cycle-round budget under a huge single-container fanout): the visited
# budget bounds a round's closure walk only if the per-child visit checks it.
# A container with hundreds of thousands of direct children (a search index, a
# terminal line buffer) purpled once must not turn one candidate into a
# several-hundred-thousand-node stop-the-world walk: the round must truncate
# at the budget (alive-biased - skipped children just keep their external
# margin, so a live graph can never be freed by truncation). The child also
# reclaims a small genuine cycle in the same run, proving truncation did not
# disable island reclamation. The parent spawns the child with the GC stats
# trace on and asserts the per-round visited cap and the island reclaim.
import os
import sys
import time

childMode = os.getEnv("AL_BIG_FANOUT_CHILD", "") == "1"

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

function MakeCycle() {
    # Two dicts referencing each other; both locals die at return, so each
    # takes the 2 -> 1 purple decrement while its partner still holds one
    # unit - a genuine rc-positive island queued behind the big dict's
    # truncating closure in the same round window.
    a = {}
    b = {}
    a["other"] = b
    b["other"] = a
}

if childMode {
    # One dict with 300k direct GC children (string values).
    big = {}
    i = 0
    while i < 300000 {
        big["k" + str(i)] = "v" + str(i)
        i += 1
    }
    keep = {"data": big}
    # Purple the big dict: a second reference dies, taking it 2 -> 1.
    tmp = [big]
    tmp[0] = void
    MakeCycle()
    # Settle window: paced rounds must land here (rate-limited drain).
    s = 0
    while s < 12 {
        time.sleep(0.2)
        s += 1
    }
    print("PASS gc/big-container-fanout\n")
} else {
    os.setEnv("AL_BIG_FANOUT_CHILD", "1")
    # The guard asserts round-truncated attribution and island reclamation -
    # both live in the trial-deletion collector, which the RC-only process
    # default never runs. Pin the opt-in production collector.
    os.setEnv("AL_GC_MODE", "cycle")
    os.setEnv("AL_GC_STATS", "1")
    os.setEnv("AL_GC_THRESHOLD", "600000")
    cmd = %"{sys.executable} {sys.argv[0]} 2>&1"
    text = os.popen(cmd, "r")
    assert(text.contains("PASS gc/big-container-fanout"),
        %"child did not pass:\n{text}")

    worstVisited = 0
    roundCount = 0
    islandTotal = 0
    for ln : text.split("\n") {
        if ln.contains("[GCROUND]") {
            roundCount += 1
            for f : ln.split(" ") {
                if f.startsWith("visited=") {
                    v = LeadingInt(f.replace("visited=", ""))
                    if v > worstVisited {
                        worstVisited = v
                    }
                } elif f.startsWith("island=") {
                    islandTotal += LeadingInt(f.replace("island=", ""))
                }
            }
        }
    }
    # Budget cap: one round may never walk past the visited budget plus the
    # small entry overshoot, no matter how large a single container's fanout
    # is (pre-fix a 300k-entry dict produced a ~300k-node single round).
    assert(worstVisited <= 70000,
        %"worst round visited {worstVisited} nodes - unbounded per-walk fanout")
    assert(roundCount >= 1, "no GC rounds observed")
    # The small cycle must still be reclaimed: truncation is alive-biased and
    # must not stop island verdicts on bounded closures.
    assert(islandTotal >= 2,
        %"small cycle not reclaimed (island total {islandTotal})")
    print("big container fanout guard complete")
}
