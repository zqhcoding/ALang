#!al
# SPEC 5.2.2 + 6.7: an extern-declared element name without a local slot
# routes every iteration to the outer binding (generic, range, and reversed
# iterators), and the outer variable keeps the last iterated value.
total = 0
last = 0

function AccumGeneric() {
    extern total
    for total : [1, 2, 3, 4] {
        assert(total >= 1 && total <= 4, "element visible via extern in body")
    }
    return total
}
assert(AccumGeneric() == 4, "generic path routes extern element")
assert(total == 4, "outer keeps last iterated value")

function AccumRange() {
    extern total
    total = 0
    for total : range(4) {
        total = total * 10 + total
    }
    return total
}
assert(AccumRange() > 0, "range path routes extern element")
assert(total == AccumRange(), "outer tracks the last routed value")

# body writes also route outward (head re-overwrites with the next element)
log = ""
function Join() {
    extern log
    for log : ["a", "b"] {
        log = log + "!"
    }
    return log
}
assert(Join() == "b!", "head overwrites outer each iteration; body write routes outward")

# without extern the A4 reuse behavior is untouched
function A4() {
    x = "pre"
    for x : [7, 8, 9] {}
    return x
}
assert(A4() == 9, "no-extern element still reuses the local binding")

<: "PASS: for-in extern element routing"
