#!al
# In-tree liveness guard distilled from the FreeAccess hand-over probes
# (tests/handover/atui_liveness, removed by the tests-hygiene batch):
# an idle app going quiet is NOT a freeze - a pty is flow-controlled, so
# liveness must be asserted as RESPONSE TO INPUT, never as output growth.
#
# Spawns the resident fixture app (app_liveness.al: raw-mode event loop +
# background churn coroutine, the shape of a real TUI application), waits
# for its start screen, confirms the idle stream stays silent, then
# requires a rendered KEY response for every injected key within a
# bounded window - the corrected criterion from the hand-over verdict.
import os
import pty
import sys
import time

fails = 0
function check(name, cond) {
    extern fails
    if cond {
        <: "PASS: " + name + "\n"
    } else {
        fails = fails + 1
        <: "FAIL: " + name + "\n"
    }
}

function CheckAll() {
    extern fails
    assert(fails == 0)
}

alBinary = os.getEnv("AL_TEST_BIN")
if alBinary == void || alBinary.len == 0 {
    alBinary = sys.executable
}

p = pty.spawn([alBinary, "tests/pty/app_liveness.al"], 24, 80)

acc = ""
sawReady = false
deadline = time.timeMs() + 8000
while time.timeMs() < deadline {
    c = p.read(100)
    if c != "" {
        acc = acc + c
    }
    if acc.contains("alive-app ready") {
        sawReady = true
        break
    }
}
check("fixture start screen rendered", sawReady)
if !sawReady {
    <: "  fixture output so far: " + acc + "\n"
    p.close()
    assert(false)
}

# Idle phase. ConPTY injects its own input-side mode-sync sequences right
# after spawn and the fixture renders each as a KEY line, so first wait
# for the stream to go quiet (bounded), the same "output went quiet"
# establishment the hand-over probes used. Only then is the idle app
# required to stay silent - this is the state the original probes
# misread as a freeze.
i = 0
while i < 10 {
    time.sleep(1.0)
    grew = false
    dl = time.timeMs() + 300
    while time.timeMs() < dl {
        c = p.read(100)
        if c != "" {
            acc = acc + c
            grew = true
        }
    }
    if !grew {
        break
    }
    i += 1
}

before = acc.len
dl = time.timeMs() + 1000
while time.timeMs() < dl {
    c = p.read(100)
    if c != "" {
        acc = acc + c
    }
}
check("idle app stays silent (no spontaneous output)", acc.len == before)
if acc.len != before {
    <: "  idle-window growth (" + str(acc.len - before) + " bytes): ["
        + acc.slice(before, acc.len) + "]\n"
}

# Inject a key and measure the rendered response within a bounded window.
# Returns new bytes (0 = no response). The new slice must contain the
# KEY marker, tying the response to the app's render path rather than
# to incidental terminal bytes.
function KeyAndMeasure(k, budgetMs) {
    extern acc
    before = acc.len
    p.write(k)
    end = time.timeMs() + budgetMs
    while time.timeMs() < end {
        c = p.read(100)
        if c != "" {
            acc = acc + c
            if acc.len > before && acc.slice(before, acc.len).contains("KEY:") {
                return acc.len - before
            }
        }
    }
    return 0
}

down = chr(27) + chr(91) + chr(66)
r1 = KeyAndMeasure("a", 1500)
check("rendered response after idle (plain key)", r1 > 0)
r2 = KeyAndMeasure(down, 1500)
check("rendered response after idle (arrow key)", r2 > 0)
r3 = KeyAndMeasure("b", 1500)
check("rendered response (interactive step)", r3 > 0)

# Quit and reap: the fixture must exit cleanly on "q".
p.write("q")
rc = -1
dl = time.timeMs() + 5000
while time.timeMs() < dl {
    c = p.read(100)
    if c != "" {
        acc = acc + c
    }
    if p.poll() {
        rc = p.wait()
        break
    }
}
check("fixture exits cleanly on q", rc == 0)
p.close()

<: "PASS: idle silence + bounded per-key rendered response verified\n"
CheckAll()
