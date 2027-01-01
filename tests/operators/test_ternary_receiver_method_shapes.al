#!al
# A member call whose receiver is a conditional expression selects the
# receiver at run time. Every shape below compiles to a branch that lands on
# the call's first argument load (or on the call itself), right after the
# receiver was pushed by one of the branches. The receiver push must not be
# folded into the call in that layout: a branch landing after the push would
# skip the selection and the call would read one fixed branch's value.
#
# Expected: every call runs on the value its condition selects, and the
# operand stack stays balanced around the call.

class Box {
    v = 0

    function Add(n) {
        return v + n
    }

    function Add2(x, y) {
        return v + x + y
    }

    function Get() {
        return v
    }
}

a = Box()
a.v = 1
b = Box()
b.v = 2

n = 10
m = 100

# a local argument after the conditional receiver
assert((true ? a : b).Add(n) == 11, "then branch with a local argument")
assert((false ? a : b).Add(n) == 12, "else branch with a local argument")

# a call without arguments: the branch lands on the call itself
assert((true ? a : b).Get() == 1, "then branch without arguments")
assert((false ? a : b).Get() == 2, "else branch without arguments")

# two local arguments
assert((true ? a : b).Add2(n, m) == 111, "then branch with two local arguments")
assert((false ? a : b).Add2(n, m) == 112, "else branch with two local arguments")

# a nested conditional inside the then branch
assert((true ? (false ? a : b) : b).Add(n) == 12, "nested then branch resolving to the else object")
assert((true ? (true ? a : b) : b).Add(n) == 11, "nested then branch resolving to the then object")

# the operand stack stays balanced: the call result is the only value left
assert(1 + (true ? a : b).Add(n) * 2 == 23, "call result is the only value pushed")

# two calls in one expression select different receivers
assert((true ? a : b).Add(n) + (false ? a : b).Add(n) == 23, "two calls select different receivers")

<: "PASS: member calls on conditional receivers select the receiver at run time\n"
