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

<: "PASS: closure captures of attribute-shadowing locals\n"
