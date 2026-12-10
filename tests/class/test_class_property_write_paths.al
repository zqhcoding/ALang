# All write paths route through the setter, and same-name access inside the
# accessor bodies reads/writes the backing slot directly (no recursion).
# Write paths: this.attr = v, bare attr = v inside methods, obj.attr += 1,
# setattr builtin. (issue: class property accessors)

class Counter {
    n = 0

    property value {
        get { return n }
        set(v) {
            if v < 0 {
                throw "value must be non-negative"
            }
            n = v
        }
    }

    function SetDirect(v) {
        this.value = v
        return void
    }

    function SetBare(v) {
        value = v
        return void
    }

    function GetBare() {
        return value
    }

    function SetViaSetterOnly(v) {
        this.quota = v
        return void
    }

    property quota {
        set(q) { quota = q }
    }
}

c = Counter()
c.value = 5
assert(c.GetBare() == 5)
c.SetDirect(6)
assert(c.value == 6)
c.SetBare(7)
assert(c.value == 7)

# compound assignment: read via getter + write via setter
c.value += 3
assert(c.value == 10)

# negative values rejected by the setter through every write path
try {
    c.SetDirect(-1)
    assert(false, "SetDirect should throw")
} catch e : str {
    assert(e.contains("non-negative"))
}
try {
    c.value -= 100
    assert(false, "augmented write should throw")
} catch e : str {
    assert(e.contains("non-negative"))
}

# setter-only property written inside a method through this.attr
c.SetViaSetterOnly(4)
assert(c.n == 10)

# setattr routes through the setter
setattr(c, "value", 2)
assert(c.value == 2)

# the setter body itself writes the backing slot (no recursion): the write
# above reached the setter and its `n = v` landed as a plain slot write
assert(c.n == 2)

<: "accessor write paths ok"
