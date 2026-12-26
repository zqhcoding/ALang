#!al
# Guard: al verify drives a virtual clock, deterministic single executor and
# host-injected random seed. Two runs with the same advance sequence must
# produce identical timing and random values, and virtual sleep must not wait
# real time. The control channel runs over stdio on every platform.
import fs
import os
import path
import sys
import time

bin = sys.executable
dir = path.dirName(sys.argv[0])
scratch = os.mkTmpDir()
child = dir + "/verify_child_clock.al"
out1 = scratch + "/r1.txt"
out2 = scratch + "/r2.txt"

function ReadReply(p) {
    buf = ""
    for i : range(100) {
        chunk = p.read()
        buf = buf + chunk
        if buf.find("\n") >= 0 {
            break
        }
        time.sleep(0.05)
    }
    return buf
}

function Run(outPath) {
    readyPath = outPath + ".ready"
    srv = os.spawn([bin, "verify", "--verify-seed=7", "--verify-epoch-ms=1700000000000", "--control=stdio", child,
                    outPath])
    # The child writes the ready marker and then registers sleep(10); the
    # short settle delay keeps the advance safely behind the registration.
    ready = false
    for i : range(200) {
        if fs.exists(readyPath) {
            ready = true
            break
        }
        time.sleep(0.05)
    }
    assert(ready, "the verify child never started sleeping: " + outPath)
    time.sleep(0.2)
    srv.write("{\"id\":1,\"cmd\":\"advanceTime\",\"ms\":10000}\n")
    reply = ReadReply(srv)
    assert(reply.find("\"ok\":true") >= 0, "advanceTime round trip failed: " + reply)
    # The advance completes the child's virtual sleep, so its run (and the
    # control server) ends by itself.
    srv.closeStdin()
    srv.wait()
    assert(srv.exitCode() == 0, "deterministic run failed: " + str(srv.exitCode()))
}

Run(out1)
Run(out2)

r1 = fs.readFile(out1)
r2 = fs.readFile(out2)
assert(r1 == r2, "two identical verification runs diverged: " + r1 + " vs " + r2)
parts = r1.split(":")
assert(parts[0] == "0", "virtual monotonic clock must start at 0, got " + parts[0])
assert(parts[1] == "10000", "advanceTime(10000) must wake sleep(10), got " + parts[1])
assert(parts[2] == "1700000010000", "virtual wall clock must follow advance, got " + parts[2])

# No real 10-second sleep: the whole drive is a few control round trips.
# Measure a single run through the parent's real clock as a coarse guard.
startMs = time.monotonicMs()
Run(out1)
elapsed = time.monotonicMs() - startMs
assert(elapsed < 5000, "virtual sleep consumed real time: " + str(elapsed) + "ms")
fs.removeTree(scratch)
print("PASS cli verify deterministic")
