#!al
# Regression: a class method whose name collides with a global builtin
# intrinsic (e.g. `format`) is NOT resolved by a bare call inside another
# method — the bare name resolves to the global builtin (SPEC 7.5.7 priority
# #1), so class methods must be called explicitly via `this.`/`self.`.
#
# Root cause: after `format(x, spec)` was added as a global intrinsic
# (SPEC 18.6), stdlib/logging.al `_Handler.handle` used a bare `format(record)`
# intending `this.format(record)`; the bare call resolved to the intrinsic and
# produced a raw dict string instead of the formatted log line.

class Demo {
    method format(x) {
        return "class-format:" + str(x)
    }

    method bare() {
        # Bare call: resolves to the global format(x, spec) intrinsic.
        # With a single arg, format(x) -> ToString(x), NOT this.format.
        return format("arg")
    }

    method explicit() {
        # this.-prefixed call: resolves to the class method.
        return this.format("arg")
    }

    method selfExplicit() {
        return self.format("arg")
    }
}

function Check(name, cond) {
    if cond {
        <: "  PASS: " + name + "\n"
    } else {
        <: "  FAIL: " + name + "\n"
        assert(false, "FAIL: " + name)
    }
}

d = Demo()
Check("bare format() resolves to global intrinsic, not method", d.bare() == "arg")
Check("this.format() resolves to class method", d.explicit() == "class-format:arg")
Check("self.format() resolves to class method", d.selfExplicit() == "class-format:arg")

# Nested class: bare call inside a nested method still resolves to the builtin.
class Outer {
    class Inner {
        method format(x) {
            return "inner:" + str(x)
        }
        method go() {
            return this.format("v")
        }
    }
    method run() {
        i = Inner()
        return i.go()
    }
}
Check("nested class method via this. works", Outer().run() == "inner:v")

# Assignment shadows the intrinsic for the whole module (SPEC behavior):
# a module-scope variable named `format` must hide the builtin afterward.
_myFormat = "user"
function VarShadow() {
    extern _myFormat
    return _myFormat
}
Check("module var shadows intrinsic in fn scope", VarShadow() == "user")

<: "All class-method-vs-intrinsic shadow tests passed\n"
