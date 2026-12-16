#!al
# Native-held closures are GC roots under the closure root rule: a closure's
# captured values are traced only through reachable closures, and the
# LangFuncRef handout registry is the root surface that keeps a native-held
# closure (and everything it captured) reachable for as long as the native
# side holds the reference. save_func retains a closure over a swept-able
# container beyond the native call; explicit full rounds would free the
# container if the registry missed the closure (the sweep frees unmarked
# non-string objects regardless of refcount); call_saved must still observe
# the captured state.
import testNativeMod
import gc

function MakeKeeper() {
    box = [10, 20, 30]
    return function() {
        return box[1] + len(box)
    }
}

testNativeMod.save_func(MakeKeeper())

r = 0
while r < 6 {
    gc.collect("full")
    r += 1
}

v = testNativeMod.call_saved()
assert(v == 23, "native-held closure must keep its captures alive, got " + str(v))
print("native closure registry guard complete")
