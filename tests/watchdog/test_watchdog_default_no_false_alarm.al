# Test: No false alarm by default. Without any AL_VM_WATCHDOG env (basic
# checks on, 30s threshold) a program that sleeps 1 second completes
# normally - no dump, no abort: the sleep parks the blocking pump with a
# timer armed, a legitimate bounded wait that is neither a stale timer nor
# a quiescent pump.
import time
time.sleep(1)
<: "watchdog-disabled-ok"
