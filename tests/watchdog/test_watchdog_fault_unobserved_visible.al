# Test: an unobserved coroutine fault must stay visible. A worker dies on
# an out-of-bounds index and never sends; the main frame parks on a
# rendezvous receive no sender will ever satisfy. The faulted coroutine is
# DONE and absent from readyQueue_, so the watchdog dump would otherwise
# show only the parked receiver and the hang would read as a plain logic
# deadlock. The dump must carry an unobserved-fault summary (count, class,
# message, fault site) and the fault must surface on stderr at fault time,
# matching the top-level error format.
ch = channel(0)
function Worker() {
    names = ["a", "b"]
    x = names[9]
    ch.send(1)
}
co Worker()
ch.recv()
<: "unreachable - the watchdog must abort first\n"
