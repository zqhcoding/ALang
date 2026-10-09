#!al
# Test: byte integrity of the `<:` stdout write path under pty backpressure.
#
# SPEC 4.8.1 documents `<:` as standard output; complete delivery of the
# written bytes is the only useful reading of that contract. Observed (this
# repro): when the pty reader stalls and the slave-side buffer fills, the
# cooperative stdout write path (vm.cc WriteStdoutCooperative: fd 1 flipped
# O_NONBLOCK, short-write loop, EAGAIN parks the coroutine with the remainder
# in coroNativeContext, the event loop's StdoutWritableCallback drains and
# resumes) breaks in two distinct ways:
#
#   1. TRAILING-WRITE LOSS (deterministic): the final `<:` before exit is
#      silently dropped in full - the parked remainder dies with VM shutdown.
#      Observed as exactly the 11-byte END marker missing while the entire
#      multi-MB payload delivered intact.
#   2. THROUGHPUT COLLAPSE (mid-stream): under sustained slow-read
#      backpressure the park/drain/resume cycle degrades to a byte trickle
#      (~100x slowdown, transfer never completes) - a livelock. In the
#      FreeAccess TUI suite the same machinery additionally showed as
#      intermittent mid-frame corruption and a harness decoder crash on a
#      misaligned UTF-8 continuation.
#
# The sibling pty write path is known good: pty:write loops write() until all
# bytes are sent (see test_pty_cjk_write.al), which isolates the defect to the
# stdout print path.
#
# EXPECTED RED until the VM fix lands: this file is the standing
# reproduction and runs ungated in the suite (run.sh stays red by request);
# once the fix lands it becomes the regression guard.
#
# Shape: the child bursts 64 x 128 KB of fixed 64-byte records ("B" + 9-digit
# sequence + 54-char hex filler, no LF/TAB so the cooked-mode OPOST is a
# no-op and the stream is byte-exact). The parent verifies the exact total
# length, the BEGIN prefix, the END:<total> suffix and every record's
# sequence number in position; on desynchronization it rescans the stream
# for sequence tokens and reports missing/duplicated ranges.
#
# Scenarios (the two ways a real reader produces backpressure):
#   stall    - the parent stops reading entirely for 2 s while the child
#              writes; the child parks on EAGAIN with a multi-MB remainder.
#   throttle - the parent sleeps 50 ms between reads; the write path cycles
#              park / drain / resume for the whole transfer.
#
# Repro:  timeout 120 al tests/pty/test_pty_stdout_backpressure.al

import fs
import os
import pty
import sys
import time

Fails = 0

function Check(name, cond) {
    extern Fails
    if cond {
        <: "PASS: " + name + "\n"
    } else {
        Fails += 1
        <: "FAIL: " + name + "\n"
    }
}

AlBinary = os.getEnv("AL_TEST_BIN")
if AlBinary == void || AlBinary.len == 0 {
    AlBinary = sys.executable
}

TmpDir = os.getEnv("TMPDIR")
if TmpDir == void || TmpDir.len == 0 {
    TmpDir = os.getEnv("TEMP")
}
if TmpDir == void || TmpDir.len == 0 {
    TmpDir = os.getEnv("TMP")
}
if TmpDir == void || TmpDir.len == 0 {
    TmpDir = "/tmp"
}

NLines = 131072                     # 64 x 2048 records
RecLen = 64                         # "B" + 9 digits + 54 filler chars
DataTotal = 5 + NLines * RecLen     # "BEGIN" + records
EndLine = "END:" + str(DataTotal)

function BuildChild() {
    c = "# generated: bursts fixed 64-byte records through the stdout write path\n"
    c += "import sys\n"
    c += "\n"
    c += "hexd = \"0123456789abcdef\"\n"
    c += "# 16 distinct 54-char fillers, keyed by seq % 16; lowercase hex so a\n"
    c += "# filler byte can never be mistaken for a record start ('B').\n"
    c += "fillers = []\n"
    c += "v = 0\n"
    c += "while v < 16 {\n"
    c += "    f = \"\"\n"
    c += "    j = 0\n"
    c += "    while j < 54 {\n"
    c += "        f += hexd[(v * 7 + j * 3) % 16]\n"
    c += "        j += 1\n"
    c += "    }\n"
    c += "    fillers.append(f)\n"
    c += "    v += 1\n"
    c += "}\n"
    c += "<: \"BEGIN\"\n"
    c += "seq = 0\n"
    c += "while seq < 131072 {\n"
    c += "    chunk = \"\"\n"
    c += "    k = 0\n"
    c += "    while k < 2048 {\n"
    c += "        n = seq + k\n"
    c += "        digs = \"000000000\" + str(n)\n"
    c += "        digs = digs[digs.len - 9:]\n"
    c += "        chunk += \"B\" + digs + fillers[n % 16]\n"
    c += "        k += 1\n"
    c += "    }\n"
    c += "    <: chunk\n"
    c += "    seq += 2048\n"
    c += "}\n"
    c += "<: \"" + EndLine + "\"\n"
    c += "exit(0)\n"
    return c
}

# Extract every record-start token ("B" + 9 digits) as a sequence number.
# A token needs the digit run and a trailing filler char, so false positives
# inside fillers are impossible (fillers are lowercase hex, 'B' is not).
function ScanSeqs(acc) {
    seen = {}
    n = acc.len
    i = 5                            # skip "BEGIN"
    while i + 10 <= n {
        if acc[i] == "B" {
            ok = true
            v = 0
            k = 1
            while k <= 9 {
                d = acc[i + k]
                if d < "0" || d > "9" {
                    ok = false
                    break
                }
                v = v * 10 + int(d)
                k += 1
            }
            if ok {
                if !seen.has(v) {
                    seen[v] = 0
                }
                seen[v] += 1
                i += 64
                continue
            }
        }
        i += 1
    }
    return seen
}

# Byte-exact verification of one captured stream. Reports and counts
# failures itself; the caller exits non-zero when Fails > 0.
function Verify(tag, acc) {
    extern Fails
    expectTotal = DataTotal + EndLine.len
    if acc.len != expectTotal {
        Check(tag + ": total byte count " + str(acc.len) + " == " + str(expectTotal), false)
    } else {
        Check(tag + ": total byte count", true)
    }
    headOk = acc.len >= 5 && acc[0] == "B" && acc[1] == "E" && acc[2] == "G" &&
        acc[3] == "I" && acc[4] == "N"
    Check(tag + ": BEGIN prefix", headOk)
    tailOk = acc.len >= EndLine.len
    if tailOk {
        base = acc.len - EndLine.len
        i = 0
        while i < EndLine.len {
            if acc[base + i] != EndLine[i] {
                tailOk = false
                break
            }
            i += 1
        }
    }
    Check(tag + ": END suffix", tailOk)

    # positional walk: the record at line k must carry sequence number k
    pos = 5
    walkOk = true
    badOff = -1
    badWant = ""
    badGot = ""
    s = 0
    while s < NLines {
        if pos + 10 > acc.len {
            walkOk = false
            badOff = pos
            badWant = "record " + str(s)
            badGot = "stream ends"
            break
        }
        if acc[pos] != "B" {
            walkOk = false
            badOff = pos
            badWant = "record " + str(s)
            badGot = "no 'B' at offset"
            break
        }
        v = 0
        k = 1
        while k <= 9 {
            d = acc[pos + k]
            if d < "0" || d > "9" {
                walkOk = false
                badOff = pos
                badWant = "record " + str(s)
                badGot = "non-digit in seq"
                break
            }
            v = v * 10 + int(d)
            k += 1
        }
        if !walkOk {
            break
        }
        if v != s {
            walkOk = false
            badOff = pos
            badWant = "record " + str(s)
            badGot = "found seq " + str(v)
            break
        }
        pos += RecLen
        s += 1
    }
    Check(tag + ": positional walk", walkOk)
    if !walkOk {
        <: "  " + tag + " first divergence at offset " + str(badOff) + ": want " +
            badWant + ", got " + badGot + "\n"
        lo = badOff - 16
        if lo < 0 {
            lo = 0
        }
        hi = badOff + 80
        if hi > acc.len {
            hi = acc.len
        }
        <: "  " + tag + " window[" + str(lo) + ":" + str(hi) + "]: " + acc[lo:hi] + "\n"
    }

    # token census: exactly one occurrence of every sequence number
    seen = ScanSeqs(acc)
    missing = []
    dup = []
    s = 0
    while s < NLines {
        if !seen.has(s) {
            missing.append(s)
        } else if seen[s] > 1 {
            dup.append(s)
        }
        s += 1
    }
    Check(tag + ": seq census (" + str(missing.len) + " missing, " +
        str(dup.len) + " duplicated)", missing.len == 0 && dup.len == 0)
    if missing.len > 0 {
        a = 0
        line = "  " + tag + " missing seqs:"
        while a < missing.len && a < 8 {
            line += " " + str(missing[a])
            a += 1
        }
        <: line + "\n"
    }
    if dup.len > 0 {
        a = 0
        line = "  " + tag + " duplicated seqs:"
        while a < dup.len && a < 8 {
            line += " " + str(dup[a])
            a += 1
        }
        <: line + "\n"
    }
    return void
}

# Spawns the child, applies the scenario's reader discipline, verifies.
# StallMs: silent no-read window after BEGIN (drives a deep single park).
# ThrottleMs: sleep between reads (cycles park / drain / resume).
function RunCase(label, stallMs, throttleMs, childPath) {
    extern AlBinary
    extern TmpDir
    fs.writeFile(childPath, BuildChild())
    p = pty.spawn([AlBinary, childPath], 30, 120)

    acc = ""
    deadline = time.timeMs() + 10000
    booted = false
    while time.timeMs() < deadline {
        chunk = p.readBytes(65536)
        if chunk.len > 0 {
            acc += chunk.decode()
            if acc.len >= 5 && acc[0] == "B" && acc[1] == "E" && acc[2] == "G" &&
                acc[3] == "I" && acc[4] == "N" {
                booted = true
                break
            }
        } else {
            if !p.poll() {
                break
            }
            time.sleep(0.02)
        }
    }
    Check(label + ": child booted (BEGIN seen)", booted)

    if stallMs > 0 {
        time.sleep(stallMs / 1000.0)
    }

    deadline = time.timeMs() + 60000
    exited = false
    collapsed = false
    wedged = false
    lastLen = acc.len
    lastChange = time.timeMs()
    progressRef = acc.len
    progressAt = time.timeMs()
    while time.timeMs() < deadline {
        # rate watchdog: a healthy transfer moves >= 1 MB per 5 s under this
        # reader; a collapsed one crawls (tens of KB per 5 s) without ever
        # finishing. Also catches a full silence wedge.
        if acc.len - progressRef < 102400 && time.timeMs() - progressAt > 5000 {
            collapsed = true
            break
        }
        if time.timeMs() - progressAt > 5000 {
            progressRef = acc.len
            progressAt = time.timeMs()
        }
        chunk = p.readBytes(65536)
        if chunk.len > 0 {
            acc += chunk.decode()
            lastLen = acc.len
            lastChange = time.timeMs()
            if throttleMs > 0 {
                time.sleep(throttleMs / 1000.0)
            }
        } else {
            if !p.poll() {
                # final peek after exit; then stop
                chunk = p.readBytes(65536)
                if chunk.len > 0 {
                    acc += chunk.decode()
                    lastChange = time.timeMs()
                    continue
                }
                exited = true
                break
            }
            if acc.len == lastLen && time.timeMs() - lastChange > 10000 {
                wedged = true
                break
            }
            time.sleep(0.02)
        }
    }
    Check(label + ": child finished in time", exited)
    if wedged {
        <: "  " + label + " WEDGED: parked stdout write never resumed" +
            " (no bytes for 10 s, child alive at " + str(acc.len) + " bytes)\n"
    }
    if collapsed {
        <: "  " + label + " COLLAPSED: throughput fell to a trickle" +
            " (child alive at " + str(acc.len) + " of " + str(DataTotal) +
            " bytes; < 100 KB per 5 s window)\n"
    }
    if !exited && !wedged && !collapsed {
        <: "  " + label + " drain timeout state: acc.len=" + str(acc.len) +
            " lastLen=" + str(lastLen) + " silentMs=" +
            str(time.timeMs() - lastChange) + " pollAlive=" + str(p.poll()) + "\n"
    }

    rc = -1
    if exited {
        rc = p.wait()
    }
    Check(label + ": child exit 0", rc == 0)
    Verify(label, acc)
    p.close()

    removed = true
    try {
        fs.removeFile(childPath)
    } catch e {
        removed = false
        <: "  (temp child left behind: " + childPath + ")\n"
    }
    Check(label + ": temp child removed", removed)
}

round = 1
while round <= 3 {
    RunCase("stall r" + str(round), 2000, 0,
        TmpDir + "/_al_stdout_bp_stall_" + str(round) + ".al")
    round += 1
}
round = 1
while round <= 2 {
    RunCase("throttle r" + str(round), 0, 50,
        TmpDir + "/_al_stdout_bp_throttle_" + str(round) + ".al")
    round += 1
}

if Fails > 0 {
    <: "RED: stdout byte integrity broken under backpressure (" + str(Fails) +
        " failures) - reproduction confirmed\n"
    exit(1)
}
<: "GREEN: stdout byte integrity held under backpressure\n"
