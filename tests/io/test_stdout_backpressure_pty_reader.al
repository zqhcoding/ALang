#!al
# Test: byte integrity of the `<:` stdout write path under pty backpressure.
#
# SPEC 4.8.1 documents `<:` as standard output; complete delivery of the
# written bytes is the only useful reading of that contract. The filing this
# guard regression-tests observed two failures in the cooperative write path
# (vm.cc WriteStdoutCooperative: fd 1 flipped O_NONBLOCK, short-write loop,
# EAGAIN parks the coroutine with the remainder in coroNativeContext, the
# event loop's StdoutWritableCallback drains and resumes):
#
#   1. TRAILING-WRITE LOSS (was deterministic): the final `<:` before exit
#      vanished in full while the multi-MB payload delivered intact. Root
#      cause: the cooperative writer flips fd 1 to O_NONBLOCK on the first
#      park and never flips it back; on macOS a pty write that succeeds under
#      O_NONBLOCK leaves its bytes in the tty outq until the next kernel
#      transfer, and an immediate process exit discards the un-transferred
#      tail (blocking-mode writes or a flip back to blocking deliver the same
#      bytes; the VM now restores blocking mode and drains parked remainders
#      at shutdown - VM::RestoreStdoutAtExit).
#   2. THROUGHPUT COLLAPSE (misdiagnosed as a VM livelock): under a slow
#      reader the park/drain/resume cycle advances exactly one tty-outq chunk
#      per event - the macOS pty slave outq holds 1024 bytes and a master
#      read pulls at most that much, so throughput = 1024 bytes x the
#      reader's cadence. That is kernel physics, not a lost wakeup: the
#      throttle scenario below is sized so the transfer completes in-budget
#      at the kernel-bound rate, and the rate watchdog now flags only true
#      wedges (progress far below the kernel floor, e.g. a stranded parked
#      writer).
#
# The sibling pty write path is known good: pty:write loops write() until all
# bytes are sent (see test_pty_cjk_write.al in tests/pty), which isolates the
# cooperative-path defects to the stdout print machinery.
#
# Shape: the child bursts fixed 64-byte records ("B" + 9-digit sequence +
# 54-char hex filler, no LF/TAB so the cooked-mode OPOST is a no-op and the
# stream is byte-exact). The parent verifies the exact total length, the
# BEGIN prefix, the END:<total> suffix and every record's sequence number in
# position; on desynchronization it rescans the stream for sequence tokens
# and reports missing/duplicated ranges.
#
# Scenarios (the two ways a real reader produces backpressure):
#   stall    - the parent stops reading entirely for 2 s while the child
#              writes 4 MB; the child parks on EAGAIN with a multi-MB
#              remainder and the tail must still arrive after exit.
#   throttle - the parent sleeps 25 ms between reads; the write path cycles
#              park / drain / resume over 768 KB at the kernel-bound chunk
#              rate (~36 KB/s floor-checked at 60 KB per 5 s window).
#
# Runs from tests/io (the stdout-machinery category; the pty is the
# transport). POSIX-only: the cooperative park is the POSIX backend.
# Repro:  timeout 120 al tests/io/test_stdout_backpressure_pty_reader.al

import fs
import os
import pty
import sys
import time

# POSIX-only: the cooperative stdout park and the pty outq physics this
# guard is calibrated against (outq chunk rate, byte-faithful transport)
# do not exist on Windows -- stdout writes are plain blocking writes and
# ConPTY is not byte-faithful for the markers. Restore the historical
# stdout-park-family SKIP gate (same convention as the other POSIX-only
# io suites).
if sys.platform == "windows" {
    <: "SKIP (POSIX-only): test_stdout_backpressure_pty_reader\n"
    exit(0)
}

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

RecLen = 64                         # "B" + 9 digits + 54 filler chars
ChunkLines = 2048                   # records per `<:` burst (128 KB)

# Scenario payloads: the stall round parks a multi-MB remainder (4 MB), the
# throttle round must complete in-budget at the kernel-bound chunk rate
# (768 KB at ~36 KB/s with the 25 ms reader).
StallLines = 65536
ThrottleLines = 12288

function BuildChild(nLines) {
    dataTotal = 5 + nLines * RecLen
    endLine = "END:" + str(dataTotal)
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
    c += "while seq < " + str(nLines) + " {\n"
    c += "    chunk = \"\"\n"
    c += "    k = 0\n"
    c += "    while k < " + str(ChunkLines) + " {\n"
    c += "        n = seq + k\n"
    c += "        digs = \"000000000\" + str(n)\n"
    c += "        digs = digs[digs.len - 9:]\n"
    c += "        chunk += \"B\" + digs + fillers[n % 16]\n"
    c += "        k += 1\n"
    c += "    }\n"
    c += "    <: chunk\n"
    c += "    seq += " + str(ChunkLines) + "\n"
    c += "}\n"
    c += "<: \"" + endLine + "\"\n"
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
function Verify(tag, acc, nLines) {
    extern Fails
    dataTotal = 5 + nLines * RecLen
    endLine = "END:" + str(dataTotal)
    expectTotal = dataTotal + endLine.len
    if acc.len != expectTotal {
        Check(tag + ": total byte count " + str(acc.len) + " == " + str(expectTotal), false)
    } else {
        Check(tag + ": total byte count", true)
    }
    headOk = acc.len >= 5 && acc[0] == "B" && acc[1] == "E" && acc[2] == "G" &&
        acc[3] == "I" && acc[4] == "N"
    Check(tag + ": BEGIN prefix", headOk)
    tailOk = acc.len >= endLine.len
    if tailOk {
        base = acc.len - endLine.len
        i = 0
        while i < endLine.len {
            if acc[base + i] != endLine[i] {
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
    while s < nLines {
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
    while s < nLines {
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
function RunCase(label, stallMs, throttleMs, nLines, childPath) {
    extern AlBinary
    extern TmpDir
    fs.writeFile(childPath, BuildChild(nLines))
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
        # rate watchdog, kernel-bound: the macOS pty slave outq moves one
        # 1024-byte chunk per master read, so a 25 ms reader tops out near
        # 180 KB per 5 s window; a stranded parked writer (the defect this
        # guard regression-tests) makes near-zero progress. 60 KB per 5 s
        # splits the two with margin on both sides; the tight-reader stall
        # rounds transfer at MB/s and keep the original 100 KB floor.
        rateFloor = 102400
        if throttleMs > 0 {
            rateFloor = 61440
        }
        if acc.len - progressRef < rateFloor && time.timeMs() - progressAt > 5000 {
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
        <: "  " + label + " COLLAPSED: throughput fell below the kernel-bound" +
            " floor (child alive at " + str(acc.len) + " of " +
            str(5 + nLines * RecLen) + " bytes; < 60 KB per 5 s window)\n"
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
    Verify(label, acc, nLines)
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
    RunCase("stall r" + str(round), 2000, 0, StallLines,
        TmpDir + "/_al_stdout_bp_stall_" + str(round) + ".al")
    round += 1
}
round = 1
while round <= 2 {
    RunCase("throttle r" + str(round), 0, 25, ThrottleLines,
        TmpDir + "/_al_stdout_bp_throttle_" + str(round) + ".al")
    round += 1
}

if Fails > 0 {
    <: "RED: stdout byte integrity broken under backpressure (" + str(Fails) +
        " failures)\n"
    exit(1)
}
<: "GREEN: stdout byte integrity held under backpressure\n"
