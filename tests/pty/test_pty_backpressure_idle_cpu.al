#!al
# Backpressure idle-CPU guard (issue_195 family): a pty child writing
# continuously while nobody reads must NOT spin. The child is parked in the
# full-pipe state (its stdout buffer stays full, the runtime's stdout WRITE
# filter has zero progress) and the host samples the child's CPU% across a
# 12s no-read window. Acceptance: average CPU% over the idle window <= 5%
# (the criterion the orphan-WRITE-filter spin failed; the fixed event loop
# parks the writer instead).
#
# The child is the repaint fixture (tests/pty/app_repaint.al) - a silent
# app never fills the pipe, so the spin shape needs a continuous writer.
# An AL_EV_DBG=1 trace of the child is kept as a diagnostic and the count
# of 'filter=-2' write-filter lines is printed for eyeballing; the CPU
# average is the asserted criterion.
#
# Distilled from the removed audit probe (probe_195_idle_cpu.al)
# instrument (which drove the downstream atui demo_chat); the distilled
# guard is standalone and uses only in-tree fixtures. Skipped on Windows
# (ps-based sampling). AL_BP_CPU_MAX overrides the 5% threshold for
# instrumented builds.
import fs
import os
import pty
import sys
import time

if sys.platform == "windows" {
    <: "SKIP: backpressure idle-cpu guard needs ps-based sampling (non-Windows)\n"
    exit(0)
}

alBinary = os.getEnv("AL_TEST_BIN")
if alBinary == void || alBinary.len == 0 {
    alBinary = sys.executable
}
childPath = os.getEnv("AL_PROBE_CHILD")
if childPath == void || childPath.len == 0 {
    childPath = "tests/pty/app_repaint.al"
}
cpuMax = 5.0
# The interpreter-side spin this guard hunts reads 50%+ (the orphan
# WRITE-filter shape). Below that, the child's own retry loop against a
# full kernel pty buffer costs a few percent and differs by platform:
# macOS settles under 5%, Linux (epoll tty buffering) lands near 6%.
if sys.platform != "darwin" {
    cpuMax = 10.0
}
cmv = os.getEnv("AL_BP_CPU_MAX")
if cmv != void && cmv.len > 0 {
    cpuMax = float(cmv)
}

tmp = os.getEnv("TMPDIR", "/tmp")
evdbg = tmp + "/al_bp_evdbg_" + str(os.pid()) + ".log"

# The child runs with AL_EV_DBG=1 so the event-loop trace lands in evdbg.
p = pty.spawn(["/bin/sh", "-c",
    %"AL_EV_DBG=1 exec {alBinary} {childPath} 2>{evdbg}"], 24, 80)

# Poll for the first frame (the app boots module imports first), then stop
# reading (backpressure).
first = ""
deadline = time.timeMs() + 8000
while time.timeMs() < deadline {
    chunk = p.read(4096)
    if chunk.len > 0 {
        first = first + chunk
        if first.len > 64 {
            break
        }
    }
    time.sleep(0.1)
}
assert(first.len > 0, %"expected a first frame from the fixture, got nothing in 8s")
time.sleep(1.0)

# Idle window: nobody reads; the child must not spin.
samples = []
i = 0
while i < 12 {
    time.sleep(1.0)
    v = os.popen(%"ps -o %cpu= -p {p.pid()}", "r").strip()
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

# Drain, then quit the fixture cleanly ("q" exits 0); kill is the backstop.
deadline = time.timeMs() + 2000
while time.timeMs() < deadline {
    c = p.read(4096)
    if c == "" {
        break
    }
}
p.write("q")
time.sleep(1.0)
p.kill()

evlines = os.popen(%"grep -c 'filter=-2' {evdbg} 2>/dev/null", "r").strip()
fs.removeFile(evdbg)

<: %"frameBytes={first.len} samples={samples.len} avgCpu={avg}\n"
<: %"evdbg filter=-2 lines: {evlines}\n"
assert(samples.len > 0, %"no CPU samples collected from ps")
assert(avg <= cpuMax,
    %"backpressured child averaged " + str(avg) + "% CPU over "
        + str(samples.len) + "s idle (threshold " + str(cpuMax)
        + "%; orphan WRITE-filter spin shape)")
<: "PASS backpressure idle-cpu\n"
