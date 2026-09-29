#!al
# Test: stdin delivery to a raw-mode reader while the event loop is fully
# stalled (Windows).
#
# Regression guard for the loop's tail stdin poll. With no runnable coroutine
# the pump blocks in the event loop, where a periodic kick timer stops the
# loop on every blocking iteration so the scheduler gets a look-in. WSAPoll
# cannot watch non-socket handles, so the loop's own stdin poll is the only
# delivery path; when a stop flag from that timer vetoes the poll, a coroutine
# already parked on readRaw never sees bytes that have reached the pipe and
# the child livelocks on stop/wakeup/re-enter with its input undelivered.
#
# The child is a flat script whose main coroutine is the reader, so the pump
# is always fully stalled while input is pending. Every case first lets the
# stall establish - that idle window is the point: a byte written before the
# stop/wakeup cycle settles can still be delivered by the pre-stall path and
# proves nothing. Bytes then go out one at a time and as single multi-byte
# bursts, because a real keypress arrives as one sequence and a paste as a
# longer one.
#
# ConPTY interleaves its own mode-sync sequences on the input side, so the
# child is a protocol partner: it accumulates every byte it reads and reports
# success only when the payload appears, in order, as the trailing window of
# what it received. Bytes the terminal injected itself can therefore neither
# satisfy nor fail a case.

import fs
import os
import pty
import sys
import time

if sys.platform != "windows" {
    <: "SKIP: Windows-only test (fully-stalled stdin delivery)\n"
    exit(0)
}

fails = 0
function check(name, cond) {
    extern fails
    if cond {
        <: "PASS: " + name + "\n"
    } else {
        fails = fails + 1
        <: "FAIL: " + name + "\n"
    }
}

alBinary = os.getEnv("AL_TEST_BIN")
if alBinary == void || alBinary.len == 0 {
    alBinary = sys.executable
}

tmpDir = os.getEnv("TMPDIR")
if tmpDir == void || tmpDir.len == 0 {
    tmpDir = os.getEnv("TEMP")
}
if tmpDir == void || tmpDir.len == 0 {
    tmpDir = os.getEnv("TMP")
}
if tmpDir == void || tmpDir.len == 0 {
    tmpDir = "C:/tmp"
}

function joinInts(xs) {
    out = ""
    i = 0
    while i < xs.len {
        if i > 0 {
            out = out + ","
        }
        out = out + str(xs[i])
        i = i + 1
    }
    return out
}

function buildChild(ords) {
    c = "import time\n"
    c = c + "expect = [" + joinInts(ords) + "]\n"
    c = c + "limitMs = 10000\n"
    c = c + "\n"
    c = c + "function matches(got, want) {\n"
    c = c + "    n = want.len\n"
    c = c + "    if got.len < n {\n"
    c = c + "        return false\n"
    c = c + "    }\n"
    c = c + "    off = got.len - n\n"
    c = c + "    i = 0\n"
    c = c + "    while i < n {\n"
    c = c + "        if got[off + i] != want[i] {\n"
    c = c + "            return false\n"
    c = c + "        }\n"
    c = c + "        i = i + 1\n"
    c = c + "    }\n"
    c = c + "    return true\n"
    c = c + "}\n"
    c = c + "\n"
    c = c + "setRawMode(true)\n"
    c = c + "<: \"READY\\n\"\n"
    c = c + "got = []\n"
    c = c + "start = time.timeMs()\n"
    c = c + "while true {\n"
    c = c + "    if time.timeMs() - start > limitMs {\n"
    c = c + "        <: \"MISS got=\" + got.join(\",\") + \"\\n\"\n"
    c = c + "        setRawMode(false)\n"
    c = c + "        exit(4)\n"
    c = c + "    }\n"
    c = c + "    b = readRaw(1)\n"
    c = c + "    if b == void {\n"
    c = c + "        continue\n"
    c = c + "    }\n"
    c = c + "    got.append(ord(b))\n"
    c = c + "    if matches(got, expect) {\n"
    c = c + "        <: \"MATCH got=\" + got.join(\",\") + \"\\n\"\n"
    c = c + "        setRawMode(false)\n"
    c = c + "        exit(0)\n"
    c = c + "    }\n"
    c = c + "}\n"
    return c
}

# chunk: how many bytes go out per write. idleMs: how long the stall is left
# to establish before the first write.
function runCase(label, ords, chunk, idleMs, childPath) {
    extern alBinary
    fs.writeFile(childPath, buildChild(ords))
    p = pty.spawn([alBinary, childPath], 24, 80)

    acc = ""
    sawReady = false
    deadline = time.timeMs() + 10000
    while time.timeMs() < deadline {
        c = p.read(200)
        if c != "" {
            acc = acc + c
        }
        if acc.contains("READY") {
            sawReady = true
            break
        }
    }
    check(label + ": reader ready", sawReady)
    if !sawReady {
        p.close()
        return
    }

    # Let the stall establish. A byte written before the stop/wakeup cycle
    # settles can still be delivered by the pre-stall path, which is not what
    # this test exercises.
    t0 = time.timeMs()
    while time.timeMs() - t0 < idleMs {
        c = p.read(200)
        if c != "" {
            acc = acc + c
        }
    }

    n = ords.len
    i = 0
    while i < n {
        take = chunk
        if i + take > n {
            take = n - i
        }
        payload = ""
        k = 0
        while k < take {
            payload = payload + chr(ords[i + k])
            k = k + 1
        }
        # A successful write only means the bytes reached the pty, and the
        # parent cannot tell them apart from what the terminal injects, so
        # delivery is judged by the reader's own report. pty:write raises
        # OSError when the pty is already closed.
        wrote = true
        try {
            p.write(payload)
        } catch e {
            wrote = false
            <: "  (write failed: " + type(e).name + ")\n"
        }
        i = i + take
        if !wrote {
            break
        }
    }

    sawEnd = acc.contains("MATCH") || acc.contains("MISS")
    dl = time.timeMs() + 12000
    while !sawEnd && time.timeMs() < dl {
        c = p.read(200)
        if c != "" {
            acc = acc + c
        }
        sawEnd = acc.contains("MATCH") || acc.contains("MISS")
    }
    check(label + ": payload delivered in order", acc.contains("MATCH"))
    if !sawEnd {
        <: "  child output: " + acc + "\n"
    }

    rc = 2
    if sawEnd {
        rc = p.wait()
    }
    check(label + ": child exit 0", rc == 0)
    p.close()

    # The child is reaped by now, so its handle lock is gone; a failure here
    # means the temp script leaked.
    removed = true
    try {
        fs.removeFile(childPath)
    } catch e {
        removed = false
        <: "  (temp child left behind: " + childPath + ")\n"
    }
    check(label + ": temp child removed", removed)
}

# 65..70 = "ABCDEF", one byte per write.
runCase("bytewise, no stall wait", [65, 66, 67, 68, 69, 70], 1, 0,
        tmpDir + "/_al_stalled_bytewise_child.al")
# 27,91,65 = ESC [ A: one keypress in one write, the shape that stranded a
# real terminal.
runCase("keypress burst, no stall wait", [27, 91, 65], 3, 0,
        tmpDir + "/_al_stalled_keypress_child.al")
# The stall has settled, so every pass runs behind an already-set stop flag.
runCase("bytewise after stall", [65, 66, 67, 68, 69, 70], 1, 1500,
        tmpDir + "/_al_stalled_bytewise_late_child.al")
runCase("keypress burst after stall", [27, 91, 65], 3, 1500,
        tmpDir + "/_al_stalled_keypress_late_child.al")
# A paste-sized chunk arriving long after the stall.
runCase("8-byte burst after stall", [65, 66, 67, 68, 69, 70, 71, 72], 8, 1500,
        tmpDir + "/_al_stalled_paste_child.al")

<: "PASS: stdin reaches a raw-mode reader while the event loop is stalled\n"
if fails > 0 { exit(1) }
