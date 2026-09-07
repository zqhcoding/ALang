#!al
# Test: co <nativeModule>.<fn>(args) DIRECT syntax (Item C)
# Native module functions are registered as SlotNativeFunc, which InstCo
# cannot start as a bytecode coroutine. The compiler now synthesizes a
# __co_mod_<module>_<fn>_N wrapper (via nativeNamespaceImports_), so
# `co nativeMod.fn()` becomes a real resumable coroutine.
# time is also a native module: co time.sleep(...) proves the coroutine
# genuinely yields to the scheduler (spawn returns without blocking).

import time

# Test 1: co time.sleep() spawns and yields immediately (does NOT block main)
t0 = time.timeNs()
cr = co time.sleep(80)
spawnMs = (time.timeNs() - t0) / 1000000
assert(spawnMs < 30, "co time.sleep spawn must not block, took " + str(spawnMs) + "ms")
<: "PASS: co time.sleep() yields scheduler (spawn=" + str(spawnMs) + "ms)"

# Test 2: co testNativeMod.add() argument passing through wrapper
import testNativeMod
c = co testNativeMod.add(30, 12)
assert(c.result == 42, "co native add(30,12) should be 42, got " + str(c.result))
assert(c.done)
<: "PASS: co testNativeMod.fn() args + result"

# Test 3: co testNativeMod.return_arg() value round trip
d = co testNativeMod.return_arg(3.5)
assert(d.result == 3.5, "co native return_arg(3.5) should round trip 3.5")
assert(d.done)
<: "PASS: co testNativeMod.return_arg() value round trip"

# Test 4: zero-arg native function in co
e = co testNativeMod.MakeList()
assert(e.result[0] == 1 && e.result[1] == 2 && e.result[2] == 3, "co native MakeList result")
assert(e.done)
<: "PASS: co testNativeMod.fn() no args"

# Test 5: multiple native-module coroutines in same scope
a = co testNativeMod.add(1, 2)
b = co testNativeMod.add(3, 4)
assert(a.result == 3 && b.result == 7)
assert(a.done && b.done)
<: "PASS: multiple native-module coroutines"

# Test 6: direct co native-module call inside a wrapper function
function RunCoNative() {
    c2 = co testNativeMod.add(1, 1)
    return c2.result
}
assert(RunCoNative() == 2)
<: "PASS: co native-module call inside wrapper function"

<: "\nAll direct native-module coroutine tests passed"
