# Cross-module inheritance loses a literal default during same-class
# construction. Observed: initializer must provide value for attribute '_seed'
# when the construction site sits inside a method or nested class of the class
# still being compiled. Expected: construction succeeds and the default value
# stays 41. The same-file control at the bottom never lost the value.
import recursive_default_literal_base.LiteralBase as LiteralBase

class LiteralDerived(LiteralBase) {
    function Make() {
        return LiteralDerived()
    }
    function SeedPlus() {
        d = LiteralDerived()
        return d.GetSeed() + 1
    }
}

outer = LiteralDerived()
assert(outer.GetSeed() == 41)
assert(outer.SeedPlus() == 42)
inner = outer.Make()
assert(inner.GetSeed() == 41)
assert(inner.SeedPlus() == 42)
assert(type(inner).name == "LiteralDerived")

# Named-initializer form: providing one keyword argument still leaves the
# inherited literal default uncovered, so the constructor must fill it. The
# bare 'extra' attribute is only reachable through the keyword form.
class NamedDerived(LiteralBase) {
    extra
    function MakeNamed() {
        return NamedDerived(extra = 9)
    }
}

nined = NamedDerived(extra = 8)
assert(nined.GetSeed() == 41)
assert(nined.extra == 8)
madeInMethod = nined.MakeNamed()
assert(madeInMethod.GetSeed() == 41)
assert(madeInMethod.extra == 9)

# Same-file control: the AST default path never lost the value.
class LocalBase {
    _n = 7
    function GetN() {
        return _n
    }
}

class LocalDerived(LocalBase) {
    function Make() {
        return LocalDerived()
    }
    function NPlus() {
        d = LocalDerived()
        return d.GetN() + 1
    }
}

assert(LocalDerived().GetN() == 7)
assert(LocalDerived().Make().GetN() == 7)
assert(LocalDerived().NPlus() == 8)
