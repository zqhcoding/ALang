#!al
# Guard: the exit rule applies to cancelled children too. A child cancelled
# before it ever ran is still runnable, so when main finishes the exit drain
# runs it and delivers the cancellation exactly as a worker would. Nobody
# waits on it, so the cancellation counts as an unobserved coroutine fault
# and the process exits 1; the .expected file pins the report. The parallel
# form's worker drain gives the same result.
child = co (function() { while true { } })()
child.cancel()
<: "main-done\n"
