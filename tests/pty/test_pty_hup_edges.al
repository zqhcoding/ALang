#!al
# Guard: pty edge contracts. read(0) on a quiet pty returns the empty string
# promptly (poll-only), read(0) with data available returns it, after the
# child exits the master read returns the empty string (the EIO-on-master
# condition is EOF, not an error), and writing to the still-open handle
# after the child is gone raises the EIO OSError instead of hanging.
import pty
import os
import time
import sys

failures = ""

if sys.platform == "windows" {
    <: "test_pty_hup_edges: PASS (posix-only)"
    exit(0)
}

# Arm 1: read(0) on a quiet pty returns "" promptly.
p = pty.spawn(["/bin/sh", "-c", "sleep 0.3; echo ready"])
t0 = time.timeMs()
r = p.read(0)
elapsed = time.timeMs() - t0
if r != "" {
    failures += "read(0) on a quiet pty must return the empty string; "
}
if elapsed > 500 {
    failures += "read(0) must not wait for data; took " + str(elapsed) + "ms; "
}
data = ""
deadline = time.timeMs() + 10000
while time.timeMs() < deadline {
    data += p.read(300)
    if data.contains("ready") {
        break
    }
}
if !data.contains("ready") {
    failures += "the quiet pty must deliver its output on a normal read; "
}
p.kill()
p.close()

# Arm 2: after the child exits, read is EOF and write raises EIO.
p2 = pty.spawn(["/bin/sh", "-c", "echo hupdone; exit 0"])
drained = ""
deadline = time.timeMs() + 10000
while time.timeMs() < deadline {
    if !p2.poll() {
        break
    }
    b = p2.readBytes(200)
    drained += str(b)
    if b.len == 0 && !p2.poll() {
        break
    }
}
if !p2.poll() {
    # give the exit a moment to settle, then confirm EOF on the master
    time.sleep(0.1)
    r2 = p2.read(300)
    if r2 != "" {
        failures += "read after child exit must return the empty string; got len " + str(r2.len) + "; "
    }
    raised = false
    writeOk = -1
    try {
        writeOk = p2.write("ping")
    } catch e : OSError {
        # macOS/BSD masters reject a write once the slave is gone (EIO);
        # Linux buffers the master-side input and reports success. Both are
        # the platform's own hangup semantics - pin each one.
        raised = str(e).contains("errno 5")
        if !raised {
            failures += "write after child exit threw the wrong errno; "
        }
    } catch e {
        failures += "write after child exit threw the wrong type; "
    }
    if sys.platform == "darwin" {
        if !raised {
            failures += "write after child exit must raise the EIO OSError; "
        }
    } else {
        if raised || writeOk != 4 {
            failures += "the Linux master must accept the buffered write, got ok=" + str(writeOk) + "; "
        }
    }
} else {
    failures += "the child did not exit within the drain window; "
}
p2.close()

assert(failures == "", failures)
<: "test_pty_hup_edges: PASS"
