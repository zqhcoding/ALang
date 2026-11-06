#!al
# Guard (WeakRef reclamation contract): a weak reference holds its referent
# without a refcount unit, so dropping the last strong reference destroys the
# referent through the ordinary RC path and every weak reference to it
# resolves void from then on. The clearing happens synchronously in the
# destroy path (the dying flag plus the registry clear), not at some later
# collector round, so the assertions hold immediately after the drop. The
# suite runs this test in both gate modes - under the process default every
# round is drain-only and there is no collector at all, which is exactly the
# mode where a weak implementation would leak or dangle.

class Box {
    tag = 0
}

function MakeBoxed(v) {
    # Inline construction on the caller side: a call-returned object carries
    # a transient extra unit until the operand slot is reused (the dangling
    # return-path unit is a separate, pre-existing accounting family), which
    # would mask the synchronous-clear assertions below.
    b = Box()
    b.tag = v
    return b
}

# 1. Alive resolution: get() hands out the referent with its own unit.
o = Box()
o.tag = 7
wr = weakref(o)
got = wr.get()
assert(got != void, "alive weakref must resolve")
assert(got.tag == 7, "resolved referent carries the referent's state")
# The upgrade's unit lives in `got` - the referent is legitimately alive
# while any upgraded handle exists. Drop it before asserting the death.
got = void

# 2. Death clears synchronously on the last unref.
o = void
assert(wr.get() == void, "weakref must yield void after the referent dies")

# 3. Several weak references on one target all clear together.
o2 = Box()
o2.tag = 8
w1 = weakref(o2)
w2 = weakref(o2)
assert(w1.get() != void, "first weakref resolves")
assert(w2.get() != void, "second weakref resolves")
o2 = void
assert(w1.get() == void, "first weakref cleared at referent death")
assert(w2.get() == void, "second weakref cleared at referent death")

# 4. An interned string target never dies, so the reference never clears.
si = weakref("lifecycle-anchor")
got = si.get()
assert(got == "lifecycle-anchor", "interned string referent never dies")

# 5. A heap string target dies like any object.
s = "heap-" + str(12345)
ws = weakref(s)
got = ws.get()
assert(got == "heap-12345", "heap string resolves while alive")
got = void
s = void
assert(ws.get() == void, "heap string weakref cleared at referent death")

# 6. Registry churn: weakref objects themselves die constantly; the registry
# must detach them without corrupting the surviving entries or the targets.
i = 0
while i < 20000 {
    t = Box()
    t.tag = i
    w = weakref(t)
    if w.get() == void {
        error "weakref resolved void while its target was alive (iter " + str(i) + ")"
    }
    i += 1
}

# 7. A weak reference stored in a container outliving its referent clears.
holder = []
target = Box()
target.tag = 99
holder.append(weakref(target))
assert(holder[0].get() != void, "container-held weakref resolves")
target = void
got = holder[0].get()
assert(got == void, "container-held weakref cleared at referent death")

# 8. Re-resolving after the referent is replaced: a fresh weak reference on
# the new object resolves, the old one stays dead.
a = Box()
a.tag = 1
old = weakref(a)
a = Box()
a.tag = 2
fresh = weakref(a)
assert(old.get() == void, "old referent died when rebound")
assert(fresh.get() != void, "new referent resolves")

print("PASS gc/weakref\n")
