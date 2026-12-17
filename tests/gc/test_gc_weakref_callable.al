#!al
# Guard (callable weak references): functions, graphs and class values are
# refcounted outside the GC header world, and the registry's callable side
# holds them weakly through their own flag word. A closure cycle broken by
# capturing a weakref handle instead of the sibling is reclaimable in every
# mode - this is the weak way out the universal weak-reference requirement
# asks for. Death clearing is synchronous with the last unref of the
# callable; the settle points cover construction transients. The guarded
# closures are all created inside function frames: a closure defined by a
# module-level statement is retained until exit by the module-namespace
# retention design, so its weakref stays alive for the whole process.

import time

class Payload {
    tag = 0
}

# 1. A weakref to a closure resolves and the closure stays callable.
function MakeAdder(base) {
    return function(v) {
        return base + v
    }
}
adder = MakeAdder(40)
wa = weakref(adder)
assert(wa.get()(2) == 42, "a weakref to a closure resolves a working closure")
adder = void
time.sleep(0.05)
k = 0
while k < 20000 {
    t = {"a": k}
    k += 1
}
assert(wa.get() == void, "the closure weakref clears when the closure dies")

# 2. The anonymous self-capture cycle, broken by capturing the weakref
# handle: the closure reaches itself only through the weak edge, so the
# whole structure - closure, upvalue cell, captured payload - dies when the
# outer binding is dropped.
function MakeSelfCycle() {
    w = void
    p = Payload()
    p.tag = 7
    wp = weakref(p)
    mk = function(n) {
        if n > 0 {
            return w.get()(n - 1)
        }
        return p.tag
    }
    w = weakref(mk)
    return mk
}
g = MakeSelfCycle()
assert(g(2) == 7, "the self-referencing closure calls itself through the weak edge")
wp = weakref(g)
g = void
time.sleep(0.05)
k = 0
while k < 20000 {
    t = {"a": k}
    k += 1
}
assert(wp.get() == void, "the weakly self-referencing closure cycle is reclaimable")

# 3. Nested mutual recursion, rewritten per the spec alternative: B calls A
# directly (one-directional capture) and A reaches itself through the
# weakref handle, so no capture ring forms and the pair is reclaimable.
function MakeMutual() {
    wa = void
    function A(n) {
        if n <= 0 {
            return "end"
        }
        return wa.get()(n - 1)
    }
    function B(n) {
        return A(n - 1)
    }
    wa = weakref(A)
    return B
}
fn = MakeMutual()
assert(fn(4) == "end", "the mutual recursion works through the weak edge")
wb = weakref(fn)
fn = void
time.sleep(0.05)
k = 0
while k < 20000 {
    t = {"a": k}
    k += 1
}
assert(wb.get() == void, "the rewritten mutual-recursion pair is reclaimable")

# 4. A weak attribute holding a closure reads back a working callback and
# clears with it.
class CallbackHolder {
    weak cb
}
function MakeCb() {
    suffix = "ok"
    return function() {
        return "cb-" + suffix
    }
}
ch = CallbackHolder()
cb = MakeCb()
ch.cb = cb
# The strong local keeps the closure alive while the attribute is exercised;
# the weak attribute adds no unit of its own.
assert(ch.cb() == "cb-ok", "a weak attribute holding a closure invokes it")
cb = void
time.sleep(0.05)
k = 0
while k < 20000 {
    t = {"a": k}
    k += 1
}
assert(ch.cb == void, "the weak attribute clears with the closure")

# 5. A weak container takes closures on their weak side.
function MakeDictCb() {
    mark = "dict"
    return function() {
        return mark + "-ok"
    }
}
wc = WeakValueDict()
cb2 = MakeDictCb()
wc.put("cb", cb2)
# The strong local keeps the closure alive while the entry is exercised.
assert(wc.get("cb")() == "dict-ok", "a weak value dict resolves a live closure")
cb2 = void
time.sleep(0.05)
k = 0
while k < 20000 {
    t = {"a": k}
    k += 1
}
assert(wc.get("cb") == void, "the weak value dict entry clears with the closure")

# 6. A class value is a weak target; the upgraded value constructs. (A
# module-level class value is retained until exit by design, so this
# section asserts resolution only.)
class Widget {
    n = 3
}
wrC = weakref(Widget)
w2 = wrC.get()()
assert(w2.n == 3, "an upgraded class value constructs instances")

# 7. The rejection boundary stays: scalars have nothing to attach to.
thrown = false
try {
    wbad = weakref(42)
} catch e {
    thrown = true
}
assert(thrown, "scalar targets stay rejected")

print("PASS gc/weakref-callable\n")
