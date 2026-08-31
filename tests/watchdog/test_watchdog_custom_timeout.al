# Test: Custom timeout value (AL_VM_WATCHDOG_TIMEOUT=2). The program sleeps
# 5 seconds — longer than the 2-second timeout. The watchdog should fire
# after approximately 2 seconds, not 1 second (the default). The .expected
# file checks for "2 seconds" in the dump to confirm the custom timeout.
import time
time.sleep(5)
<: "should never reach here"
