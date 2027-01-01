#!al
# Object construction runs no method. A method named Init is a plain method:
# ClassName(args) never calls it. The call is an initializer that binds its
# arguments to the attributes in declaration order when they are positional,
# and by name when they are written attr=value.
#
# A member store inside a method body writes the attribute it names, in the
# explicit `this.attr = value` form and in the bare `attr = value` form. The
# binding holds when the method assigns a subset of the attributes that is not
# a leading run of the declarations: the named attribute receives the value and
# every other attribute keeps its declared default.
#
# Expected: a positional initializer call binds by declaration order and
# leaves Init uncalled; a method that is called explicitly binds its member
# stores by attribute name.

listValue = [1, 2]
dictValue = {"k": "v"}

function TypeName(v) {
    return type(v).name
}

# Three declaration orders, each with an Init method that stores the list into
# shots and the dict into ax. initRuns counts the calls of Init; it is declared
# last so the three attributes above it keep the orders under test.
class OrderPrefixThis {
    shots = []
    ax = void
    extra = []
    initRuns = 0
    function Init(x, y) {
        this.initRuns += 1
        this.shots = x
        this.ax = y
        return this
    }
}

class OrderMiddleThis {
    shots = []
    extra = []
    ax = void
    initRuns = 0
    function Init(x, y) {
        this.initRuns += 1
        this.shots = x
        this.ax = y
        return this
    }
}

class OrderLeadThis {
    extra = []
    shots = []
    ax = void
    initRuns = 0
    function Init(x, y) {
        this.initRuns += 1
        this.shots = x
        this.ax = y
        return this
    }
}

# The same three declaration orders with Init written as bare member stores.
class OrderPrefixBare {
    shots = []
    ax = void
    extra = []
    initRuns = 0
    function Init(x, y) {
        this.initRuns += 1
        shots = x
        ax = y
        return this
    }
}

class OrderMiddleBare {
    shots = []
    extra = []
    ax = void
    initRuns = 0
    function Init(x, y) {
        this.initRuns += 1
        shots = x
        ax = y
        return this
    }
}

class OrderLeadBare {
    extra = []
    shots = []
    ax = void
    initRuns = 0
    function Init(x, y) {
        this.initRuns += 1
        shots = x
        ax = y
        return this
    }
}

# A positional initializer call binds its arguments by declaration order and
# does not call Init.
p = OrderPrefixThis(listValue, dictValue)
assert(TypeName(p.shots) == "list" && len(p.shots) == 2, "positional [shots, ax, extra]: the list binds to shots")
assert(TypeName(p.ax) == "dict" && p.ax["k"] == "v", "positional [shots, ax, extra]: the dict binds to ax")
assert(TypeName(p.extra) == "list" && len(p.extra) == 0, "positional [shots, ax, extra]: extra keeps its declared default")
assert(p.initRuns == 0, "positional [shots, ax, extra]: Init is not called")
<: "positional initializer, [shots, ax, extra]: PASS\n"

m = OrderMiddleThis(listValue, dictValue)
assert(TypeName(m.shots) == "list" && len(m.shots) == 2, "positional [shots, extra, ax]: the list binds to shots")
assert(TypeName(m.extra) == "dict" && m.extra["k"] == "v", "positional [shots, extra, ax]: the dict binds to extra, the second declaration")
assert(TypeName(m.ax) == "void", "positional [shots, extra, ax]: ax keeps its declared default")
assert(m.initRuns == 0, "positional [shots, extra, ax]: Init is not called")
<: "positional initializer, [shots, extra, ax]: PASS\n"

l = OrderLeadThis(listValue, dictValue)
assert(TypeName(l.extra) == "list" && len(l.extra) == 2, "positional [extra, shots, ax]: the list binds to extra, the first declaration")
assert(TypeName(l.shots) == "dict" && l.shots["k"] == "v", "positional [extra, shots, ax]: the dict binds to shots, the second declaration")
assert(TypeName(l.ax) == "void", "positional [extra, shots, ax]: ax keeps its declared default")
assert(l.initRuns == 0, "positional [extra, shots, ax]: Init is not called")
<: "positional initializer, [extra, shots, ax]: PASS\n"

# Without an Init method the same call produces the same binding: Init takes
# no part in construction.
class OrderMiddleNoInit {
    shots = []
    extra = []
    ax = void
}
n = OrderMiddleNoInit(listValue, dictValue)
assert(TypeName(n.shots) == "list" && TypeName(n.extra) == "dict" && TypeName(n.ax) == "void", "positional binding does not depend on an Init method")
<: "positional initializer without an Init method: PASS\n"

# A named initializer binds by name and does not call Init either.
named = OrderLeadThis(shots=listValue, ax=dictValue)
assert(TypeName(named.shots) == "list" && len(named.shots) == 2, "named initializer: the list binds to shots")
assert(TypeName(named.ax) == "dict" && named.ax["k"] == "v", "named initializer: the dict binds to ax")
assert(TypeName(named.extra) == "list" && len(named.extra) == 0, "named initializer: extra keeps its declared default")
assert(named.initRuns == 0, "named initializer: Init is not called")
<: "named initializer: PASS\n"

# Called explicitly, Init binds its member stores by attribute name. The
# declaration order [shots, extra, ax] skips the middle declaration extra, and
# [extra, shots, ax] skips the leading declaration extra.
a = OrderPrefixThis()
a.Init(listValue, dictValue)
assert(TypeName(a.shots) == "list" && len(a.shots) == 2, "explicit call, this-store, [shots, ax, extra]: shots holds the list")
assert(TypeName(a.ax) == "dict" && a.ax["k"] == "v", "explicit call, this-store, [shots, ax, extra]: ax holds the dict")
assert(TypeName(a.extra) == "list" && len(a.extra) == 0, "explicit call, this-store, [shots, ax, extra]: extra keeps its declared default")
assert(a.initRuns == 1, "explicit call, this-store, [shots, ax, extra]: Init ran once")
<: "explicit Init call, this-store, [shots, ax, extra]: PASS\n"

b = OrderMiddleThis()
b.Init(listValue, dictValue)
assert(TypeName(b.shots) == "list" && len(b.shots) == 2, "explicit call, this-store, [shots, extra, ax]: shots holds the list")
assert(TypeName(b.ax) == "dict" && b.ax["k"] == "v", "explicit call, this-store, [shots, extra, ax]: ax holds the dict")
assert(TypeName(b.extra) == "list" && len(b.extra) == 0, "explicit call, this-store, [shots, extra, ax]: extra keeps its declared default")
assert(b.initRuns == 1, "explicit call, this-store, [shots, extra, ax]: Init ran once")
<: "explicit Init call, this-store, [shots, extra, ax]: PASS\n"

c = OrderLeadThis()
c.Init(listValue, dictValue)
assert(TypeName(c.shots) == "list" && len(c.shots) == 2, "explicit call, this-store, [extra, shots, ax]: shots holds the list")
assert(TypeName(c.ax) == "dict" && c.ax["k"] == "v", "explicit call, this-store, [extra, shots, ax]: ax holds the dict")
assert(TypeName(c.extra) == "list" && len(c.extra) == 0, "explicit call, this-store, [extra, shots, ax]: extra keeps its declared default")
assert(c.initRuns == 1, "explicit call, this-store, [extra, shots, ax]: Init ran once")
<: "explicit Init call, this-store, [extra, shots, ax]: PASS\n"

d = OrderPrefixBare()
d.Init(listValue, dictValue)
assert(TypeName(d.shots) == "list" && len(d.shots) == 2, "explicit call, bare store, [shots, ax, extra]: shots holds the list")
assert(TypeName(d.ax) == "dict" && d.ax["k"] == "v", "explicit call, bare store, [shots, ax, extra]: ax holds the dict")
assert(TypeName(d.extra) == "list" && len(d.extra) == 0, "explicit call, bare store, [shots, ax, extra]: extra keeps its declared default")
assert(d.initRuns == 1, "explicit call, bare store, [shots, ax, extra]: Init ran once")
<: "explicit Init call, bare store, [shots, ax, extra]: PASS\n"

e = OrderMiddleBare()
e.Init(listValue, dictValue)
assert(TypeName(e.shots) == "list" && len(e.shots) == 2, "explicit call, bare store, [shots, extra, ax]: shots holds the list")
assert(TypeName(e.ax) == "dict" && e.ax["k"] == "v", "explicit call, bare store, [shots, extra, ax]: ax holds the dict")
assert(TypeName(e.extra) == "list" && len(e.extra) == 0, "explicit call, bare store, [shots, extra, ax]: extra keeps its declared default")
assert(e.initRuns == 1, "explicit call, bare store, [shots, extra, ax]: Init ran once")
<: "explicit Init call, bare store, [shots, extra, ax]: PASS\n"

f = OrderLeadBare()
f.Init(listValue, dictValue)
assert(TypeName(f.shots) == "list" && len(f.shots) == 2, "explicit call, bare store, [extra, shots, ax]: shots holds the list")
assert(TypeName(f.ax) == "dict" && f.ax["k"] == "v", "explicit call, bare store, [extra, shots, ax]: ax holds the dict")
assert(TypeName(f.extra) == "list" && len(f.extra) == 0, "explicit call, bare store, [extra, shots, ax]: extra keeps its declared default")
assert(f.initRuns == 1, "explicit call, bare store, [extra, shots, ax]: Init ran once")
<: "explicit Init call, bare store, [extra, shots, ax]: PASS\n"

<: "all initializer and member store cases: PASS\n"
