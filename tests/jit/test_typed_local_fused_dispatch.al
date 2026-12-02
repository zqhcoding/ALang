#!al
# Guard: typed-local fused arithmetic must dispatch on the runtime slot
# type, not the annotation. An int-annotated local transitions to float
# after `/=` (true division stores a float); the next specialized
# `+=`/`-=`/`*=` used to decode the float slot's raw bits as an int
# (garbage) instead of the arithmetic result. A float-annotated local can
# hold an int slot when the assignment flows through a dynamically-typed
# value; its specialized ops then read NaN.
function pickInt() {
    return 3
}

vals = [3]

a : int = 5
a /= 2
a += 1
assert(a == 3.5, %"int-annotated /= then +=: {a}, want 3.5")

a = 7
a /= 2
a -= 1
assert(a == 2.5, %"int-annotated /= then -=: {a}, want 2.5")

a = 10
a /= 4
a *= 2
assert(a == 5.0, %"int-annotated /= then *=: {a}, want 5.0")

x : float = 0.5
x = vals[0]
x -= 0.5
assert(x == 2.5, %"float-annotated int slot then -=: {x}, want 2.5")

x = vals[0]
x *= 2
assert(x == 6.0, %"float-annotated int slot then *=: {x}, want 6.0")

y : float = 0.0
y = pickInt()
y += 0.5
assert(y == 3.5, %"float-annotated int slot then +=: {y}, want 3.5")

<: "PASS: typed-local fused arithmetic follows the runtime slot type"
