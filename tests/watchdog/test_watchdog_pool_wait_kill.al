# Guard (watchdog vs pool-blocking waits): a legitimate os.system() child
# process that runs longer than the watchdog timeout must not get the VM
# killed while the coroutine waits on the BlockingWorkQueue completion.
# The wait is externally driven (the worker thread posts the completion when
# the child exits), so the event loop carries the hub's in-flight probe timer
# during the park and the pump entry is NOT quiescent. The time.sleep leg
# proves shape discrimination: a parked timer-wait of the same duration also
# survives, and an app-level deadlock with nothing armed still aborts (pinned
# by test_watchdog_hang_channel_deadlock).
import os
import time
time.sleep(3)
print("timer leg ok")
rc = os.system("sleep 3")
print(%"os.system rc={rc}")
assert(rc == 0, %"os.system must survive the watchdog, rc={rc}")
