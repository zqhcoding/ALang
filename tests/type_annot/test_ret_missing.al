#!al
# Guard: a non-void return annotation requires an actual return — falling
# off the end is a TypeError ("must return a value"), via the implicit-
# return path of InstReturnVal.
function f() : int {
  x = 1
}

f()
<: "unreachable"
