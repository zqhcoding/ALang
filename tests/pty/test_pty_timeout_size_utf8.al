#!al
# pty parameter and stream-integrity family: read timeout range (a
# truncating cast used to turn 2^32 into an instant poll and 2^31 into an
# infinite wait), spawn/setSize size validation (0/negative/wrapped values
# reached the child's stty verbatim), the read-side UTF-8 carry-over (a
# multi-byte sequence split across reads stays intact), and the wait
# escalation for a SIGHUP-ignoring child (SIGKILL + reap instead of the
# abandon shape that cleared the pid).

import fs
import os
import pty
import time

# ---- 1. read timeout range -------------------------------------------------
p = pty.spawn(["sh", "-c", "sleep 2"], 24, 80)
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
# 0 = poll only (no data pending: empty), -1 = documented infinite wait
# (bounded here by data actually arriving).
p.write("x")
got = p.read(-1)
assert(got == "x", "infinite wait returns the echoed byte, got: " + str(got))
try {
    p.read("500")
    assert(false, "non-int timeout must throw")
} catch e : TypeError {
}
p.kill()
p.close()

try {
    p2 = pty.spawn(["sh", "-c", "sleep 2"], 24, 80)
    p2.readBytes(4294967296)
    assert(false, "readBytes timeout 2^32 must throw")
} catch e : ValueError {
} catch e {
    p2.kill()
    p2.close()
    assert(false, "readBytes huge timeout raised non-ValueError: " + str(e))
} finally {
}

# ---- 2. size validation (spawn and setSize share the range) ----------------
try {
    p3 = pty.spawn(["sh", "-c", "sleep 2"], 0, 80)
    p3.kill()
    p3.close()
    assert(false, "rows=0 spawn must throw")
} catch e : ValueError {
}
try {
    p3 = pty.spawn(["sh", "-c", "sleep 2"], -5, 80)
    p3.kill()
    p3.close()
    assert(false, "negative rows spawn must throw")
} catch e : ValueError {
}
try {
    p3 = pty.spawn(["sh", "-c", "sleep 2"], 70000, 80)
    p3.kill()
    p3.close()
    assert(false, "wrapped rows spawn must throw")
} catch e : ValueError {
}
try {
    p3 = pty.spawn(["sh", "-c", "sleep 2"], "24", 80)
    p3.kill()
    p3.close()
    assert(false, "non-int rows spawn must throw")
} catch e : TypeError {
}

p4 = pty.spawn(["sh", "-c", "sleep 2"], 24, 80)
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
# cat echoes input bytes back through the tty line discipline, so a split
# multi-byte write observes the carry-over directly: the partial lead must
# NOT surface as an invalid character from the first read, and the second
# read completes it.
p5 = pty.spawn(["cat"], 24, 80)
p5.write(b"\xe4")
first = ""
deadline = time.monotonic() + 3.0
while time.monotonic() < deadline {
    first = p5.read(200)
    if first != "" {
        break
    }
}
assert(first == "", "incomplete lead byte is held back, got: " + str(first))
p5.write(b"\xb8\xad")
second = ""
deadline = time.monotonic() + 3.0
while time.monotonic() < deadline {
    second = p5.read(200)
    if second != "" {
        break
    }
}
assert(second == "中", "carry-over completes the character, got: " + str(second))
# readBytes hands over the raw carry-over too: a lead held back by a read()
# is delivered verbatim by the next readBytes call, byte-exact.
p5.write(b"\xe4")
held = ""
deadline = time.monotonic() + 3.0
while time.monotonic() < deadline {
    held = p5.read(200)
    if held != "" {
        break
    }
}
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

# ---- 4. SIGHUP-ignoring child is reaped by the escalation -------------------
# exec keeps the ignored-HUP disposition, so the hangup fallback cannot
# finish it; wait() must escalate to SIGKILL and reap (exit 128+9=137),
# not abandon the child with a cleared pid.
p6 = pty.spawn(["sh", "-c", "trap '' HUP; exec sleep 30"], 24, 80)
code = p6.wait()
assert(code == 137, "SIGHUP-immune child reaped via SIGKILL, got: " + str(code))
assert(p6.pid() == -1, "child reaped (one-shot wait), got: " + str(p6.pid()))
print("PASS pty timeout/size/utf8/wait family")
