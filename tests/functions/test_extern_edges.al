#!al
# Positive pins: extern scoping edges (SPEC 6.7/6.7.1).
# - extern with a comma-separated list declares several names
# - extern declared after a local assignment does not rebind: writes keep
#   going to the local
# - extern of a name that exists nowhere routes the store to a fresh module
#   global (behavior pinned; ambiguity recorded in reviews/issues/)
# - extern of a module global enables writes from nested functions

g1 = 0
g2 = 0
function BumpBoth() {
    extern g1, g2
    g1 = 1
    g2 = 2
    return g1 + g2
}
assert(BumpBoth() == 3, "comma extern list")
assert(g1 == 1 && g2 == 2, "both globals updated")

function Outer() {
    x = 10
    function Inner() {
        x = 99
        extern x
        x = 88
        return x
    }
    Inner()
    return x
}
assert(Outer() == 10, "extern after a local assignment keeps writing the local")

fnNewGlobal = 0
function MakeGlobal() {
    extern externCreatedGlobal
    externCreatedGlobal = 5
    return externCreatedGlobal
}
assert(MakeGlobal() == 5, "extern of an unknown name returns the written value")
assert(externCreatedGlobal == 5, "extern of an unknown name created a module global")

counter = 0
function MakeCounter() {
    function Increment() {
        extern counter
        counter += 1
        return counter
    }
    return Increment
}
inc = MakeCounter()
inc()
inc()
assert(counter == 2, "extern global write from a returned closure accumulates")

# read paths never need extern
gn = 7
function ReadG() {
    return gn
}
assert(ReadG() == 7, "reads auto-resolve module globals")

<: "PASS: extern edges"
