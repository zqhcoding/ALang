#!al
# Assert-backed battery for the list method set (SPEC 8.7). The older
# tests/list/test_list_methods.al is print-only; this file pins each
# method's contract with assert(). Container == is object identity
# (SPEC 4.2), so value checks use the ListEq element walker.

function ListEq(x, y) {
    if x.len != y.len {
        return false
    }
    i = 0
    while i < x.len {
        xe = x[i]
        ye = y[i]
        if type(xe).name == "list" {
            if !ListEq(xe, ye) {
                return false
            }
        } else {
            if xe != ye {
                return false
            }
        }
        i += 1
    }
    return true
}
function Square(x) {
    return x * x
}
function IsEven(x) {
    return x % 2 == 0
}
function Add2(acc, x) {
    return acc + x
}
function Fst(p) {
    return p[0]
}

a = [1, 2, 3]

# append / push return self (chainable)
assert(ListEq(a.append(4), [1, 2, 3, 4]))
assert(ListEq(a.push(5), [1, 2, 3, 4, 5]))

# pop: default last, indexed form
assert(a.pop() == 5)
assert(a.pop(0) == 1)
assert(ListEq(a, [2, 3, 4]))
ok = false
try {
    [].pop()
} catch e {
    ok = true
}
assert(ok, "pop on empty must raise IndexError")

# insert / remove return self; remove of a missing value raises ValueError
assert(ListEq(a.insert(0, 9), [9, 2, 3, 4]))
assert(ListEq(a.remove(9), [2, 3, 4]))
ok = false
try {
    a.remove(42)
} catch e {
    ok = true
}
assert(ok, "remove of missing value must raise ValueError")
assert(ListEq(a, [2, 3, 4]), "list unchanged after failed remove")

# contains / index / count
assert(a.contains(3) == true && a.contains(7) == false)
assert([2, 3, 2].index(2) == 0)
assert([2, 3, 2].index(7) == -1, "index of missing is -1")
assert([2, 3, 2, 2].count(2) == 3)

# sort: stable, in-place, returns self, SPEC 8.7 rank int<float<string<bool
m = [3, 1.5, "b", true, "a", 2]
assert(ListEq(m.sort(), [2, 3, 1.5, "a", "b", true]))
p = [[2, "b"], [1, "a"], [2, "a"]]
assert(ListEq(sorted(p, key=Fst), [[1, "a"], [2, "b"], [2, "a"]]), "stability")

# reverse in-place, returns self
r = [1, 2, 3]
assert(ListEq(r.reverse(), [3, 2, 1]))
assert(ListEq(r, [3, 2, 1]))

# first / last / empty / clear
assert([9, 8].first() == 9)
assert([9, 8].last() == 8)
assert([].empty() == true && [1].empty() == false)
cl = [1, 2]
cl.clear()
assert(cl.len == 0 && cl.empty())

# min / max / sum (same-type)
assert([4, 2, 9].min() == 2 && [4, 2, 9].max() == 9)
assert([1, 2, 3].sum() == 6)
assert([1.5, 2.5].sum() == 4.0)

# join (string elements)
assert(["a", "b", "c"].join("-") == "a-b-c")

# slice: new list, SPEC 9.7 clamping, negative step
base = [0, 1, 2, 3, 4, 5]
sl = base.slice(1, 3)
assert(ListEq(sl, [1, 2]) && ListEq(base, [0, 1, 2, 3, 4, 5]), "slice returns new list")
assert(id(sl) != id(base))
assert(ListEq(base.slice(4), [4, 5]))
assert(ListEq(base.slice(0, 6, 2), [0, 2, 4]))
assert(ListEq(base.slice(5, 0, -2), [5, 3, 1]))
assert(ListEq(base.slice(3, 100), [3, 4, 5]), "end clamps")

# flatten one level
assert(ListEq([[1, 2], [3], 4].flatten(), [1, 2, 3, 4]))

# unique keeps first occurrence
assert(ListEq([3, 1, 3, 2, 1].unique(), [3, 1, 2]))

# map / filter return new lists
assert(ListEq([1, 2, 3].map(Square), [1, 4, 9]))
assert(ListEq([1, 2, 3, 4].filter(IsEven), [2, 4]))
assert([1, 2, 3].reduce(Add2) == 6)

# toString
assert([1, 2].toString().len > 0)

# len trio: len() == .len
assert(len([1, 2, 3]) == 3 && [1, 2, 3].len == 3)

<: "list-methods-assert OK"
