# Regression pin: pty:write must not wedge the VM thread when the child
# never drains its input.
#
# Crash (2026-11-10, macOS arm64 release, freeaccess e2e burst.al): PtyWrite
# ran the blocking write() drain inline on the executor thread inside a
# native wait point. Writing into a pty whose child never reads stdin fills
# the master input buffer, write() blocks forever, the VM thread's heartbeat
# goes stale, and the watchdog aborts the whole process after the failed
# SIGURG preemption rounds ("VM thread heartbeat stall", native stack pinned
# at PtyWrite <- VM::InstCallMethod).
#
# The dual-mode write parks the calling coroutine on the blocking pool while
# the VM thread keeps pumping. The big write below runs on the MAIN
# coroutine (the crash shape: an inline drain wedges the VM thread), with a
# ticker coroutine and a killer coroutine riding the event loop:
#   1. while the write to a reader-less child is parked, the ticker keeps
#      ticking (the old code froze the VM thread here and the process died
#      at the watchdog timeout);
#   2. killing the child hangs up the slave, and the parked write must
#      settle - complete partially or throw OSError - instead of parking
#      forever;
#   3. a fresh pty still writes correctly afterwards.
#
# POSIX only: the stress leg depends on the POSIX pty master buffer; the
# Windows ConPTY input pipe stays inline-block this round (tracked in the
# review ticket), so Windows runs nothing here (the functional write path
# stays covered by test_pty_cjk_write.al).

import pty
import sys
import time

shared = {"ticks": 0, "killed": 0, "settled": 0, "writeErr": "", "writeRet": -1}
fails = 0

function Check(name, cond) {
    extern fails
    if cond {
        <: "PASS: " + name
    } else {
        fails = fails + 1
        <: "FAIL: " + name
    }
}

# Steady 50ms heartbeat, like the UI spinner in a TUI app.
function Ticker(budget) {
    i = 0
    while i < budget {
        shared["ticks"] = shared["ticks"] + 1
        time.sleep(0.05)
        i = i + 1
    }
}

function Killer(p) {
    time.sleep(2.0)
    p.kill()
    shared["killed"] = 1
}

if sys.platform == "windows" {
    <: "SKIP: POSIX-only stress legs on windows"
    exit(0)
}

# ~1 MB against a child that never reads stdin: the master input buffer
# fills after a few KB and the drain parks. The child switches its tty to
# raw mode first: in canonical mode a full input queue DISCARDS input
# (no backpressure - the master write keeps succeeding), while the raw
# queue full blocks the master write, which is the crash shape (the TUI
# child in the burst e2e runs raw).
payload = "abcdefghij".repeat(51).repeat(2048)

child = pty.spawn(["/bin/sh", "-c", "stty raw -echo; sleep 30"], 24, 80)
time.sleep(0.1)

before = shared["ticks"]
t = co Ticker(120)
k = co Killer(child)
startMs = time.timeMs()
try {
    n = child.write(payload)
    shared["writeRet"] = n
} catch e {
    shared["writeErr"] = str(e)
}
shared["settled"] = 1
elapsed = time.timeMs() - startMs
ticksDuring = shared["ticks"] - before

<: "settled elapsedMs=" + str(elapsed) + " ret=" + str(shared["writeRet"]) +
   " err=" + shared["writeErr"] + " ticks=" + str(ticksDuring)
Check("ticker alive while the write was parked (>=10 ticks)", ticksDuring >= 10)
Check("parked write settled after child kill (<8s)", elapsed < 8000)

child.close()

# A fresh pty still writes correctly after an async EIO/partial write.
sh = pty.spawn(["/bin/sh"], 24, 80)
time.sleep(0.1)
cmd = "echo ping_after\n"
n2 = sh.write(cmd)
Check("write after a parked write still works (n2=" + str(n2) + ")", n2 == cmd.len)
acc = ""
deadline = time.timeMs() + 5000
while time.timeMs() < deadline {
    c = sh.read(100)
    if c != "" {
        acc += c
        if acc.contains("ping_after") {
            break
        }
    }
}
Check("fresh pty round-trips after the parked write", acc.contains("ping_after"))
sh.write("exit\n")
deadline = time.timeMs() + 5000
while time.timeMs() < deadline && !sh.poll() {
    sh.read(50)
}
sh.wait()
sh.close()

if fails > 0 {
    <: "test_pty_write_no_reader: FAIL"
    exit(1)
}
<: "test_pty_write_no_reader: PASS"
exit(0)
