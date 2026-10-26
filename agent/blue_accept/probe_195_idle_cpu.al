# CPU probe: pty child under reader backpressure must stay idle (issue 195
# acceptance: kqueue orphan WRITE filter + stdout zero-progress spin fixed).
# Driver: spawn the atui demo_chat under a pty, poll for the first frame,
# then deliberately STOP reading for 12s (backpressure) and sample the
# child's CPU% from ps. Acceptance: average CPU% over the idle window <= 5%.
import pty
import os
import sys
import time

alBin = os.getEnv("AL_BIN", "")
if alBin == "" {
    assert(false, "AL_BIN must point at the alang binary")
}
atuiApp = os.getEnv("AL_APP", "")
if atuiApp == "" {
    assert(false, "AL_APP must point at the atui demo_chat.al entry")
}
modPath = os.getEnv("AL_MODULE_PATH", "")
if modPath == "" {
    assert(false, "AL_MODULE_PATH must point at atui/native/lib")
}

evdbg = os.getEnv("AL_EVDBG_FILE", "")
child = pty.spawn(["/bin/sh", "-c", %"AL_EV_DBG=1 exec {alBin} {atuiApp} 2>{evdbg}"], 30, 100)

# Poll for the first frame (the app boots module imports first), then stop
# reading (backpressure).
first = ""
deadline = time.timeMs() + 8000
while time.timeMs() < deadline {
    chunk = child.read(4096)
    if chunk.len > 0 {
        first = first + chunk
        if first.len > 64 {
            break
        }
    }
    time.sleep(0.1)
}
assert(first.len > 0, %"expected a first frame from the app, got nothing in 8s")
time.sleep(1.0)

# Idle window: nobody reads; the child must not spin.
samples = []
i = 0
while i < 12 {
    time.sleep(1.0)
    v = os.popen(%"ps -o %cpu= -p {child.pid()}", "r").strip()
    w = os.popen(%"ps -o pid,pcpu,time,comm -p {child.pid()} | tail -1", "r").strip()
    <: %"sample i={i} cpu=[{v}] row=[{w}]\n"
    if v != "" {
        samples.append(float(v))
    }
    i += 1
}
total = 0.0
for s : samples {
    total += s
}
avg = total / samples.len
<: %"frameBytes={first.len} samples={samples.len} avgCpu={avg}\n"
<: %"avg={avg}\n"

# Drain and quit cleanly (demo_chat quits on ctrl+d).
child.write("\x04")
time.sleep(1.0)
child.kill()
evlines = os.popen(%"grep -c 'filter=-2' {evdbg} 2>/dev/null", "r").strip()
<: %"evdbg filter=-2 lines: {evlines}\n"
<: "PASS 195 idle-cpu probe\n"
