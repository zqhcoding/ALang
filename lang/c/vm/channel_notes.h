// Channel implementation (SPEC 13.12). Appended channel-method logic lives in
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
//   - buffered Slots and waiter Slots are always pinned (GcRef on entry,
//     GcUnref on removal).
//   - recvWaiters non-empty implies buffer is empty (receivers park only when
//     they cannot consume; senders hand off directly to waiting receivers).
//   - close() wakes every waiter with a consumed+closed marker; the
//     re-dispatched send throws ChannelClosedError, the re-dispatched recv
//     drains the remaining buffer first and then throws ChannelClosedError.
