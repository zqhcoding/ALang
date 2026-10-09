# RED guard (watchdog vs pool-blocking waits): a legitimate os.system()
# child process that runs longer than the watchdog timeout must not get
# the VM killed while the coroutine waits on the BlockingWorkQueue
# completion. Current behavior: the only coroutine parks with nothing
# armed on the event loop (the completion is posted by the background
# thread only AFTER it finishes), so the quiescent-pump check fires and
# aborts the process (rc=134) - a legal >timeout os.system is killed.
# The time.sleep leg below proves the shape discrimination: a parked
# timer-wait of the same duration survives.
# Desired: both legs complete, rc=0. Until fixed the .expected verdict
# FAILs (process aborts with the watchdog dump, rc=134).
import os
import time
time.sleep(3)
print("timer leg ok")
rc = os.system("sleep 3")
print(%"os.system rc={rc}")
assert(rc == 0, %"os.system must survive the watchdog, rc={rc}")
