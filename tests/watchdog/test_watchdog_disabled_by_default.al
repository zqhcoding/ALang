# Test: Watchdog is NOT enabled by default. A program that sleeps 1 second
# should complete normally — no dump, no abort. The .env file is empty
# (no AL_VM_WATCHDOG), confirming the opt-in design: zero overhead when off.
import time
time.sleep(1)
<: "watchdog-disabled-ok"
