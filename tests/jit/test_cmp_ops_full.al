#!al
# JIT: all comparison operators in hot loops. Each loop uses one operator
# as the loop guard (GUARD_CMP). Verifies all six comparison ops produce
# correct results under JIT, matching the interpreter.

# < (less than)
a = 0 : int
i = 0 : int
while i < 2000 {
    a = a + 1
    i = i + 1
}
assert(a == 2000)

# > (greater than)
b = 0 : int
j = 2000 : int
while j > 0 {
    b = b + 1
    j = j - 1
}
assert(b == 2000)

# <= (less than or equal)
c = 0 : int
k = 0 : int
while k <= 1999 {
    c = c + 1
    k = k + 1
}
assert(c == 2000)

# >= (greater than or equal)
d = 0 : int
l = 1999 : int
while l >= 0 {
    d = d + 1
    l = l - 1
}
assert(d == 2000)

# == (equality) — count multiples of 7 below 14000
e = 0 : int
m = 0 : int
while m < 14000 {
    if m % 7 == 0 {
        e = e + 1
    }
    m = m + 1
}
assert(e == 2000)

# != (inequality) — count non-multiples of 7 below 14000
f = 0 : int
p = 0 : int
while p < 14000 {
    if p % 7 != 0 {
        f = f + 1
    }
    p = p + 1
}
assert(f == 12000)

<: "all comparison ops passed"