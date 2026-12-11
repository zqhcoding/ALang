#!al
# pty.close() vs an in-flight readBytes: the parked reader must terminate
# in bounded time after a close, must never deliver bytes that do not come
# from the pty itself (a raw master-fd integer captured in the async
# context must not observe an fd number reused after the close), and the
# process must stay live. Regression surface for the terminal-pane wedge
# reported in reviews/issues/tofix_issue_287_open.md: the application-level
# trigger (a widget host pumping frames while a pane's pump coroutine is
# parked and its pane closes) wedges the VM, and this file is the
# standalone contract half of that ticket's follow-up.

import pty
import os
import fs
import sys
import time

FAIL = 0

function Check(name, cond) {
    extern FAIL
    if !cond {
        print("FAIL: " + name)
        FAIL += 1
    } else {
        print("ok: " + name)
    }
    return void
}

function isWindows() {
    return sys.platform == "windows"
}

# ---- 1) close under a parked readBytes: bounded wake, no wrong-fd data --

fs.writeFile("/tmp/al_pty_close_secret.txt", "SECRET-CONTENT-NOT-FROM-PTY")

# conditional init: the handle is pre-declared so the branch assignments
# assign through (block scoping -- a branch-created name dies at block exit)
sh = void
if isWindows() {
    sh = pty.spawn(["cmd.exe", "/c", "ping -n 30 127.0.0.1 >nul"], 30, 100)
} else {
    sh = pty.spawn(["/bin/sh", "-c", "sleep 30"], 30, 100)
}

result = {"data": "", "err": ""}
done = {"flag": false}

co {
    try {
        data = sh.readBytes(8000)
        result["data"] = str(data)
    } catch e {
        result["err"] = str(e)
    }
    done["flag"] = true
    return void
}

# let the reader park, then close under it and reuse the fd slot with an
# unrelated file open
time.sleep(0.1)
sh.close()
f2 = fs.open("/tmp/al_pty_close_secret.txt", "rb")

# the reader must finish inside a bounded window (the wedge failure mode
# is a hang here); poll the flag instead of parking the main coroutine
spin = 0
while !done["flag"] && spin < 200 {
    time.sleep(0.05)
    spin += 1
}
Check("reader finished after close", done["flag"])
if done["flag"] {
    Check("no unrelated fd data", !result["data"].contains("SECRET"))
}
Check("process survived the close wake", true)

f2.close()

# ---- 2) a fresh readBytes after close fails fast and cleanly ------------

err = ""
try {
    sh.readBytes(100)
} catch e {
    err = str(e)
}
Check("readBytes after close errors cleanly", err.contains("PTY is not open"))

# ---- 3) hot pump loop + close + reaper interleaving stays live ----------

sh2 = void
if isWindows() {
    sh2 = pty.spawn(["cmd.exe", "/c", "ping -n 8 127.0.0.1 >nul"], 30, 100)
} else {
    sh2 = pty.spawn(["/bin/sh", "-c", "sleep 2; echo done"], 30, 100)
}

pumped = {"n": 0}

co {
    while true {
        try {
            d = sh2.readBytes(20)
            if d.len > 0 {
                pumped["n"] += 1
            }
        } catch e {
            return void
        }
        alive = false
        try {
            alive = sh2.poll()
        } catch e2 {
            return void
        }
        if !alive {
            return void
        }
    }
    return void
}

spin = 0
while pumped["n"] == 0 && spin < 100 {
    time.sleep(0.05)
    spin += 1
}
Check("hot pump saw child output", pumped["n"] > 0)

sh2.close()
co {
    try {
        sh2.wait()
    } catch e3 {
        _ = e3
    }
    return void
}
spin = 0
while spin < 40 {
    time.sleep(0.05)
    spin += 1
}
Check("close + reaper interleave survived", true)

fs.removeFile("/tmp/al_pty_close_secret.txt")

if FAIL > 0 {
    print(%"test_pty_close_inflight_read: {FAIL} failure(s)")
    exit(1)
}
print("test_pty_close_inflight_read: PASS")
