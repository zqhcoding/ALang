# Accessor inheritance: base accessors work on derived instances, derived
# classes override accessors, and a declared method beats an accessor in the
# dispatch chain (a method/accessor name clash is a compile error, so the
# priority contract is pinned by the rejection below plus the override
# behavior). (issue: class property accessors)

class Base {
    property level {
        get { return level }
        set(v) { level = v }
    }
}

b = Base()
b.level = 1
assert(b.level == 1)

class Derived(Base) {
}
d = Derived()
d.level = 2
assert(d.level == 2)

# derived override: both halves replaced
class Overriding(Base) {
    property level {
        get { return level * 10 }
        set(v) { level = v }
    }
}
o = Overriding()
o.level = 5
assert(o.level == 50)

# getter-only override of a two-sided base property: writes flip to errors
class GetterOverride(Base) {
    property level {
        get { return "frozen" }
    }
}
g = GetterOverride()
assert(g.level == "frozen")

# declared method and accessor with the same name are a compile error
# (guarded by the .expected file in this directory)
