# Minimal: boot the FreeAccess app, touch NOTHING, and watch whether it
# keeps producing output. A livelock pins the main thread after N frames.
import ../../../atui/tests/e2e/harness.Terminal as Terminal
import os
import time

os.setEnv("FA_START_DIR", "/tmp/fa_e2e_smoke")
p = Terminal()
p.Init("/Users/zqh/repo/freeaccess/main.al", 30, 120)
p.WaitRow("fa_e2e_smoke", 8000)
i = 0
frozen = false
while i < 14 {
    time.sleep(1.0)
    p.DrainFor(150)
    before = len(p.acc)
    time.sleep(1.0)
    p.DrainFor(150)
    if len(p.acc) == before {
        frozen = true
        <: "FROZEN after ~" + str(i + 2) + "s of idle runtime"
        break
    }
    i += 1
}
if !frozen {
    <: "no freeze in 28s of idle runtime"
}
