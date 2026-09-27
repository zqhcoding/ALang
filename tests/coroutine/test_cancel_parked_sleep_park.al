#!al
# Cancel a coroutine parked in a long time.sleep, then have it make another
# native park as the FIRST call in its catch.
#
# The sleep park's CoroBlockWithCleanup entry (holding the TimeAsyncContext)
# used to survive the cancel injection with coroResumingNative still set: the
# coroutine's next native call received the entry pointer as its
# resumeContext. For a parking call that meant the module treated the entry
# as its own context (TimeAsyncContextFree on a 16-byte CoroNativeContextEntry
# - wrong deallocator plus out-of-bounds field reads) and the call "resumed"
# instantly instead of parking. A non-parking first call instead consumed the
# entry silently, leaking it and the module context it holds.
#
# Expected: cancel true; the post-cancel sleep is a REAL park (observed from
# the outside via elapsed wall time); no crash / ASan report.

import time

flags = {"second": 0}

function Sleeper() {
    extern flags
    try {
        time.sleep(3)
    } catch e {
        # FIRST call in the catch: a parking native. If the abandoned entry
        # leaked through, this call "resumes" instantly.
        time.sleep(0.15)
        flags["second"] = 1
    }
}

c = co Sleeper()
time.sleep(0.05)
assert(c.cancel() == true, "cancel on sleep-parked coroutine")
tCancel = time.monotonic()
try {
    c.wait(5000)
} catch e {
    # observed CancelledError from the coroutine itself
}
took = time.monotonic() - tCancel
assert(flags["second"] == 1, "post-cancel sleep did not complete")
assert(took >= 0.10, "post-cancel sleep was skipped (resume-context confusion): " + str(took))
assert(c.done == true, "sleeper done")

<: "PASS cancel of sleep-parked coroutine"
