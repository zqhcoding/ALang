x = 10
x += 5
assert(x == 15)

y = 3.14
y += 0.86
assert(y == 4.0)

a = 20
a -= 5
assert(a == 15)

m = 5
m *= 4
assert(m == 20)

d = 20
d /= 4
assert(d == 5.0)

d2 = 10
d2 /= 3
assert(d2 > 3.333 && d2 < 3.334)

g : int = 10
g /= 3
assert(type(g).name == "float")
assert(g > 3.333 && g < 3.334)

r = 17
r %= 5
assert(r == 2)

b = 5
b &= 3
assert(b == 1)

c = 5
c |= 3
assert(c == 7)

d2 = 5
d2 ^= 3
assert(d2 == 6)

e = 1
e <<= 4
assert(e == 16)

f = 256
f >>= 3
assert(f == 32)

<: "PASS: §4.6.2 augmented assignment\n"
