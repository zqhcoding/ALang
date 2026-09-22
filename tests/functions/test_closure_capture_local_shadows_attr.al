# Test: closure capture of a method-local whose name shadows an attribute
#
# Bug: when a method-local variable has the SAME NAME as a class attribute
# and that local is captured by a closure, the captured value inside the
# closure is garbage (invalid slot). The same local used only inside the
# method body behaves correctly, and capturing a local whose name does not
# collide with any attribute name works correctly.
#
# Observed (buggy):
#   closure returning the captured local -> type name "unknown"
#   closure reading an attribute of the captured local ->
#     TypeError: expected object slot for LoadAttr, got: <invalid>
# Expected:
#   the closure observes the captured local's value, exactly like a
#   closure capturing a local whose name differs from every attribute.
#
# Self-contained: no external imports.

# ===== control: captured local with a non-colliding name =====
class Box {
    root = void
}

class OwnerOk {
    host = void

    function Init() {
        this.host = Box()
        alias = this.host
        g = function() {
            return alias
        }
        return g
    }
}

okObj = OwnerOk()
okGet = okObj.Init()
captured = okGet()
assert(type(captured).name == "Box", "captured local must be the aliased object")

# ===== control: same-name local used only inside the method body =====
class OwnerBody {
    host = void

    function Init() {
        this.host = Box()
        host = this.host
        return host.root
    }
}

assert(OwnerBody().Init() == void, "in-body same-name local shadows the attribute")

# ===== bug: same-name local captured by a closure =====
class OwnerBad {
    host = void

    function Init() {
        this.host = Box()
        host = this.host
        g = function() {
            return host
        }
        return g
    }
}

badGet = OwnerBad().Init()
badCaptured = badGet()
assert(type(badCaptured).name == "Box", "captured same-name local must be the aliased object")

# reading an attribute of the captured local exercises the invalid slot
class OwnerBadAttr {
    host = void

    function Init() {
        this.host = Box()
        host = this.host
        g = function() {
            return host.root
        }
        return g
    }
}

badGet2 = OwnerBadAttr().Init()
assert(badGet2() == void, "attribute read through the captured local must work")

# method call on the captured same-name local (shadowing assignment compiles
# as an implicit this.attr store per SPEC 7.5.7, so a closure invoking a
# method on the bare name must resolve through the captured this as well --
# capturing the never-written frame slot raised "expected object or string
# slot for CallMethod, got: <invalid>")
class OwnerBadCall {
    host = void

    function Init() {
        this.host = Box()
        host = this.host
        g = function(x, y) {
            return host.HitAt(x, y)
        }
        return g
    }
}

class Box {
    root = void

    function HitAt(x, y) {
        return x + y
    }
}

badGet3 = OwnerBadCall().Init()
assert(badGet3(3, 4) == 7, "method call through the captured same-name local must work")

# a real captured local whose name shadows an attribute still reads the
# local's value when the alias is re-assigned in the outer frame afterwards:
# the closure's bare read resolves through this.attr, so re-assigning the
# attribute is observed through the capture
class OwnerAliasView {
    host = void

    function Init() {
        this.host = Box()
        host = this.host
        g = function() {
            return host
        }
        this.host = Box()
        return g
    }
}

aliasView = OwnerAliasView()
viewGet = aliasView.Init()
assert(type(viewGet()).name == "Box", "bare capture read resolves through this.attr")

<: "PASS: closure captures of attribute-shadowing locals\n"
