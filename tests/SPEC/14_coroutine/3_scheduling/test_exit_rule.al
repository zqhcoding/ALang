#!al
# Exit rule (SPEC 14.3): after the main coroutine finishes, a coroutine
# parked at its own bare `yield` still runs (the yield-park freeze only
# protects a live observer), while a suspended generator stays suspended
# because nothing can drive it. The single-worker round exercises the exit
# drain (AL_CO_MN=0); the parallel rounds get the same result from the
# worker drain. The .expected file pins the output and the exit code.
import time

genResumed = [false]

function Gen() {
    yield 1
    genResumed[0] = true
    yield 2
    return 0
}

g = Gen()
assert(g.next() == 1, "the generator yields its first value")

worker = co (function() {
    yield
    <: "yield-resumed\n"
    return 1
})()
time.sleep(0.05)

<: "main-done\n"
assert(genResumed[0] == false, "a suspended generator is not advanced when main ends")
