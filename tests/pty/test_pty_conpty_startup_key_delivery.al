#!al
# ConPTY startup key-delivery guard (issue_134 family): spawns a resident
# fixture app, waits for its ready marker, injects a single plain key, and
# requires a rendered "KEY:*:107" response (ord of "k") within a bounded
# window - the shape of the downstream e2e harness. The app's render path
# is the only liveness judge: output growth alone is flow-controlled by the
# pty and proves nothing.
#
# On Windows ConPTY, sustained child output can drop input
# bytes inside the conhost input pipe before any console record exists
# (issue_134, open): this guard is expected RED there while the OS-level
# defect stands; elsewhere the pty host has no such drop window and the
# guard stays green.
#
# Distilled from the removed agent/pty_input_drop/driver.al instrument.
# Default profile is suite-budgeted (2 spawn rounds, idle host). Env knobs
# for manual diagnosis: AL_PROBE_SWEEP=full restores the original matrix
# (4 delays x 4 rounds), AL_PROBE_CHURN=1 adds the background host-churn
# coroutine, AL_PROBE_CHILD overrides the fixture app.
import os
import pty
import sys
import time

function EscShow(s) {
    out = ""
    i = 0
    while i < s.len {
        ch = s[i]
        o = ord(ch)
        if o == 27 {
            out = out + "<ESC>"
        } elif o < 32 {
            out = out + "^" + chr(64 + o)
        } else {
            out = out + ch
        }
        i += 1
    }
    return out
}

alBinary = os.getEnv("AL_TEST_BIN")
if alBinary == void || alBinary.len == 0 {
    alBinary = sys.executable
}
childPath = os.getEnv("AL_PROBE_CHILD")
if childPath == void || childPath.len == 0 {
    childPath = "tests/pty/app_liveness.al"
}
churn = false
cv = os.getEnv("AL_PROBE_CHURN")
if cv != void && cv == "1" {
    churn = true
}
sweepFull = false
sv = os.getEnv("AL_PROBE_SWEEP")
if sv != void && sv == "full" {
    sweepFull = true
}

# Delays (ms) after the "ready" marker, spread across the startup burst
# window (~1s) and beyond, to locate the drop distribution.
DELAYS = void
ROUNDS = void
if sweepFull {
    DELAYS = [50, 300, 800, 1500]
    ROUNDS = 4
} else {
    DELAYS = [300, 900]
    ROUNDS = 1
}

keep = []

function ChurnLoop() {
    extern keep
    while true {
        keep.append({"t": time.timeMs()})
        if keep.len > 256 {
            keep = []
        }
        time.sleep(0.01)
    }
}

# True when any "KEY:<seq>:<ord>" line in the slice has ordinal == want.
function SliceHasOrd(slice, want) {
    pos = 0
    while true {
        pos = slice.find("KEY:", pos)
        if pos < 0 {
            return false
        }
        nl = slice.find("\n", pos)
        if nl < 0 {
            nl = slice.len
        }
        line = slice.slice(pos, nl)
        parts = line.split(":")
        if len(parts) >= 3 {
            ok = false
            v = -1
            try {
                v = int(parts[2])
                ok = true
            } catch e {
            }
            if ok && v == want {
                return true
            }
        }
        pos = nl + 1
    }
    return false
}

# Spawns the fixture and injects one key at the given delay. Returns a dict
# with the per-round timings and whether the rendered response arrived.
function RunRound(delayMs) {
    p = pty.spawn([alBinary, childPath], 24, 80)
    acc = ""
    spawnMs = time.timeMs()

    sawReady = false
    dl = time.timeMs() + 8000
    while time.timeMs() < dl {
        c = p.read(200)
        if c != "" {
            acc = acc + c
            if acc.contains("alive-app ready") {
                sawReady = true
                break
            }
        }
    }
    if !sawReady {
        p.close()
        return {"got": false, "spawn": time.timeMs() - spawnMs,
                "firstFrame": -1, "inj": -1, "resp": -1, "tail": ""}
    }
    firstMs = time.timeMs() - spawnMs

    if delayMs > 0 {
        time.sleep(delayMs / 1000.0)
    }
    injMs = time.timeMs() - spawnMs
    before = acc.len
    p.write("k")

    got = false
    respMs = -1
    dl = time.timeMs() + 3000
    while time.timeMs() < dl {
        c = p.read(200)
        if c != "" {
            acc = acc + c
            # A rendered response means the fixture has reached KEY:<seq>:107
            # in the new slice (the last byte processed was our "k"). Check
            # by line so a large seq counter can never false-positive.
            if SliceHasOrd(acc.slice(before, acc.len), 107) {
                got = true
                respMs = time.timeMs() - spawnMs
                break
            }
        }
    }
    tail = acc.slice(max(before, acc.len - 96), acc.len)
    p.close()
    return {"got": got, "spawn": time.timeMs() - spawnMs,
            "firstFrame": firstMs, "inj": injMs, "resp": respMs,
            "tail": tail}
}

if churn {
    co ChurnLoop()
}

totalLoss = 0
totalRounds = 0

for d : DELAYS {
    r = 0
    while r < ROUNDS {
        res = RunRound(d)
        totalRounds += 1
        if res["got"] {
            <: "PASS d=" + str(d) + " run=" + str(r) + " resp="
                + str(res["resp"]) + "ms\n"
        } else {
            totalLoss += 1
            <: "LOSS d=" + str(d) + " run=" + str(r) + " spawn="
                + str(res["spawn"]) + "ms firstFrame=" + str(res["firstFrame"])
                + "ms inj=" + str(res["inj"]) + "ms tail=["
                + EscShow(res["tail"]) + "]\n"
        }
        r += 1
    }
}

assert(totalLoss == 0,
    %"startup key delivery lost " + str(totalLoss) + "/"
        + str(totalRounds) + " rounds (issue_134)")
