#!al
# Guard: a loop-carried local used as BOTH the list subscript index and the
# operand of a later statement must keep its value across compiled
# list-subscript loads. The float subscript load chain currently reuses the
# index IR register to hold the computed element address, so the following
# idx = idx + 1 reads register garbage and stores an address-shaped value
# back into the frame slot; the trace then indexes with that value and the
# interpreter observes an IndexError with a pointer-magnitude index while
# -j=disable completes. The contract pinned here: JIT output equals the
# interpreter reference exactly.
function Build(n) {
    r = [0.5]
    i = 1
    while i < n {
        r.append(i + 0.5)
        i = i + 1
    }
    return r
}
function Sum(lst) {
    s = 0.0
    idx = 3
    i = 0
    while i < 1040 {
        s = s + lst[idx]
        idx = idx + 1
        i = i + 1
    }
    return s
}
lst = Build(1100)
got = Sum(lst)
# sum(k + 0.5 for k in 3..1042) = 543920.0
assert(got == 543920.0, %"subscript-index reuse poisoned the index local: got {got}, want 543920.0")
assert(lst[3] == 3.5, %"list entity itself must survive compiled loads: got {lst[3]}")
<: "PASS subscript index reuse guard\n"
