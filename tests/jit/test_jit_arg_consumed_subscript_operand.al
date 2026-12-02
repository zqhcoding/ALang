#!al
# Guard: a consumed subscript operand must not be reused as a call argument.
# The list-subscript lowering consumes (overwrites) the entity/index operand
# registers; the operandA/B reuse check covered those uses, but call
# arguments travel in argRefs, which the check never saw. A callee then
# received a list-data pointer-scale integer where the caller passed the
# entity - the array below arrives as garbage instead of itself.
# Note exceeds the inline size limit so the call records as a fallback
# runtime call and the argument travels only through argRefs.
class Holder {
    seen = 0
    function Note(a) {
        seen = a
        p1 = 1
        p2 = 2
        p3 = 3
        p4 = 4
        p5 = 5
        p6 = 6
        p7 = 7
        return p7
    }
}

function work(arr, h) {
    i = 0
    rsum = 0
    while i < 3000 {
        r = arr[i % 4]
        rsum = rsum + r
        h.Note(arr)
        i += 1
    }
    return rsum
}

arr = [10, 20.5, 30, 40]
h = Holder()
rsum = work(arr, h)
assert(rsum == 75375, %"subscript sum {rsum}, want 75375")
assert(type(h.seen).name == "list", %"Note saw {type(h.seen).name}, want list")
assert(h.seen.len == 4, %"seen array length {h.seen.len}, want 4")

<: "PASS: jit call args never carry consumed subscript operands"
