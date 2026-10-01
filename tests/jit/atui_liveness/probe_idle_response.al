# Liveness probe: idle silence is NOT a freeze. Boots the app, waits for
# the output stream to go quiet (idle UI redraws nothing), then injects
# keys and asserts the app renders a response. See README.md for why the
# original output-growth criterion misread this state as frozen.
import ../../../../atui/tests/e2e/harness.Terminal as Terminal
import os
import time

os.setEnv("FA_START_DIR", "/tmp/fa_e2e_smoke")
p = Terminal()
p.Init(os.getEnv("FA_APP_DIR", "/Users/zqh/repo/freeaccess") + "/main.al", 30, 120)
assert(p.WaitRow("fa_e2e_smoke", 8000), "app did not render its start screen")

# Wait for the stream to go quiet: the idle UI redraws nothing.
i = 0
quiet = false
while i < 10 {
    time.sleep(1.0)
    p.DrainFor(150)
    before = len(p.acc)
    time.sleep(1.0)
    p.DrainFor(150)
    if len(p.acc) == before {
        quiet = true
        break
    }
    i += 1
}
assert(quiet, "output never went quiet (unexpected continuous rendering)")

# The liveness assertion: keys must produce rendered output.
resp1 = -1
p.Key("Down")
time.sleep(0.5)
p.DrainFor(400)
before = len(p.acc)
time.sleep(0.5)
p.DrainFor(400)
if len(p.acc) > before {
    resp1 = len(p.acc) - before
} else {
    p.Key("Down")
    time.sleep(0.5)
    p.DrainFor(600)
    if len(p.acc) > before {
        resp1 = len(p.acc) - before
    }
}
assert(resp1 >= 0, "app did not respond to keys after idle: genuine freeze")

<: "PASS: idle app responded to keys (+" + str(resp1) + " bytes)"
