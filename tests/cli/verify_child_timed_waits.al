#!al
# Verification child: every timed wait of the language is driven by the
# host's time advances alone. Each step appends one line with the virtual
# monotonic time at which it completed; the host advances time between steps
# and compares the recorded times. argv: <output path>.
import fs
import http
import os
import pty
import signal
import sys
import time

out = sys.argv[1]
log = ""

function Mark(text) {
    extern log
    log = log + text + " at " + str(time.monotonicMs()) + "\n"
    fs.writeFile(out, log)
}

function Sleeper(seconds) {
    time.sleep(seconds)
    return 99
}

function WgBody() {
    time.sleep(0.8)
    done.done()
}

function Sender() {
    time.sleep(0.5)
    ch2.send(7)
}

# Shared by the coroutines below: module-level so every function sees them.
done = waitGroup()
done.add(1)
ch2 = channel(0)
wc = void
sc = void
c = void

function TimedWaits() {
    # waitGroup.wait(timeout): the counter is released at virtual 800.
    wc = co WgBody()
    try {
        done.wait(300)
        Mark("WG-RETURN")
    } catch e : TimeoutError {
        Mark("WG-TIMEOUT")
    }
    done.wait()
    Mark("WG-DONE")

    # channelSelect(timeout): the value arrives 500 after the sender starts.
    sc = co Sender()
    r = channelSelect([[ch2, "recv"]], 300)
    Mark("SELECT-EMPTY " + str(r[0]))
    r = channelSelect([[ch2, "recv"]], 5000)
    Mark("SELECT-VALUE " + str(r[0]) + " " + str(r[1]))

    # handle.wait(timeout): the coroutine finishes at virtual 2000.
    c = co Sleeper(1)
    try {
        c.wait(300)
        Mark("WAIT-RETURN")
    } catch e : TimeoutError {
        Mark("WAIT-TIMEOUT")
    }
    try {
        waitAll([c], 300)
        Mark("WAITALL-RETURN")
    } catch e : TimeoutError {
        Mark("WAITALL-TIMEOUT")
    }
    v = c.wait()
    Mark("WAIT-DONE " + str(v))

    # pty.read(timeout): the child prints after real 1.5 seconds.
    p = void
    if sys.platform == "windows" {
        p = pty.spawn(["cmd.exe", "/c", "ping -n 2 127.0.0.1 >NUL & echo late"], 24, 80)
        # The Windows terminal host writes its setup sequences as soon as
        # the terminal opens. They arrive within milliseconds of real time
        # and would end the timed read below at once, so read them first.
        prelude = p.read(5000)
    } else {
        p = pty.spawn(["/bin/sh", "-c", "sleep 1.5; echo late"], 24, 80)
    }
    text = p.read(300)
    # The read passes at the virtual deadline before the child's data
    # arrives. A Windows terminal host emits its own terminal setup
    # sequences first, so the check is on the child's output, not on an
    # empty string.
    Mark("PTY-EMPTY " + str(text.find("late") < 0))
    text = p.read(60000)
    Mark("PTY-DATA " + str(text.find("late") >= 0))
    p.close()
}

function HttpSteps() {
    # http timeouts pass on virtual time too: the local server answers
    # after real 1.5 seconds.
    try {
        early = http.get("http://127.0.0.1:18455/slow", timeout=0.3)
        Mark("HTTP-RETURN " + str(early.status))
    } catch e : TimeoutError {
        Mark("HTTP-TIMEOUT")
    }
    resp = http.get("http://127.0.0.1:18455/slow", timeout=5)
    Mark("HTTP-OK " + str(resp.status))
}

fs.writeFile(out + ".ready", "r")
h = co TimedWaits()
h.wait()
if sys.platform != "windows" {
    # A top-level wait (no coroutine context) polls the virtual clock.
    signal.enableSignals(["SIGWINCH"])
    # The marker and the wait call run without a yield between them, so a
    # host that advances time only after reading the marker finds the wait
    # already entered; otherwise the deadline could land on a later time.
    Mark("SIGNAL-WAIT")
    got = signal.waitSignal("SIGWINCH", 300)
    Mark("SIGNAL " + str(got))
}
g = co HttpSteps()
g.wait()
# Readiness marker before the sleep, for the same reason as the signal wait.
Mark("SLEEP-WAIT")
time.sleep(0.2)
Mark("SLEEP-DONE")
