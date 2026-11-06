#!al
# Guard (rc reclamation without the collector): the process default runs no
# collector at all - every requested round is a drain-only body and a
# refcount-positive island would be retained until exit. Everything the VM
# creates through its own mechanics must therefore die edge-by-edge through
# the ordinary refcount path: abandoned coroutines (yield-parked, handle
# dropped, later completed by the starvation valve), joined coroutines,
# deep return chains handing containers through nested frames, escaping
# closures carrying their upvalue captures, exception values, transient
# iterators, and module-namespace attribute writes.
#
# The parent spawns the child with the stats trace on, then asserts the round dispatcher never ran a collect or
# mark-sweep body, every round reports zero island reclaims, and the live
# heap returns to its baseline after the final drain - a leaking frame,
# coroutine stack, upvalue holder or iterator would accumulate thousands of
# objects per pass instead.
import os
import sys
import time

childMode = os.getEnv("AL_RC_MECHANICS_CHILD", "") == "1"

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
    import math as churnmod

    function AbandonedWorker(id) {
        data = []
        j = 0
        while j < 30 {
            data.append("abandon_" + str(id) + "_" + str(j))
            if j % 10 == 0 {
                yield
            }
            j += 1
        }
        return data.len
    }

    function JoinWorker(n) {
        data = []
        j = 0
        while j < 10 {
            data.append("join_" + str(j) + "_" + str(n))
            j += 1
        }
        return data.len
    }

    function DeepChain(d, depth) {
        # Each nested call builds a container and hands it up through the
        # returning frames: the frame graphs die on return, the chain dies
        # with the pass.
        node = {"v": d}
        if depth > 0 {
            node["child"] = DeepChain(d + 1, depth - 1)
        }
        return node
    }

    function MakeCloser(n) {
        # The closure escapes; its captured container must die with it.
        data = []
        i = 0
        while i < 20 {
            data.append("closer_" + str(i) + "_" + str(n))
            i += 1
        }
        function Get() {
            return data.len
        }
        return Get
    }

    sample = {}
    i = 0
    while i < 500 {
        sample["k" + str(i)] = i
        i += 1
    }
    sampleList = []
    i = 0
    while i < 500 {
        sampleList.append("s" + str(i))
        i += 1
    }
    sampleStr = ""
    i = 0
    while i < 8 {
        sampleStr += "abcdefghijklmnopqrstuvwxyz0123456789"
        i += 1
    }

    pass_ = 0
    while pass_ < 5 {
        i = 0
        while i < 2000 {
            c = co AbandonedWorker(i % 40)
            i += 1
        }
        i = 0
        while i < 500 {
            c = co JoinWorker(i)
            r = c.result
            if r != 10 {
                error "join worker result mismatch"
            }
            i += 1
        }
        i = 0
        while i < 200 {
            node = DeepChain(i, 24)
            if node["child"]["child"]["v"] != i + 2 {
                error "deep chain value mismatch"
            }
            i += 1
        }
        i = 0
        while i < 1000 {
            f = MakeCloser(i)
            if f() != 20 {
                error "closure capture mismatch"
            }
            i += 1
        }
        i = 0
        while i < 1000 {
            try {
                throw "payload-" + str(i)
            } catch e {
                if !str(e).startsWith("payload-") {
                    error "exception payload mismatch"
                }
            }
            i += 1
        }
        i = 0
        seen = 0
        while i < 50 {
            for kv : sample {
                seen += 1
            }
            for x : sampleList {
                seen += 1
            }
            for ch : sampleStr {
                seen += 1
            }
            i += 1
        }
        if seen != 50 * (sample.len + sampleList.len + sampleStr.len) {
            error "iteration count mismatch"
        }
        i = 0
        while i < 500 {
            setattr(churnmod, "guardpad" + str(i % 50), i)
            i += 1
        }
        time.sleep(1.5)
        pass_ += 1
    }
    # Final drain so the last pass's abandoned coroutines complete (the
    # starvation valve re-runs yield-parked frames after two seconds) and
    # every transient reaches its release.
    time.sleep(6.0)
    print("PASS gc/vm-mechanics-rc\n")
} else {
    os.setEnv("AL_RC_MECHANICS_CHILD", "1")
    # The subject is the RC-only reclamation path itself, so the mode is
    # pinned rather than inherited: per-test pins win over the suite's
    # round environment, keeping the assertions valid in both gate passes.
    os.setEnv("AL_GC_MODE", "rc")
    os.setEnv("AL_GC_STATS", "1")
    os.setEnv("AL_GC_THRESHOLD", "150000")
    cmd = %"{sys.executable} {sys.argv[0]} 2>&1"
    text = os.popen(cmd, "r")
    assert(text.contains("PASS gc/vm-mechanics-rc"),
        %"child did not pass:\n{text}")

    liveFirst = -1
    liveLast = -1
    roundCount = 0
    collectRounds = 0
    islandTotal = 0
    lives = []
    for ln : text.split("\n") {
        if ln.contains("[GCROUND]") {
            roundCount += 1
            if ln.contains("kind=collect") || ln.contains("kind=full") {
                collectRounds += 1
            }
            for f : ln.split(" ") {
                if f.startsWith("island=") {
                    islandTotal += LeadingInt(f.replace("island=", ""))
                }
            }
        } elif ln.contains("[GCSTATS]") {
            for f : ln.split(" ") {
                if f.startsWith("live=") {
                    v = LeadingInt(f.replace("live=", ""))
                    lives.append(v)
                    if liveFirst < 0 {
                        liveFirst = v
                    }
                    liveLast = v
                }
            }
        }
    }
    assert(roundCount >= 5, %"no rounds observed ({roundCount})")
    assert(collectRounds == 0,
        %"collector body ran under the rc pin ({collectRounds} rounds)")
    assert(islandTotal == 0, %"unexpected island reclaims ({islandTotal})")
    assert(liveFirst > 0, "no live samples observed")
    # The live series is a sawtooth under the allocation-threshold rounds:
    # every sample sits between the settled baseline (just after a round's
    # prune) and that baseline plus up to one full threshold of newborn
    # backlog. The leak signal is therefore the TROUGH of the series, not
    # any single sample: a leaking shape raises the trough pass over pass.
    # Split the series in halves and require the second-half trough to stay
    # within a small margin of the first-half trough - monotonic retention
    # from any VM-mechanics shape (thousands of objects per pass) breaks
    # this, sawtooth and settle-churn residue do not.
    n = lives.len
    assert(n >= 8, %"too few live samples ({n})")
    half = n / 2
    troughA = -1
    i = 0
    while i < half {
        if troughA < 0 || lives[i] < troughA {
            troughA = lives[i]
        }
        i += 1
    }
    troughB = -1
    while i < n {
        if troughB < 0 || lives[i] < troughB {
            troughB = lives[i]
        }
        i += 1
    }
    assert(troughB - troughA <= 15000,
        %"live trough climbed across passes ({troughA} -> {troughB})")
    print("vm mechanics rc guard complete")
}
