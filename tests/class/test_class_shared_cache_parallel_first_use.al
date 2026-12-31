#!al
# Guard: several workers reach a class's lazily built runtime caches for the
# first time at once, and every worker still gets correct closures.
#
# A plain method closure, the inherited-method closure map, the class init var
# snapshot and the finalizer method index are built by whichever worker gets
# there first and are then shared. Their publication used to be a plain store
# racing the other workers' loads: on a ThreadSanitizer build the first
# parallel use reported data races at these sites (run this file with
# AL_CO_MN=2 on such a build). The values below pin the functional side: each
# worker sums the results of the shared closures, and every dropped instance
# with a method-form finalizer is finalized.
import gc
import time

finalized = 0

class Parent {
    function Base() {
        return 1
    }
}

class Child(Parent) {
    function Greet() {
        return 2
    }
}

class Plain {
    function A() {
        return 3
    }
    function B() {
        return 4
    }
}

class Freed {
    function __finalize() {
        extern finalized
        finalized += 1
        return void
    }
}

function MakePlain() {
    return function(q) {
        return q + 1
    }
}

function Pad() {
    return 0
}

function Worker(n) {
    # Every worker starts after the same pause, so the first uses overlap.
    time.sleep(0.05)
    total = 0
    for i : range(200) {
        p = Plain()
        total += p.A() + p.B()
        c = Child()
        total += c.Greet() + c.Base()
        f = MakePlain()
        total += f(n)
    }
    for i : range(40) {
        dropped = Freed()
    }
    # The frame of the last constructor call keeps its variable slots until
    # the next call at that depth reuses it, so one instance is released by
    # a plain call made here rather than by the collection below.
    dropped = void
    junk = Pad()
    return total
}

workers = []
for n : range(8) {
    workers.append(co Worker(n))
}
# The collections run while the workers churn, so finalizers resolve on
# their first deaths from more than one worker.
for i : range(6) {
    time.sleep(0.01)
    gc.collect()
}
sum = 0
for w : workers {
    sum += w.result
}
# Per worker and iteration: 3 + 4 + 2 + 1, plus its own number plus one.
expected = 8 * 200 * 10 + 200 * (1 + 2 + 3 + 4 + 5 + 6 + 7 + 8)
assert(sum == expected, %"every worker must sum the results of the shared closures, got {sum}")
gc.collect()
assert(finalized == 8 * 40, %"every dropped instance must run its finalizer once, ran {finalized}")
print("PASS class shared cache parallel first use")
