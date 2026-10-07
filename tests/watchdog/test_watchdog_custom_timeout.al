# Test: Custom watchdog timeout (AL_VM_WATCHDOG_TIMEOUT=2). The program
# deadlocks - the only coroutine parks on a channel receive with no sender,
# nothing armed on the event loop. The quiescent-pump check fires after
# approximately 2 seconds (not the 30s default, not 1s): the dump's reason
# line pins the elapsed quiescent time to confirm the custom timeout is
# honored. epoll_wait/kqueue/WSAPoll pump bounds are platform-uniform, so
# the firing latency is the configured timeout on every OS.
ch = channel(0)
x = ch.recv()
<: "unreachable - the watchdog must abort first"
