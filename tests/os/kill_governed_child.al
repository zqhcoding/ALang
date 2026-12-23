#!al
# Child fixture for the os.kill contract: an ungated run may signal the
# interpreter itself; under an enforcing capability policy a real signal
# reaches only the managed children of the run.
import os
import sys

mode = sys.argv[1]

if mode == "ungated" {
    u = os.uname()
    sigurg = 23
    if u["sysname"] == "Darwin" {
        sigurg = 16
    }
    os.kill(os.pid(), sigurg)
    print("SELF-SIGNAL-OK")
    # The ordinary-run contract refuses the process-group and broadcast
    # forms with ValueError; only a positive pid reaches kill(2).
    for target : [0, -1, -999999] {
        threw = false
        try {
            os.kill(target, 15)
        } catch e : ValueError {
            threw = true
        }
        assert(threw, "pid <= 0 must raise ValueError: " + str(target))
    }
    print("NEGATIVE-FORMS-OK")
} else if mode == "probe" {
    # Bare --allow-run keeps the signal-0 self probe available.
    os.kill(os.pid(), 0)
    print("PROBE-OK")
} else {
    h = os.spawnProcess("sleep", ["30"])
    pid = h.pid()
    assert(pid > 0, "spawn must report a child pid")

    g = os.spawnProcess("sleep", ["30"], {"newProcessGroup": true})
    gpid = g.pid()
    os.kill(-gpid, 15)
    assert(g.wait() != 0, "the group signal must terminate the managed child")
    os.kill(pid, 15)
    assert(h.wait() != 0, "the direct signal must terminate the managed child")
    print("KILL-GOVERNED-OK")
}

if mode != "ungated" {
    for target : [os.pid(), 0, -1, 999999, -999999] {
        threw = false
        try {
            os.kill(target, 15)
        } catch e : CapabilityError {
            threw = true
        }
        assert(threw, "this kill target must be refused: " + str(target))
    }
    print("REFUSED-OK")
}
