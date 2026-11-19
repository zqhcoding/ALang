#!al
# Test: os.spawn edge shapes beyond the happy-path pipes test.
#
# Pins the failure/validation contracts of the spawn primitive on both
# platforms: writing to an exited child raises OSError (EPIPE vs
# ERROR_BROKEN_PIPE mapping), argv validation rejects, wait/exitCode
# idempotency, a payload large enough to fill the OS pipe buffer (the
# blocking-write worker path only truly blocks past the pipe capacity),
# and the current NUL-truncation contract of write (pinned as-is; see
# the spawn audit ticket for the bytes-overload capability gap).

import os
import fs
import time

isWin = os.uname().get("sysname", "").contains("Win")
binName = isWin ? "al.exe" : "al"
alPath = ""
for cand : ["output/bin/" + binName, "../output/bin/" + binName,
    "../../output/bin/" + binName] {
    if fs.exists(cand) {
        alPath = cand
        break
    }
}
assert(alPath != "", "al runtime not found relative to the working directory")
if isWin {
    alPath = alPath.replace("/", "\\")
}

function DrainUntil(p, want, acc, deadlineMs) {
    while time.monotonicMs() < deadlineMs && !acc.contains(want) {
        s = p.read()
        if s != "" {
            acc += s
        }
        time.sleep(0.01)
    }
    return acc
}

# ---- shape 1: write to an exited child raises OSError ---------------------
p1 = os.spawn([alPath, "--code", "exit(0)"])
code1 = p1.wait()
assert(code1 == 0, "reap before the broken-pipe probe, got " + str(code1))
raised = false
try {
    p1.write("after death\n")
} catch e {
    raised = str(e).contains("OSError")
}
assert(raised, "write after exit must raise OSError (broken pipe)")

# ---- shape 2: argv validation ---------------------------------------------
r2a = false
try {
    os.spawn([])
} catch e {
    r2a = true
}
assert(r2a, "empty argv must reject")
r2b = false
try {
    os.spawn([alPath, 42])
} catch e {
    r2b = true
}
assert(r2b, "non-string argv element must reject")

# ---- shape 3: wait/exitCode idempotency -----------------------------------
p3 = os.spawn([alPath, "--code", "exit(5)"])
c3a = p3.wait()
c3b = p3.wait()
assert(c3a == 5 && c3b == 5, "wait is idempotent, got " + str(c3a) + "/" + str(c3b))
assert(p3.exited(), "exited after wait")
assert(p3.exitCode() == 5, "exitCode stays cached")

# ---- shape 4: payload past the pipe buffer forces the blocking path -------
# 256KB exceeds the 64KB POSIX pipe capacity (and the smaller Windows
# anonymous-pipe default), so the writer truly blocks until the child
# drains - the worker+resume path, not a single fire-and-forget write.
p4 = os.spawn([alPath, "--code", "while true {\n  b = readRaw(4096)\n  if type(b).name != \"str\" {\n    break\n  }\n  if b == \"\" {\n    continue\n  }\n  print(b)\n}"])
big = ""
i = 0
while i < 16384 {
    big += "0123456789abcdef"
    i += 1
}
co (function () {
    p4.write(big + "\n")
    p4.closeStdin()
})()
acc = ""
deadline4 = time.monotonicMs() + 20000
while time.monotonicMs() < deadline4 && acc.len < big.len {
    s = p4.read()
    if s != "" {
        acc += s
    }
    time.sleep(0.01)
}
assert(acc.len >= big.len, "oversize payload round-trips, got " + str(acc.len))
code4 = p4.wait()
assert(code4 == 0, "oversize echo child exits cleanly, got " + str(code4))

# ---- shape 5: NUL-byte write truncates at the first NUL (text contract) ----
# write() is the text contract: the native slot boundary flattens strings to
# C strings, so an embedded NUL cuts the message (and everything after it).
# Binary payloads take writeBytes (shape 6).
p5 = os.spawn([alPath, "--code", "b = readRaw(16)\nprint(b.len)"])
p5.write("ab" + "\x00" + "cd\n")
p5.closeStdin()
out5 = DrainUntil(p5, "2", "", time.monotonicMs() + 5000)
p5.wait()
assert(out5.strip().contains("2"), "NUL truncation pinned: child saw len 2, got " + out5.strip())

# ---- shape 6: writeBytes carries NUL-bearing payloads verbatim -------------
# The bytes overload writes the full payload length (bytes literals carry
# \x00 escapes natively). The child echoes the raw length it read.
p6 = os.spawn([alPath, "--code", "b = readRaw(16)\nprint(b.len)"])
payload6 = b"ab\x00cd\n"
assert(payload6.len == 6, "payload carries all 6 bytes, got " + str(payload6.len))
p6.writeBytes(payload6)
p6.closeStdin()
out6 = DrainUntil(p6, "6", "", time.monotonicMs() + 5000)
p6.wait()
assert(out6.strip().contains("6"), "writeBytes round-trips NULs: child saw len 6, got " + out6.strip())

<: "os_spawn_edges: passed"

# ---- shape 7: exited() reports a true bool ---------------------------------
# The contract declares exited() -> bool; an int return breaks `== true`
# comparisons (1 == true is false in ALang) and observation code.
p7 = os.spawn([alPath, "--code", "print(1)"])
DrainUntil(p7, "1", "", time.monotonicMs() + 5000)
assert(type(p7.exited()).name == "bool", "exited() returns bool before wait, got " + type(p7.exited()).name)
p7.wait()
assert(type(p7.exited()).name == "bool", "exited() returns bool after wait, got " + type(p7.exited()).name)
assert(p7.exited() == true, "exited() is true after wait")
assert(p7.exited() != false, "exited() true is not false")

<: "os_spawn_edges: passed"
