#!al
# SPEC 16.10 os.kill: the ordinary-run argument contract. A positive pid
# keeps the kill(2) semantics (signal 0 probes existence), pid 0 and every
# negative pid raise ValueError because the process-group and broadcast
# forms reach processes the run does not own, and a governed run reserves
# the -pgid form for a managed child process group (covered by the
# capability tests under tests/os/).
import os
import sys

if sys.platform == "windows" {
    print("SKIP os.kill forms on Windows")
} else {
    assert(os.pid() > 0)
    os.kill(os.pid(), 0)

    for target : [0, -1, -12345] {
        threw = false
        try {
            os.kill(target, 15)
        } catch e : ValueError {
            threw = true
        }
        assert(threw, "pid <= 0 must raise ValueError: " + str(target))
    }

    threw = false
    try {
        os.kill(0, 0)
    } catch e : ValueError {
        threw = true
    }
    assert(threw, "signal 0 does not bypass the pid form check")

    threw = false
    try {
        os.kill(2147483647, 0)
    } catch e : FileNotFoundError {
        threw = true
    }
    assert(threw, "an unknown positive pid must raise FileNotFoundError")

    threw = false
    try {
        os.kill("self", 15)
    } catch e : TypeError {
        threw = true
    }
    assert(threw, "a non-int pid must raise TypeError")
    print("PASS os.kill pid forms")
}
