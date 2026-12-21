#!al
# Guard: the list methods that compare elements follow `==`. An element
# whose class defines __equals is found, counted, located and removed by
# that equality, and unique() keeps the first of equal elements.
class Tag {
    _name = ""

    function Set(n) {
        _name = n
    }

    function Name() {
        return _name
    }

    function __equals(other) {
        return _name == other._name
    }
}

class Plain {}

function Make(n) {
    t = Tag()
    t.Set(n)
    return t
}

a = Make("x")
b = Make("y")
c = Make("x")

list = [a, b, c]

assert(list.contains(Make("x")), "contains follows __equals")
assert(!list.contains(Make("z")), "contains rejects an unequal element")
assert(list.index(Make("y")) == 1, "index locates an equal element")
assert(list.count(Make("x")) == 2, "count counts equal elements")

list.remove(Make("x"))
assert(list.len == 2, "remove drops the first equal element")
assert(list[0].Name() == "y", "the remaining elements are the second and the third")
assert(!list.contains(Make("x")) || list.count(Make("x")) == 1, "one equal element is left")

# unique keeps the first occurrence of each equal group.
mixed = [Make("p"), 1, Make("q"), 1.0, Make("p"), "s", "s", Make("q")]
uniq = mixed.unique()
assert(uniq.len == 4, "unique keeps one element per equal group, got " + str(uniq.len))
assert(uniq[0].Name() == "p", "the first of an equal group is kept")
assert(uniq[1] == 1, "numeric equality still merges 1 and 1.0, keeping the first spelling")
assert(uniq[2].Name() == "q", "order follows first occurrence")
assert(uniq[3] == "s", "string duplicates are removed")

# A list without such elements keeps the hash-based path.
plain = [Plain(), 2, 2.0, "k", "k"]
p = Plain()
plain.append(p)
plain.append(p)
assert(plain.unique().len == 4, "instances without __equals merge only with themselves")

<: "PASS list methods with __equals"
