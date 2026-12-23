#!al
# Windows timer-granularity probe for the event-loop timer resolution fix.
#
# Measures the realized wall-clock interval of time.sleep at sub-granularity
# delays. Before the TimerResolutionGuard fix the Windows default scheduling
# granularity (~15.6ms) made every delay at or below 15ms wait roughly one
# granularity quantum; after the fix each sleep lands near its requested
# delay. Run on a Windows host with a release build:
#
#   output\bin\al.exe tests\handover\win_timer_granularity\probe.al
#
# Expectation after the fix: the 1ms and 5ms rows average within a few ms of
# the requested delay; before the fix they averaged near 15.6ms.

import time

delays = [1, 2, 5, 10, 15, 20, 32]
for ms : delays {
    time.sleep(ms / 1000.0)
    n = 20
    t0 = time.monotonic()
    i = 0
    while i < n {
        time.sleep(ms / 1000.0)
        i += 1
    }
    avgMs = (time.monotonic() - t0) / n * 1000.0
    <: %"sleep({ms}ms): avg {avgMs}ms over {n} runs\n"
}
<: "DONE\n"
