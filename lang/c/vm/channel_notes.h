// Channel implementation. Appended channel-method logic lives in
// vm.cc; this file documents the parking protocol here so the invariants stay
// reviewable next to the data structures (vm.h ChannelData).
//
// Parking protocol (CoroBlock rewind-retry):
//   1. A send/recv that cannot complete immediately registers a waiter entry
//      (pinned Slots) and calls CoroBlock(currentCoro_): the coroutine parks
//      in CORO_WAITING and the dispatching instruction rewinds.
//   2. On wake (CoroUnblock by the completing peer, or close()), the
//      instruction re-dispatches and HandleChannelMethod re-runs. The
//      re-dispatch finds the coroutine's own waiter entry and either returns
//      the completed result (consumed flag) or re-parks.
//   3. Wakeups mark the peer's entry consumed and CoroUnblock it; no value is
//      copied while either side is parked except through the pinned slots.
//
// Invariants:
//   - buffered Slots, orphan-queue Slots and waiter Slots are always pinned
//     (GcRef on entry, GcUnref on removal).
//   - a sender hands off directly to a waiting receiver only while the
//     channel is empty, so a landed handoff is older than everything buffered
//     after it. With older values queued a send takes the buffer or parks
//     like any other send and wakes the waiting receiver, which drains the
//     orphan queue and the buffer in order on re-dispatch (recv and the
//     select readiness scan both take a handoff landed on their own entry
//     before the channel's queued values). Orphan dispatch hands the oldest
//     orphan to an unconsumed parked receiver at requeue time.
//   - orphanQueue is ordered by delivery sequence: a torn-down select's
//     landed handoff is older than everything buffered after it, so recv
//     drains the orphan queue before the buffer. The queue is not bounded
//     by cap (each value passed the capacity check when it was delivered);
//     len() counts it, so a torn-down select can push len above cap until
//     its value is consumed.
//   - close() wakes every waiter with a consumed+closed marker; the
//     re-dispatched send throws ChannelClosedError, the re-dispatched recv
//     drains the orphan queue and the remaining buffer first and then
//     throws ChannelClosedError. Orphan-queued values stay receivable
//     after close (same contract as buffered values).
//
// channelSelect (rendezvous registration):
//   - A parked select registers one waiter entry per case channel (hf =
//     the selecting coroutine) and parks timer-less; a deadline arms ONE
//     timer at the true remaining time (no poll cadence).
//   - A completing peer (send/recv handoff, close) fills the entry and
//     CoroUnblocks the selecting coroutine; the re-dispatch commits the
//     first consumed entry - a landed handoff is irrevocable. Outbound
//     completions (the select's send entry consumed by a receiver) commit
//     before inbound ones, preserving the polling model's send-case
//     precedence; a remaining inbound recv value is re-queued into the
//     channel's delivery-ordered orphan queue (the oldest unconsumed parked
//     receiver takes the oldest value immediately; otherwise recv drains the
//     queue before the buffer, and close() leaves it receivable like the
//     buffer).
//   - Unconsumed entries are erased on every exit path (commit, timeout,
//     cancel, kill) with the same pin contract as ChannelDetachParked;
//     each registration GcRef-pins its channel object for the park.
//   - A select never rendezvous with its own cases: the scan/commit skip
//     self-owned entries (a same-channel recv+send pair needs a third
//     party or buffer room).
