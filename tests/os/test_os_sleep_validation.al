#!al
# Guard: os.sleep validates its argument at the os level - a negative delay
# raises ValueError, a non-number delay raises TypeError, and a zero delay
# returns immediately without error.
import os
import time

failures = ""

raised = false
try {
    os.sleep(-1)
} catch e : ValueError {
    raised = true
}
if !raised {
    failures += "os.sleep(-1) must raise ValueError; "
}

raised = false
try {
    os.sleep("x")
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "os.sleep with a non-number must raise TypeError; "
}

t0 = time.timeMs()
os.sleep(0)
elapsed = time.timeMs() - t0
if elapsed > 1000 {
    failures += "os.sleep(0) must return promptly; took " + str(elapsed) + "ms; "
}

assert(failures == "", failures)
<: "test_os_sleep_validation: PASS"
