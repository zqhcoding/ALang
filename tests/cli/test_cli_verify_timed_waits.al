#!al
# Guard: under al verify every timed wait of the language follows the host's
# time advances alone. waitGroup.wait, channelSelect, handle.wait, waitAll,
# a top-level signal wait, pty.read and http timeouts all pass exactly when
# the virtual clock reaches their deadline, never because real time elapsed;
# data that arrives from a real child or server still wakes the wait. Two
# runs with the same advance sequence record identical logs.
import fs
import http
import os
import path
import sys
import time

bin = sys.executable
dir = path.dirName(sys.argv[0])
child = dir + "/verify_child_timed_waits.al"
scratch = os.mkTmpDir()

function SlowHandler(req) {
    time.sleep(1.5)
    return "slow"
}

server = http.server("127.0.0.1", 18455, SlowHandler)
co { server.serve() }
time.sleep(0.3)

function ReadReply(p) {
    buf = ""
    for i : range(100) {
        buf = buf + p.read()
        if buf.find("\n") >= 0 {
            break
        }
        time.sleep(0.02)
    }
    return buf
}

state = {"log": "", "proc": void}

function Advance(ms) {
    # The child logs a step when the step completes and enters its next wait
    # after that log line; a wait measures its deadline from the time it
    # reads on entry. Give the child time to reach the next wait before the
    # clock moves, or a wait entered late would wait for a later time.
    time.sleep(0.05)
    p = state["proc"]
    p.write("{\"id\":1,\"cmd\":\"advanceTime\",\"ms\":" + str(ms) + "}\n")
    reply = ReadReply(p)
    assert(reply.find("\"ok\":true") >= 0, "advanceTime round trip failed: " + reply)
}

# Waits until the child logged a line that starts with the prefix.
function Expect(prefix) {
    for i : range(200) {
        for line : state["log"].split("\n") {
            if line.find(prefix) == 0 {
                return line
            }
        }
        time.sleep(0.02)
        try {
            state["log"] = fs.readFile(scratch + "/out.txt")
        } catch e : OSError {
            state["log"] = state["log"]
        }
    }
    assert(false, "the verification child never logged '" + prefix + "'; log: " + state["log"])
    return ""
}

function ExpectAt(prefix, atMs) {
    line = Expect(prefix)
    assert(line == prefix + " at " + str(atMs), "unexpected step time: '" + line + "' (expected " + str(atMs) + ")")
}

# Lets the child settle, then checks that it logged no line with the prefix.
function ExpectAbsent(prefix) {
    time.sleep(0.15)
    try {
        state["log"] = fs.readFile(scratch + "/out.txt")
    } catch e : OSError {
        state["log"] = state["log"]
    }
    for line : state["log"].split("\n") {
        assert(line.find(prefix) != 0, "the wait passed before the host advanced time to its deadline: " + line)
    }
}

function Drive(outPath) {
    if fs.exists(outPath + ".ready") {
        fs.removeFile(outPath + ".ready")
    }
    if fs.exists(outPath) {
        fs.removeFile(outPath)
    }
    proc = os.spawn([bin, "verify", "--verify-seed=7", "--control=stdio", child, outPath])
    state["proc"] = proc
    state["log"] = ""
    ready = false
    for i : range(200) {
        if fs.exists(outPath + ".ready") {
            ready = true
            break
        }
        time.sleep(0.05)
    }
    assert(ready, "the verification child never started: " + outPath)
    time.sleep(0.2)

    # waitGroup.wait(300): released at 800; the timeout passes at 300.
    Advance(200)
    ExpectAbsent("WG-")
    Advance(100)
    ExpectAt("WG-TIMEOUT", 300)
    Advance(500)
    ExpectAt("WG-DONE", 800)

    # channelSelect: the value arrives at 1300.
    Advance(300)
    ExpectAt("SELECT-EMPTY -1", 1100)
    Advance(200)
    ExpectAt("SELECT-VALUE 0 7", 1300)

    # handle.wait and waitAll: the coroutine finishes at 2300.
    Advance(200)
    ExpectAbsent("WAIT-")
    Advance(100)
    ExpectAt("WAIT-TIMEOUT", 1600)
    Advance(300)
    ExpectAt("WAITALL-TIMEOUT", 1900)
    Advance(400)
    ExpectAt("WAIT-DONE 99", 2300)

    # pty.read: an empty read at the virtual deadline, then real data.
    Advance(300)
    ExpectAt("PTY-EMPTY true", 2600)
    ExpectAt("PTY-DATA true", 2600)

    # Top-level signal wait (no coroutine context); Windows has no SIGWINCH.
    Advance(300)
    if sys.platform != "windows" {
        # Advance only once the child has entered the top-level wait: the
        # wait measures its deadline from the time it reads on entry.
        Expect("SIGNAL-WAIT")
        ExpectAt("SIGNAL false", 2900)
        Advance(300)
    }

    # http: the virtual timeout, then the real answer of the slow server.
    # Without the signal step the request starts one step earlier, so its
    # timeout and the answer land 300 earlier as well.
    httpAt = sys.platform != "windows" ? 3200 : 2900
    ExpectAt("HTTP-TIMEOUT", httpAt)
    ExpectAt("HTTP-OK 200", httpAt)
    Expect("SLEEP-WAIT")
    Advance(200)
    ExpectAt("SLEEP-DONE", httpAt + 200)

    proc.closeStdin()
    assert(proc.wait() == 0, "the verification run failed")
    return fs.readFile(outPath)
}

started = time.monotonicMs()
first = Drive(scratch + "/out.txt")
elapsed = time.monotonicMs() - started
assert(elapsed < 15000, "the virtual waits consumed real time: " + str(elapsed) + "ms")
second = Drive(scratch + "/out.txt")
assert(first == second, "two identical verification runs diverged:\n" + first + "\nvs\n" + second)
fs.removeTree(scratch)
print("PASS cli verify timed waits")
