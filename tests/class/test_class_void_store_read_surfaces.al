#!al
# Regression guard family: a declared attribute's authoritative value lives
# in its flat slot, void is a first-class attribute value, and the attrs
# hash only mirrors declared names as of the last populate. Every read
# surface (attribute access, getattr, hasattr, vars, dir, coroutine method
# spawn) must agree with the flat slot.
#
# Covers the staleness family around the void-store defect: cold and warm
# inline-cache sites, inherited attributes read from child methods,
# reflection builtins after a populate-then-store sequence, resurrection
# after reassignment, delattr semantics, dynamic void attributes, and
# mixed-site consistency under repetition.

# -- 1. void read through a warm (inline-cache-hit) site -------------------
class Warm {
    v = void

    function Fill() {
        v = {"k": 1}
        return void
    }

    function Clear() {
        v = void
        return void
    }
}

w = Warm()
assert(w.v == void, "unassigned declared attr reads void")
w.Fill()
assert(w.v != void, "warm site sees the stored dict")
w.Clear()
assert(w.v == void, "warm site must see void after the void store, not the old dict")

# -- 2. cold-site void read after dir() populated the hash mirror ----------
class Cold {
    _raw = void

    function Seed() {
        _raw = {"line": 0}
        return void
    }

    function Clear() {
        _raw = void
        return void
    }

    # The first execution of this read site happens while _raw is void:
    # the site is cold, never warmed by a non-void value.
    function ReadCold() {
        if _raw != void {
            return _raw
        }
        return void
    }
}

c = Cold()
c.Seed()
dir(c)
c.Clear()
assert(c.ReadCold() == void, "cold site must see void, not the pre-clear hash snapshot")

# -- 3. inherited attribute: void store and cold read in the child ---------
class Base {
    state = void
}

class Child(Base) {
    function Store() {
        state = {"n": 1}
        return void
    }

    function Wipe() {
        state = void
        return void
    }

    function Peek() {
        return state
    }
}

d = Child()
d.Store()
dir(d)
d.Wipe()
assert(d.Peek() == void, "inherited attr cold read must see void")
assert(d.state == void, "direct read of the inherited attr must see void")

# -- 4. reflection builtins agree with the flat slot -----------------------
class Refl {
    payload = void

    function Set(x) {
        payload = x
        return void
    }
}

r = Refl()
r.Set("hello")
dir(r)
r.Set(void)
assert(r.payload == void, "direct read after void store")
assert(getattr(r, "payload") == void, "getattr on a void declared attr returns void")
assert(getattr(r, "payload", "fallback") == void, "the attr exists (void), the default must not win")
assert(hasattr(r, "payload"), "a declared attr exists until delattr, void included")
m = vars(r)
assert(m.contains("payload"), "vars lists the declared attr")
assert(m["payload"] == void, "vars mirrors the void value, never a stale pre-void snapshot")
assert(dir(r).contains("payload"), "dir still lists the declared attr")

# -- 5. non-void re-store keeps every surface fresh ------------------------
r.Set("again")
assert(r.payload == "again", "direct read after re-store")
assert(getattr(r, "payload") == "again", "getattr after re-store")
assert(vars(r)["payload"] == "again", "vars after re-store")

# -- 6. resurrection: void, then re-assign a container ---------------------
r.Set({"fresh": true})
assert(r.payload["fresh"] == true, "re-assigned container reads fresh")

# -- 7. delattr removes the declared attribute -----------------------------
class Rem {
    gone = 5
}

rm = Rem()
dir(rm)
delattr(rm, "gone")
assert(!hasattr(rm, "gone"), "delattr removes the attribute")
raised = false
try {
    probe = rm.gone
} catch e : AttributeError {
    raised = true
}
assert(raised, "reading a delattr'd attr raises AttributeError")
assert(getattr(rm, "gone", "absent") == "absent", "getattr default wins for a removed attr")

# -- 8. dynamic void attribute: void is a value there too ------------------
dy = Rem()
dy.extra = void
assert(hasattr(dy, "extra"), "a dynamic attr stored as void exists")
assert(getattr(dy, "extra") == void, "getattr returns the void value")
assert(getattr(dy, "extra", "fallback") == void, "the default must not win for an existing void attr")
delattr(dy, "extra")
assert(!hasattr(dy, "extra"), "delattr removes the dynamic attr")

# -- 9. attr-held closure resolved by coroutine method spawn ---------------
class Worker {
    job = void
}

wk = Worker()
wk.job = function() {
    return "done"
}
h = co wk.job()
assert(h.result == "done", "method spawn resolves the attr-held closure through the flat slot")

# -- 10. mixed cold/warm sites stay consistent under repetition ------------
class Loop {
    val = void

    function Toggle(on) {
        if on {
            val = 1
        } else {
            val = void
        }
        return void
    }
}

lp = Loop()
acc = 0
i = 0
while i < 6 {
    lp.Toggle(i % 2 == 0)
    if lp.val != void {
        acc = acc + lp.val
    }
    i = i + 1
}
assert(acc == 3, "alternating void/value stores keep every site consistent")

# -- 11. inherited nested class: the derived void slot is a placeholder ----
# A nested class inherited from the base occupies a void slot in the derived
# symbol pool; reading it must reveal the base nested class, never the void.
class OuterBase {
    baseNum = 1

    class InnerBase {
        innerNum = 2
    }

    function MakeInner() {
        return InnerBase()
    }
}

class OuterChild(OuterBase) {
    childNum = 3
}

oc = OuterChild()
inner = oc.MakeInner()
assert(inner.innerNum == 2, "inherited nested class reveals through the base, not the void placeholder")

<: "PASS: void store read surfaces"
