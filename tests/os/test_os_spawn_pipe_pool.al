#!al
# os.spawn pipe and blocking-pool family: spawn pipe fds carry
# close-on-exec (a later child used to inherit the parent's held write end,
# so closeStdin never produced EOF and wait hung to its timeout), read()
# drains at most ~1MB per call (a fast writer kept the pipe non-empty
# forever, accumulating without bound on the VM thread), and the
# coroutine sleep no longer occupies a blocking-pool worker (four resident
# sleeps delayed every other blocking task by their whole durations).

import os
import sys
import time

if sys.platform == "windows" {
    <: "SKIP: the pipe-pool family drives POSIX sh shapes\n"
    exit(0)
}

# ---- 1. second child must not break the first child's EOF ------------------
# Spawn a long-lived reader FIRST, then a second child: without
# close-on-exec the second child inherits the first one's stdin write end,
# so closeStdin() on the first never yields EOF and its wait hangs.
p1 = os.spawn(["/bin/sh", "-c", "while IFS= read -r l; do echo \"got:$l\"; done; echo DONE"])
p2 = os.spawn(["/bin/sh", "-c", "sleep 30"])
p1.write("ping\n")
resp = ""
deadline = time.monotonicMs() + 3000
while time.monotonicMs() < deadline && !resp.contains("got:ping") {
    s = p1.read()
    if s != "" {
        resp += s
    }
    time.sleep(0.01)
}
assert(resp.contains("got:ping"), "first child answers, got: " + str(resp))
t0 = time.monotonicMs()
p1.closeStdin()
sawDone = false
deadline = time.monotonicMs() + 3000
while time.monotonicMs() < deadline {
    s = p1.read()
    if s != "" {
        resp += s
        if resp.contains("DONE") {
            sawDone = true
            break
        }
    }
    time.sleep(0.01)
}
dt = time.monotonicMs() - t0
assert(sawDone, "closeStdin produces EOF (the loop exits), got: " + str(resp))
assert(dt < 2500, "EOF arrives promptly, took: " + str(dt) + "ms")
code = p1.wait()
assert(code == 0, "first child exits cleanly after EOF, got: " + str(code))
# p2 stays live; its handle's finalizer terminates it at exit.

# ---- 2. read() returns under a firehose writer -----------------------------
# `yes` keeps the pipe non-empty forever; a single read() must hand back a
# bounded payload instead of accumulating without limit.
p3 = os.spawn(["yes"])
chunk = ""
deadline = time.monotonicMs() + 2000
while time.monotonicMs() < deadline && chunk.len == 0 {
    time.sleep(0.05)
    chunk = p3.read()
}
assert(chunk.len > 0 && chunk.len <= 1024 * 1024 + 8192,
    "read returns a bounded chunk under a firehose, got: " + str(chunk.len))
# p3 stays live under the firehose; the finalizer terminates it at exit.

# ---- 3. coroutine sleep keeps the blocking pool free -----------------------
# Four resident sleeps used to occupy all four pool workers; a fifth
# blocking task (system) then waited for a worker behind a full sleep.
sleeps = []
i = 0
while i < 4 {
    hs = co function() {
        try {
            os.sleep(30)
        } catch e : CancelledError {
            # observed: the cancel injection lands in the body (and the
            # armed timer is cancelled by the resume path)
        }
    }
    sleeps.append(hs)
    i = i + 1
}
time.sleep(0.3)
t0 = time.monotonicMs()
r = os.system("true")
dt = time.monotonicMs() - t0
assert(r == 0, "system exits 0, got: " + str(r))
assert(dt < 2500, "a blocking task runs promptly despite 4 resident sleeps, took: " + str(dt) + "ms")
i = 0
while i < 4 {
    sleeps[i].cancel()
    i = i + 1
}
print("PASS os.spawn pipe/pool family")
