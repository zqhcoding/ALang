#!al
# Scratch probe driver: measures per-key ConPTY input delivery loss across
# the startup window on Windows, in the shape of the downstream e2e harness
# (spawn -> wait for first frame -> inject a single key -> bounded wait for
# the app's rendered response). This is a diagnostic instrument owned by
# reviews/issues/issue_134_conpty_residual_input_drop_20261006.md.
#
# Each round spawns the in-tree liveness fixture (tests/pty/app_liveness.al),
# waits for its "alive-app ready" marker, sleeps a per-round delay, injects
# one plain key, and requires a rendered "KEY:*:107" response (ord of "k")
# within a bounded window. The app's render path is the only liveness judge:
# output growth alone is flow-controlled by the pty and proves nothing.
#
# Set AL_PROBE_CHURN=1 for the mild-concurrency profile (a background churn
# coroutine mirrors a loaded host, the load shape of the failing e2e runs).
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

# Delays (ms) after the "ready" marker, spread across the startup burst
# window (~1s) and beyond, to locate the drop distribution. Spawning under
# ConPTY costs ~3s per round on this host, so the sweep is kept light; a
# larger sweep should raise ROUNDS rather than the delay list.
DELAYS = [50, 300, 800, 1500]
ROUNDS = 4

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

<: "probe: bin=" + alBinary + " child=" + childPath
    + " churn=" + str(churn) + "\n"
<: "probe: roundsPerDelay=" + str(ROUNDS) + " delaysMs="
    + str(DELAYS.join(",")) + "\n"

lossByDelay = {}
totalLoss = 0
totalRounds = 0

for d : DELAYS {
    lossAt = 0
    r = 0
    while r < ROUNDS {
        res = RunRound(d)
        totalRounds += 1
        if !res["got"] {
            totalLoss += 1
            lossAt += 1
            <: "LOSS d=" + str(d) + " run=" + str(r) + " spawn="
                + str(res["spawn"]) + "ms firstFrame=" + str(res["firstFrame"])
                + "ms inj=" + str(res["inj"]) + "ms tail=["
                + EscShow(res["tail"]) + "]\n"
        }
        r += 1
    }
    lossByDelay[str(d)] = lossAt
}

<: "probe: lossByDelayMs="
for k : DELAYS {
    <: str(k) + ":" + str(lossByDelay.get(str(k), 0)) + " "
}
<: "\n"
<: "probe: totalLoss=" + str(totalLoss) + "/" + str(totalRounds) + "\n"