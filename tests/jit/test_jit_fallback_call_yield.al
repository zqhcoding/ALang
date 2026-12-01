#!al
# Guard: JIT fallback method calls vs coroutine park, exceptions and default
# arguments.
# 1. Park: a hot traced loop calling a method that parks (co.sleep) must let
#    the coroutine re-dispatch - the pre-fix shape consumed the void result
#    and corrupted the parked continuation pc. The loop completes with exact
#    totals afterwards.
# 2. Exceptions: a callee that commits a side effect then throws must not
#    replay its effects - the old swallow-and-replay-at-loop-head shape
#    double-incremented the callee's counter. The exception surfaces once
#    through the script's catch.
# 3. Default arguments: a hot loop calling a method with fewer arguments
#    than parameters must fill the declared defaults (the pre-fix shape read
#    an uninitialized frame var and died with NameError).
import time

# 1: park inside a traced loop.
class Sleeper {
    ticks = 0
    function Tick() {
        time.sleep(0.002)
        ticks = ticks + 1
        return ticks
    }
}
s = Sleeper()
parkTotal = 0
i = 0
while i < 30 {
    parkTotal = s.Tick()
    i += 1
}
assert(parkTotal == 30, %"park loop total: {parkTotal}")
assert(s.ticks == 30, %"park loop side effect: {s.ticks}")

# 2: exception inside a traced loop (try/catch outside - the loop itself
# traces; the callee commits then throws on the sixth call).
class Bumper {
    count = 0
    function Bump(k) {
        count = count + 1
        if k == 5 {
            throw "boom"
        }
        return count
    }
}
b = Bumper()
caught = false
try {
    j = 0
    while j < 10 {
        v = b.Bump(j)
        j += 1
    }
} catch e {
    caught = true
    assert(%"{e}".contains("boom"), %"exception text: {e}")
}
assert(caught, "the callee exception must surface exactly once")
assert(b.count == 6, %"callee side effects must not replay: {b.count}")

# 3: default arguments inside a traced loop.
class Greeter {
    function Greet(name, greeting = "hi") {
        return greeting + " " + name
    }
}
g = Greeter()
greetTotal = ""
k = 0
while k < 20 {
    greetTotal = g.Greet("x")
    k += 1
}
assert(greetTotal == "hi x", %"default-arg call result: {greetTotal}")

# Full default set (no positional args) in a traced loop.
greetDef = ""
k = 0
while k < 20 {
    greetDef = g.Greet("y", "hey")
    k += 1
}
assert(greetDef == "hey y", %"two-arg call result: {greetDef}")

<: "PASS: jit fallback call park, exception and default-arg faces"
