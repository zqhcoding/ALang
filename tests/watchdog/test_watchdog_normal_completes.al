# Test: Watchdog enabled but program completes before timeout — no false alarm.
# AL_VM_WATCHDOG=on AL_VM_WATCHDOG_TIMEOUT=10 in .env file. The program runs
# instantly, the heartbeat is always fresh, and the watchdog never fires.
x = 1 + 2
assert(x == 3)
<: "watchdog-normal-ok"
