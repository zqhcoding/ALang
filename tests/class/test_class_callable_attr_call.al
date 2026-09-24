# Callable values stored in instance attributes are directly callable:
# obj.attrFn(args) / this.attrFn(args) invoke the stored function without a
# receiver when the class has no method of that name (SPEC 7.5.9). Covers
# closures, module functions passed as values, zero-arg calls, default
# parameters, the kw-arg path, `co obj.attrFn(args)`, method-over-attr
# precedence, and the non-callable error.

# Object `==` is pointer equality (SPEC 4.3); compare lists element-wise.
function ListEq(a, b) {
    if len(a) != len(b) {
        return false
    }
    for i : range(0, len(a)) {
        if a[i] != b[i] {
            return false
        }
    }
    return true
}

assert(callable(function() {}))

# --- 1. this.attrFn(args): closure stored by a method, called via this ---
class Sink {
    lines = []
    function Attach(fn) {
        this.fn = fn
        return void
    }
    function Emit(msg) {
        this.fn(msg)
        return void
    }
}

captured = []
s = Sink()
s.Attach(function(m) {
    captured.append(m)
    return void
})
s.Emit("hello")
s.Emit("world")
assert(ListEq(captured, ["hello", "world"]))

# --- 2. obj.attrFn(args) from outside the class ---
outs = []
s2 = Sink()
s2.fn = function(m) {
    outs.append(m)
    return void
}
s2.Emit("outer")
assert(ListEq(outs, ["outer"]))

# --- 3. zero-arg callable attribute ---
class Counter {
    function Arm() {
        this.tick = function() {
            return 42
        }
        return void
    }
}
c = Counter()
c.Arm()
assert(c.tick() == 42)

# --- 4. default parameters participate like a direct call ---
class Later {
    function Arm() {
        this.greet = function(name, punct = "!") {
            return "hi " + name + punct
        }
        return void
    }
}
l = Later()
l.Arm()
assert(l.greet("al") == "hi al!")
assert(l.greet("al", "?") == "hi al?")

# --- 5. module-style plain function stored on an instance ---
function DoubleAdd(x, y) {
    return (x + y) * 2
}
p = Sink()
p.op = DoubleAdd
assert(p.op(3, 4) == 14)

# --- 6. keyword args on a callable attribute (attrs dispatch path) ---
class KwHost {
    function Run() {
        return this.fn(a=1, b=2)
    }
}
kh = KwHost()
kh.fn = function(a, b) {
    return a * 100 + b
}
assert(kh.Run() == 102)

# --- 7. closure upvalues survive storage in an attribute ---
base = 100
class Holder {
    function Store() {
        this.get = function() {
            return base
        }
        return void
    }
}
h = Holder()
h.Store()
assert(h.get() == 100)

# --- 8. co obj.attrFn(args): coroutine spawn from an attribute ---
coRan = []
class Spawner {
    function Arm() {
        this.job = function(n) {
            coRan.append(n)
            return void
        }
        return void
    }
}
sp = Spawner()
sp.Arm()
hnd = co sp.job(7)
hnd.wait(5000)
assert(ListEq(coRan, [7]))

# --- 9. a real method wins over a same-named attribute ---
class Shadow {
    function Call() {
        return "method"
    }
}
sh = Shadow()
sh.Call = function() {
    return "attr"
}
assert(sh.Call() == "method")

# --- 10. non-callable attribute still raises AttributeError ---
class NotFn {
    function Arm() {
        this.n = 5
        return void
    }
}
nf = NotFn()
nf.Arm()
threw = false
try {
    nf.n()
} catch e {
    threw = true
}
assert(threw)

print("callable_attr_call ok")
