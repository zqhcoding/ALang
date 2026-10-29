#!al
# Test: os.spawn bidirectional child pipes (SPIKE-A5 primitive).
#
# Shapes pinned: request-response round trip over stdin/stdout, non-blocking
# drain semantics ("" when nothing is pending), byte-exact framing via
# readBytes, a large multi-chunk payload, exit awareness (exited/exitCode/
# wait), closeStdin EOF, and coroutine-context write (dual-mode yield).

import os
import time

# ---- shape 1: request-response round trip -------------------------------
# A child that reads one line and echoes it back with a marker.
p = os.spawn(["/bin/sh", "-c", "while IFS= read -r l; do echo \"got:$l\"; done"])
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
p.write("\x01binary\x02\n")
raw = ""
deadline = time.monotonicMs() + 5000
while time.monotonicMs() < deadline && !raw.contains("binary") {
    b = p.readBytes()
    if b.len > 0 {
        raw += b.decode()
    }
    time.sleep(0.01)
}
assert(raw.contains("binary"), "bytes framing reaches the child")

# ---- shape 3: large payload (multi-chunk drain) --------------------------
big = ""
i = 0
while i < 2000 {
    big += "0123456789abcdef"
    i += 1
}
p.write(big + "\n")
acc = ""
deadline = time.monotonicMs() + 8000
while time.monotonicMs() < deadline && acc.len < (big.len + 4) {
    s = p.read()
    if s != "" {
        acc += s
    }
    time.sleep(0.01)
}
assert(acc.contains("got:"), "large echo reached")
assert(acc.len >= big.len, "large payload survives the drain, len " + str(acc.len))

# ---- shape 4: exit awareness ---------------------------------------------
p.closeStdin()
code = p.wait()
assert(code == 0, "clean exit after stdin EOF, got " + str(code))
assert(p.exited(), "exited() true after wait")
assert(p.exitCode() == 0, "exitCode cached")

# ---- shape 5: non-zero exit surfaces through wait ------------------------
p2 = os.spawn(["/bin/sh", "-c", "exit 3"])
code2 = p2.wait()
assert(code2 == 3, "child exit code surfaces, got " + str(code2))

# ---- shape 6: coroutine-context write (dual-mode yield) ------------------
p3 = os.spawn(["/bin/sh", "-c", "while IFS= read -r l; do echo \"co:$l\"; done"])
co (function () {
    k = 0
    while k < 5 {
        p3.write("m" + str(k) + "\n")
        k += 1
    }
    p3.closeStdin()
})()
echoes = 0
deadline = time.monotonicMs() + 8000
buf = ""
while time.monotonicMs() < deadline && echoes < 5 {
    s = p3.read()
    if s != "" {
        buf += s
        echoes = buf.count("co:")
    }
    time.sleep(0.01)
}
assert(echoes == 5, "all coroutine writes echoed, got " + str(echoes))
code3 = p3.wait()
assert(code3 == 0, "child exits after coroutine closeStdin")

<: "os_spawn_pipes: passed"
