# Test: Watchdog fires on an app-level deadlock where NOTHING is armed on
# the event loop: the only coroutine parks on a channel receive no sender
# will ever satisfy - no timers, no watchers, no pending posts, no coroutine
# progress. The quiescent-pump check (basic watchdog, on by default) dumps
# state and aborts after AL_VM_WATCHDOG_TIMEOUT. A timed wait (a timer
# armed) is legitimate and never trips the watchdog: the shape this check
# targets is the lost one-shot wakeup class, where the wait timer already
# fired and left no stale entry behind (all platforms: the pump loops on
# epoll_wait/kqueue/WSAPoll with bounded waits, so the sysmon's view is
# identical everywhere).
ch = channel(0)
x = ch.recv()
<: "unreachable - the watchdog must abort first"
