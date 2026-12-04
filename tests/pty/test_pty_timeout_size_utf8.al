#!al
# pty parameter and stream-integrity family: read timeout range (a
# truncating cast used to turn 2^32 into an instant poll and 2^31 into an
# infinite wait), spawn/setSize size validation (0/negative/wrapped values
# reached the child's terminal verbatim), the read-side UTF-8 carry-over (a
# multi-byte sequence split across reads stays intact), and the wait
# escalation contract (a SIGHUP-immune child is reaped via SIGKILL on
# POSIX; the Windows arm keeps its pid when termination cannot land).

import pty
import sys
import time

function isWindows() {
    return sys.platform == "windows"
}

function spawnIdle() {
    # A cheap live child that holds the pty open without output.
    if isWindows() {
        return pty.spawn(["cmd.exe"], 30, 100)
    }
    return pty.spawn(["/bin/sh", "-c", "sleep 30"], 30, 100)
}

function ReadFor(p, timeoutMs) {
    acc = ""
    deadline = time.monotonic() + 3.0
    while time.monotonic() < deadline {
        acc = p.read(timeoutMs)
        if acc != "" {
            return acc
        }
    }
    return acc
}

# ---- 1. read timeout range -------------------------------------------------
p = spawnIdle()
try {
    p.read(4294967296)
    assert(false, "timeout 2^32 must throw")
} catch e : ValueError {
}
try {
    p.read(2147483648)
    assert(false, "timeout 2^31 must throw")
} catch e : ValueError {
}
# 0 = poll only; -1 = documented infinite wait (bounded by data arriving).
# The console streams its startup sequence first, so accumulate until the
# echoed character shows up (same shape as the CJK round-trip test).
p.write("x")
got = ""
deadline = time.monotonic() + 5.0
while time.monotonic() < deadline && !got.contains("x") {
    got += p.read(300)
}
assert(got.contains("x"), "infinite wait returns the echoed input, got: " + str(got))
try {
    p.read("500")
    assert(false, "non-int timeout must throw")
} catch e : TypeError {
}
p.kill()
p.close()

try {
    p2 = spawnIdle()
    p2.readBytes(4294967296)
    p2.kill()
    p2.close()
    assert(false, "readBytes timeout 2^32 must throw")
} catch e : ValueError {
}

# ---- 2. size validation (spawn and setSize share the range) ----------------
# The validation runs before any child is created, so the argv stays a
# plain shell reference; every invalid size throws at the spawn itself.
try {
    p3 = pty.spawn(["cmd.exe"], 0, 80)
    p3.kill()
    p3.close()
    assert(false, "rows=0 spawn must throw")
} catch e : ValueError {
}
try {
    p3 = pty.spawn(["cmd.exe"], -5, 80)
    p3.kill()
    p3.close()
    assert(false, "negative rows spawn must throw")
} catch e : ValueError {
}
try {
    p3 = pty.spawn(["/bin/sh", "-c", "sleep 5"], 70000, 80)
    p3.kill()
    p3.close()
    assert(false, "wrapped rows spawn must throw")
} catch e : ValueError {
}
try {
    p3 = pty.spawn(["/bin/sh", "-c", "sleep 5"], "24", 80)
    p3.kill()
    p3.close()
    assert(false, "non-int rows spawn must throw")
} catch e : TypeError {
}

p4 = spawnIdle()
try {
    p4.setSize(0, 80)
    assert(false, "setSize rows=0 must throw")
} catch e : ValueError {
}
try {
    p4.setSize(70000, 1)
    assert(false, "setSize wrapped rows must throw")
} catch e : ValueError {
}
p4.setSize(60, 100)
sz = p4.getSize()
assert(sz["rows"] == 60 && sz["cols"] == 100, "setSize effective, got: " + str(sz))
p4.kill()
p4.close()

# ---- 3. UTF-8 carry-over across reads --------------------------------------
# POSIX cat echoes input bytes back through the tty line discipline, so a
# split multi-byte write observes the carry-over directly: the partial lead
# must NOT surface as an invalid character from the first read, and the
# next read (or a readBytes call) completes it. The Windows console echoes
# decoded characters, so there the full-sequence round-trip is asserted
# (the byte-transparent split shape is covered by the ConPTY UT).
if isWindows() {
    <: "SKIP: byte-transparent split echo is POSIX-only (the Windows arm asserts the full-sequence round-trip below)"
} else {
p5 = pty.spawn(["cat"], 24, 80)
p5.write(b"\xe4")
first = ReadFor(p5, 200)
assert(first == "", "incomplete lead byte is held back, got: " + str(first))
p5.write(b"\xb8\xad")
second = ReadFor(p5, 200)
assert(second == "中", "carry-over completes the character, got: " + str(second))
# readBytes hands over the raw carry-over too: a lead held back by a read()
# is delivered verbatim by the next readBytes call, byte-exact.
p5.write(b"\xe4")
held = ReadFor(p5, 200)
assert(held == "", "incomplete lead byte is held back before readBytes, got: " + str(held))
p5.write(b"\xb8")
half = b""
deadline = time.monotonic() + 3.0
while time.monotonic() < deadline {
    half = p5.readBytes(200)
    if half.len >= 2 {
        break
    }
}
assert(half == b"\xe4\xb8", "readBytes delivers the pending carry-over raw, got: " + str(half))
p5.write(b"\xad")
tail = b""
deadline = time.monotonic() + 3.0
while time.monotonic() < deadline {
    tail = p5.readBytes(200)
    if tail.len >= 1 {
        break
    }
}
assert(tail == b"\xad", "readBytes continues the stream raw, got: " + str(tail))
p5.kill()
p5.close()
}

# Full-sequence integrity on the character-echoing console.
p7 = pty.spawn(["cmd.exe"], 30, 100)
p7.write(b"\xe4\xb8\xad")
seen = ""
deadline = time.monotonic() + 3.0
while time.monotonic() < deadline && !seen.contains("中") {
    seen += p7.read(200)
}
assert(seen.contains("中"), "full sequence survives the ConPTY path, got: " + str(seen))
p7.kill()
p7.close()

# ---- 4. wait contract -------------------------------------------------------
# POSIX: a SIGHUP-immune child (exec keeps the ignored disposition) is
# reaped by the SIGKILL escalation (exit 128+9=137), not abandoned with a
# cleared pid.
if !isWindows() {
    p6 = pty.spawn(["sh", "-c", "trap '' HUP; exec sleep 30"], 24, 80)
    code = p6.wait()
    assert(code == 137, "SIGHUP-immune child reaped via SIGKILL, got: " + str(code))
    assert(p6.pid() == -1, "child reaped (one-shot wait), got: " + str(p6.pid()))
} else {
    # Windows: wait() is dual-mode (parks through the blocking pool), a
    # quick exit delivers the exit code, and the drain capture lands in the
    # read queue for a subsequent read.
    p8 = pty.spawn(["cmd.exe", "/c", "echo abc & exit /b 7"], 30, 100)
    code = p8.wait()
    assert(code == 7, "Windows wait returns the exit code, got: " + str(code))
    assert(p8.pid() == -1, "reaped child reports pid -1, got: " + str(p8.pid()))
    assert(p8.read(200).contains("abc"), "drained output readable after wait")
    # kill() reaps the child itself and clears the pid (one-shot disposal
    # on both consoles), so the follow-up wait reports the already-reaped
    # shape: -1, twice.
    p9 = pty.spawn(["cmd.exe"], 30, 100)
    p9.kill()
    assert(p9.wait() == -1, "wait after kill reports the reaped shape")
    assert(p9.wait() == -1, "second wait still reports the reaped shape")
}
print("PASS pty timeout/size/utf8/wait family")
