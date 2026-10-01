# Liveness probe: interactive session. Boots the app, drives navigation
# and a click, and asserts a rendered response after each step. The
# original driver measured raw output growth across a 1s no-read window -
# the pty backed up and a healthy app read as "frozen". Here every step
# waits for an actual response before moving on. See README.md.
import ../../../../atui/tests/e2e/harness.Terminal as Terminal
import os
import time

SCRATCH = "/tmp/fa_e2e_smoke"
os.setEnv("FA_START_DIR", SCRATCH)
p = Terminal()
p.Init(os.getEnv("FA_APP_DIR", "/Users/zqh/repo/freeaccess") + "/main.al", 30, 120)
assert(p.WaitRow("fa_e2e_smoke", 8000), "app did not render its start screen")

# Response helper: inject a key, then read until new bytes arrive or the
# budget expires. Returns the number of new bytes (0 = no response).
function KeyAndMeasure(k, budgetMs) {
    before = len(p.acc)
    p.Key(k)
    end = time.monotonicMs() + budgetMs
    while time.monotonicMs() < end {
        p.DrainFor(100)
        if len(p.acc) > before {
            return len(p.acc) - before
        }
        time.sleep(0.05)
    }
    return 0
}

r1 = KeyAndMeasure("Down", 1500)
assert(r1 > 0, "no rendered response to Down")

r2 = KeyAndMeasure("Enter", 2000)
assert(r2 > 0, "no rendered response to Enter (navigation)")

r3 = KeyAndMeasure("Down", 1500)
assert(r3 > 0, "no rendered response to second Down")

<: "PASS: interactive liveness (" + str(r1) + "/" + str(r2) + "/" + str(r3) + " bytes per step)"
