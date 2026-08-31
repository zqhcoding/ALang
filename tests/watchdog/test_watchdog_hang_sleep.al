# Test: Watchdog fires when a coroutine blocks for longer than the timeout.
# time.sleep(3) registers a 3-second timer and CoroBlock yields. The event
# loop blocks in epoll_wait/kevent/WSAPoll waiting for the timer to fire.
# With AL_VM_WATCHDOG=on and AL_VM_WATCHDOG_TIMEOUT=1, the heartbeat goes
# stale after 1 second and the watchdog dumps state + aborts.
import time
time.sleep(3)
<: "should never reach here"
