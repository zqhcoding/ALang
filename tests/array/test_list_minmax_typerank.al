#!al
# RED guard: list.min()/max() cross-type ordering must match sort().
# SPEC 8.7 documents the sort ordering rule "int < float < string < bool";
# min/max on the same list must agree with that rule. The current
# implementation compares raw SlotType tag order (bool < int < float < str),
# so min() returns a bool and max() returns a string on mixed lists.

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

lst = [3, 1.5, "b", true, "a", 2]
srt = [3, 1.5, "b", true, "a", 2]
srt.sort()
assert(ListEq(srt, [2, 3, 1.5, "a", "b", true]), "sort rule int<float<string<bool")

# min must be the smallest element under the same rank: first int, 2.
assert(lst.min() == 2, "min of mixed list must be int 2, got " + str(lst.min()))
# max must be the bool under the same rank.
assert(lst.max() == true, "max of mixed list must be true, got " + str(lst.max()))

# Same-type min/max stay correct.
assert([4, 2, 9].min() == 2)
assert([4, 2, 9].max() == 9)
assert(["b", "a"].min() == "a")
assert([true, false].min() == false)

<: "list-minmax-typerank OK"
