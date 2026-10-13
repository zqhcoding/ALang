#!al
# Negative pin (spec 6.7 closure read resolution) + defect repro:
# a closure reads a parent-function local that is assigned AFTER the
# closure expression. SPEC 6.7 says reads resolve automatically to the
# outer scope (parent-function locals or module globals) independent of
# where in the function the name appears, so the read should be a live
# binding to the parent local and the callback (invoked after the
# assignment) should see the current value. Observed instead: the compile
# rejects the read with "NameError: not defined symbol: 'sc'" -
# deterministic across both the returned-callback and registered-callback
# shapes. Blocks the common "define the handler first, initialize its
# captured state afterwards" pattern. Expected: the program below
# compiles and prints 22 twice.

class Box2 {
    n = 21

    function Top() {
        return n
    }
}

function MakeLate() {
    g = function (w) {
        return sc.Top() + w
    }
    sc = Box2()
    return g
}

f = MakeLate()
<: f(1)
<: f(2)
