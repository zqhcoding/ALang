#!al
# allin_closure.al - Covers: closures, nested functions, upvalues,
#   LoadUpvalue, StoreUpvalue, DefineFunc with freeVarNames, extern keyword

# Simple closure (LoadUpvalue, DefineFunc with freeVarNames)
function MakeAdder(x) {
    function Adder(y) {
        return x + y         # x captured from outer → LoadUpvalue
    }
    return Adder
}

add5 = MakeAdder(5)
add10 = MakeAdder(10)
<: add5(3)                   # 8
<: "\n"
<: add10(3)                  # 13
<: "\n"

# StoreUpvalue: nested function modifies outer variable
function MakeMutator() {
    val = 100
    function Mutate(delta) {
        extern val           # required: the outer val was just read below
        val = val + delta    # StoreUpvalue - modifies outer scope
        return val
    }
    return Mutate
}

m = MakeMutator()
<: m(5)                      # 105 (100 + 5)
<: "\n"
<: m(10)                     # 115 (105 + 10)
<: "\n"

# extern keyword (explicit outer scope variable declaration)
function Outer() {
    x = 10
    function Inner() {
        extern x             # extern declares x as outer scope
        x = x + 1           # StoreUpvalue via extern
        return x
    }
    return Inner
}

f = Outer()
<: f()                       # 11
<: "\n"
<: f()                       # 12
<: "\n"

# Closure with module import access
import math
function Compute() {
    pi = math.pi
    function Area(r) {
        return pi * r * r    # LoadUpvalue for pi
    }
    return Area
}

areaFn = Compute()
<: areaFn(2.0)               # ~12.56
<: "\n"

# Closure in class method (LoadUpvalue in method context)
class Holder {
    value = 0
    function MakeGetter() {
        val = this.value
        function Getter() {
            return val       # LoadUpvalue
        }
        return Getter
    }
}

h = Holder()
h.value = 42
g = h.MakeGetter()
<: g()
<: "\n"