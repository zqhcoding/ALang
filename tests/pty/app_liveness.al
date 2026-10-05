#!al
# Liveness fixture app: a minimal always-on TUI with the same shape as a
# real ATUI application - a resident raw-mode event loop plus a background
# coroutine doing allocation churn. It renders a start screen, then stays
# completely silent while idle (an idle UI redraws nothing), and renders a
# "KEY:<seq>:<ord>" line in response to every keypress it reads. Quit on
# "q" or Ctrl-C with exit code 0; a deadline guard exits 3 if the driver
# ever stops responding, so a leaked fixture cannot hang the suite.
import time

setRawMode(true)
<: "alive-app ready\n"

seq = 0
keep = []

function ChurnLoop() {
    extern seq
    extern keep
    while true {
        keep.append({"n": seq})
        if keep.len > 256 {
            keep = []
        }
        time.sleep(0.01)
    }
}
co ChurnLoop()

start = time.timeMs()
while time.timeMs() - start < 30000 {
    b = readRaw(1)
    if b == void {
        continue
    }
    if b == "q" || b == chr(3) {
        setRawMode(false)
        <: "bye\n"
        exit(0)
    }
    seq = seq + 1
    <: "KEY:" + str(seq) + ":" + str(ord(b)) + "\n"
}
setRawMode(false)
exit(3)
