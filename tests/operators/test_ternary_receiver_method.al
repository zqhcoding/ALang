#!al
# Regression guard: a method call on a parenthesized ternary expression.
#
# The language specification, section 4.9 (Ternary Conditional Operator),
# states that `condition ? expr1 : expr2` yields the value of expr1 when the
# condition is true and the value of expr2 otherwise, and that the operator
# can appear anywhere a value is expected. A member call that follows the
# closing parenthesis therefore runs on the value the ternary yielded.
#
# Observed: the call always runs on the else branch's value. The condition
# is evaluated, but the receiver of the call is expr2 whatever the result.
#   `(true ? a : b).Add(10)` returns 12, expected 11
#   `(cond ? a : b).Add(10)` returns 12, expected 11
# The same expression without the call, or with the call applied in a second
# statement, yields the correct value, so the fault is in the call's
# receiver, not in the ternary.

class Box {
    v = 0

    function Add(n) {
        return v + n
    }
}

a = Box()
a.v = 1
b = Box()
b.v = 2

# the two-step form is correct
picked = true ? a : b
assert(picked.Add(10) == 11)

# the one-step form picks the wrong receiver
direct = (true ? a : b).Add(10)
<: %"(true ? a : b).Add(10) = {direct}, expected 11\n"
assert(direct == 11)

cond = true
flagged = (cond ? a : b).Add(10)
<: %"(cond ? a : b).Add(10) = {flagged}, expected 11\n"
assert(flagged == 11)

other = (false ? a : b).Add(10)
<: %"(false ? a : b).Add(10) = {other}, expected 12\n"
assert(other == 12)

<: "PASS: method call on a parenthesized ternary runs on the yielded value\n"
exit(0)
