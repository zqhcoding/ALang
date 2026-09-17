#!al
# Regression battery for the scope system (spec 3.4.1 / 5.2.2 / 6.7):
#   1. extern through a grandparent chain (module > f > g > h): h writes the
#      local of f two levels up; guards the extern depth resolution unit.
#   2. reversed for-in (`~`) with an extern-declared element routes outward.
#   3. a closure reading a const binding stays readable across calls.
#   4. comma extern list mixed with const declarations.
#   5. for-in over a const-held list: the list is read-only, the ELEMENT
#      binding is a fresh local, the loop runs normally.

# 1. grandparent extern chain
function Outer() {
    counter = 100
    function Middle() {
        function Inner() {
            extern counter
            counter = counter + 1
            return counter
        }
        Inner()
        Inner()
    }
    Middle()
    return counter
}
assert(Outer() == 102, "grandparent extern chain reaches the defining scope")

# 2. reversed for-in with extern element
rev = ""
function RevJoin() {
    extern rev
    for rev : ~["a", "b", "c"] {
        rev = rev + "|"
    }
    return rev
}
assert(RevJoin() == "a|", "reversed path routes extern element (head overwrites each iteration), got " + RevJoin())

# 3. closure reading a const binding
const BASE = 50
function MakeAdder() {
    return function _(x) {
        return x + BASE
    }
}
addBase = MakeAdder()
assert(addBase(5) == 55, "closure reads the const binding")
assert(addBase(10) == 60, "const binding stays readable across calls")

# 4. comma extern list alongside const declarations
const K1 = 1
const K2 = 2
shared = 0
function BumpBoth() {
    extern shared
    shared = shared + K1
    shared = shared + K2
    return shared
}
assert(BumpBoth() == 3, "comma-extern writes plus const reads")

# 5. for-in over a const-held list; element is a fresh local
const LIST = [10, 20]
seen = 0
for e : LIST {
    seen = seen + e
    e = e * 2
}
assert(seen == 30, "const-held list iterates normally")
assert(LIST[0] == 10 && LIST[1] == 20, "element writes do not touch the const list")

<: "PASS: scope regression battery"
