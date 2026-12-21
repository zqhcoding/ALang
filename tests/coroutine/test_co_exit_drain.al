#!al
# Guard: the exit drain (single-executor form, AL_CO_MN=0) and its env valve.
#
# Rule (the exit rule): when the main coroutine finishes, the still-runnable
# coroutines on the ready queue run round-robin until none is runnable - the
# same guarantee the parallel form's worker drain gives its queues. Children
# blocked on I/O stay parked and the process exits.
#
# Part 1 pins the drain through the child's own print: the child is spawned
# and main ends immediately, so the only way "exit-drain-ran" reaches stdout
# is the exit drain running the child (the single-worker round runs this
# file under AL_CO_MN=0; before the fix the child was dropped and the line
# never printed). Part 2 pins the 2ms wall-clock slice budget: a spinning
# main (no block, no yield) hands the child slices mid-loop.
import time

# Part 1: the child runs at exit (its print is the observable).
child = co (function() { <: "exit-drain-ran" })()

# Part 2: a spinning main hands the child slices via the time budget.
res = [0]
child2 = co (function() { res[0] = 42 })()
deadline = time.monotonicMs() + 50
while time.monotonicMs() < deadline {
}
assert(res[0] == 42, "a spinning main must hand the child slices via the time budget, got res=" + str(res[0]))

<: "PASS exit drain"
