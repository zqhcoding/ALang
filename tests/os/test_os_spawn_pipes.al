#!al
# Test: os.spawn bidirectional child pipes (cross-platform, SPIKE-A5).
#
# The child is the AL runtime itself (`al --code ...`), so every shape runs
# identically on POSIX and Windows. Shapes pinned: request-response round
# trip over stdin/stdout, non-blocking drain semantics ("" when nothing is
# pending), byte-exact framing via readBytes, a large multi-chunk payload,
# exit awareness (exited/exitCode/wait), closeStdin EOF, and
# coroutine-context write (dual-mode yield).

import os
import fs
import time

# The child runtime sits next to the repo's output dir; the suite may run
# with the repo root, tests/, or tests/os/ as the working directory, so the
# relative path is probed and the first existing candidate wins. The exe
# suffix is part of the name on Windows (the probe must include it).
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

ECHO_ONE = "l = input()\nprint(\"got:\" + l)"
ECHO_LOOP = "while true {\n  l = input()\n  if type(l).name != \"str\" {\n    break\n  }\n  print(\"echo:\" + l)\n}"

# ---- shape 1: request-response round trip -------------------------------
p = os.spawn([alPath, "--code", ECHO_ONE])
p.write("ping\n")
resp = ""
deadline = time.monotonicMs() + 5000
while time.monotonicMs() < deadline && !resp.contains("got:ping") {
    s = p.read()
    if s != "" {
        resp += s
    }
    time.sleep(0.01)
}
assert(resp.contains("got:ping"), "round trip echo, got " + str(resp))

# non-blocking drain with nothing pending stays ""
quiet = p.read()
assert(quiet == "", "quiet drain stays empty")

# ---- shape 2: byte-exact framing ----------------------------------------
p2 = os.spawn([alPath, "--code", "l = input()\nprint(\"\\x01binary\\x02\")"])
p2.write("ping\n")
raw = ""
deadline = time.monotonicMs() + 5000
while time.monotonicMs() < deadline && !raw.contains("binary") {
    b = p2.readBytes()
    if b.len > 0 {
        raw += b.decode()
    }
    time.sleep(0.01)
}
assert(raw.contains("binary"), "bytes framing reaches the child")

# ---- shape 3: large payload (multi-chunk drain) --------------------------
# The child echoes raw stdin chunks (input() is line-oriented; readRaw keeps
# a multi-KB single line intact), so the drain must stitch several reads.
p3 = os.spawn([alPath, "--code", "while true {\n  b = readRaw(4096)\n  if type(b).name != \"str\" {\n    break\n  }\n  if b == \"\" {\n    continue\n  }\n  print(b)\n}"])
big = ""
i = 0
while i < 2000 {
    big += "0123456789abcdef"
    i += 1
}
p3.write(big + "\n")
p3.closeStdin()
acc = ""
deadline = time.monotonicMs() + 10000
while time.monotonicMs() < deadline && acc.len < big.len {
    s = p3.read()
    if s != "" {
        acc += s
    }
    time.sleep(0.01)
}
assert(acc.len >= big.len, "large payload survives the drain, len " + str(acc.len))
code3 = p3.wait()
assert(code3 == 0, "echo child exits cleanly, got " + str(code3))

# ---- shape 4: exit awareness ---------------------------------------------
p4 = os.spawn([alPath, "--code", "exit(3)"])
code = p4.wait()
assert(code == 3, "child exit code surfaces, got " + str(code))
assert(p4.exited(), "exited() true after wait")
assert(p4.exitCode() == 3, "exitCode cached")

# ---- shape 5: closeStdin EOF ends the loop child -------------------------
p5 = os.spawn([alPath, "--code", ECHO_LOOP])
p5.write("a\n")
p5.write("b\n")
p5.closeStdin()
got = ""
deadline = time.monotonicMs() + 8000
while time.monotonicMs() < deadline && !(got.contains("echo:a") && got.contains("echo:b")) {
    s = p5.read()
    if s != "" {
        got += s
    }
    time.sleep(0.01)
}
assert(got.contains("echo:a") && got.contains("echo:b"), "loop child echoed both lines")
code5 = p5.wait()
assert(code5 == 0, "child exits after stdin EOF, got " + str(code5))

# ---- shape 6: coroutine-context write (dual-mode yield) ------------------
p6 = os.spawn([alPath, "--code", ECHO_LOOP])
co (function () {
    k = 0
    while k < 5 {
        p6.write("m" + str(k) + "\n")
        k += 1
    }
    p6.closeStdin()
})()
echoes = 0
deadline = time.monotonicMs() + 10000
buf = ""
while time.monotonicMs() < deadline && echoes < 5 {
    s = p6.read()
    if s != "" {
        buf += s
        echoes = buf.count("echo:")
    }
    time.sleep(0.01)
}
assert(echoes == 5, "all coroutine writes echoed, got " + str(echoes))
code6 = p6.wait()
assert(code6 == 0, "child exits after coroutine closeStdin")

<: "os_spawn_pipes: passed"
