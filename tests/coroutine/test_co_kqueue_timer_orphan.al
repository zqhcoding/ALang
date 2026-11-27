#!al
# Guard: the macOS event loop must not report a lost one-shot wakeup when a
# channelSelect deadline timer is cancelled after the kernel already fired it.
#
# Shape: the churn fixture parks pollers in channelSelect with a 1ms deadline
# while paced senders wake them. When the peer handoff and the deadline fire
# land in the same kevent batch, the pump dispatches the wakeup first and the
# resumed select tears its timer down on a worker thread. The one-shot kernel
# event stays queued (kqueue auto-deletes the filter at delivery; the
# EV_DELETE in the cancel path can only fail with ENOENT and cannot retract
# the queued event), and the pump harvests it with no entry behind it.
#
# Defect (observed 2026-11-25): the event loop prints, once per collision,
#   ERROR [event_loop.cc:NNN RunEventLoop] EVFILT_TIMER ident=N has no
#   TimerEntry: one-shot wakeup LOST (timer bookkeeping bug)
# while the fixture's message accounting shows every sent value received -
# no wakeup is lost. The cancel path erased a fired timer's entry, which is
# the expected end state of a completed select; the diagnostic labels it a
# bookkeeping bug instead.
#
# Expected: the churn run completes with balanced counters and the merged
# output contains no "has no TimerEntry" line. A real lost wakeup is still a
# hang: the counters stay balanced today precisely because the wakeups were
# delivered elsewhere, so this guard's failure mode is the spurious ERROR,
# not lost work.
#
# Platform note: kqueue-only surface. Linux arms each timer on its own
# timerfd and drains the expiry counter at dispatch, so an entry cancelled
# after firing leaves no harvestable event to misclassify; Windows owns the
# timer lifetime in its own teardown path. Single-worker builds skip: the
# collision needs a worker-thread teardown racing the pump-thread harvest.

import os
import sys

u = os.uname()
if u["sysname"] != "Darwin" {
    <: "SKIP (macOS-only): the harvest path with no entry behind it is the kqueue one-shot delivery model\n"
    exit(0)
}
if os.getEnv("AL_CO_MAXPROCS", "") == "1" {
    <: "SKIP (parallel-only): the race needs a worker-thread timer teardown under a pump-thread batch harvest\n"
    exit(0)
}

selfPath = sys.argv[0]
sepPos = selfPath.rfind("/")
altPos = selfPath.rfind("\\")
if altPos > sepPos { sepPos = altPos }
dir = "."
if sepPos > 0 { dir = selfPath.slice(0, sepPos) }

child = sys.executable + " " + dir + "/co_kqueue_timer_orphan_churn_fixture.al 2>&1"
out = os.popen(child, "r")

assert(out.contains("DONE"), "churn child did not finish cleanly, got:\n" + out)
assert(out.contains("recv="), "churn child printed no counters, got:\n" + out)

orphan = out.split("has no TimerEntry").len - 1
if orphan > 0 {
    <: %"observed {orphan} spurious one-shot-wakeup-lost lines with balanced counters\n"
}
assert(orphan == 0, %"EVFILT_TIMER orphan events misreported as lost wakeups: {orphan} lines")

<: "PASS kqueue timer orphan guard\n"
