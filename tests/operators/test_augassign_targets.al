#!al
# Augmented assignment across target shapes and all ten operators
# (SPEC 4.6.2-4.6.3, 16.6 expansion table). Name targets here;
# subscript targets are covered by test_augassign_subscript.al (RED).

function ListEq(x, y) {
    if x.len != y.len {
        return false
    }
    i = 0
    while i < x.len {
        if x[i] != y[i] {
            return false
        }
        i += 1
    }
    return true
}

x = 20
x += 5
assert(x == 25)
x -= 10
assert(x == 15)
x *= 2
assert(x == 30)
x /= 4
assert(x == 7.5 && type(x).name == "float", "/= must produce float")
x = 20
x %= 6
assert(x == 2)
x = 12
x &= 10
assert(x == 8)
x |= 3
assert(x == 11)
x ^= 6
assert(x == 13)
x <<= 2
assert(x == 52)
x >>= 1
assert(x == 26)

# aug-assign with expression RHS and chained use (4.6.3)
y = 10
y += 5 * 2
assert(y == 20)
y += 10
y -= 5
y *= 2
y /= 10
assert(y == 5.0)

# string aug-concat (str + str)
s = "ab"
s += "cd"
assert(s == "abcd")

# list += scalar stores a new list
lst = [1, 2]
lst += 3
assert(ListEq(lst, [1, 2, 3]))

# class attribute target
class Counter {
    n = 1
}
c = Counter()
c.n += 4
assert(c.n == 5)
c.n *= 3
assert(c.n == 15)

# extern global target
g = 10
function Bump() {
    extern g
    g += 3
}
Bump()
Bump()
assert(g == 16)

<: "augassign-targets OK"
