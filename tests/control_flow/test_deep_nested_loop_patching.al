#!al
# Positive pins: break/continue patching through deeply nested loops and
# conditionals -- each control statement targets its own innermost loop.
# Layered: while > for > while > for > while, with break/continue at
# different depths plus flag-based multi-level exits.

log = []

# 5-level nesting: break at the innermost only exits that loop
count5 = 0
i1 = 0
while (i1 < 2) {
    i1 += 1
    for a : [1, 2, 3] {
        i2 = 0
        while (i2 < 2) {
            i2 += 1
            for b : [10, 20, 30] {
                count5 += 1
                if (b == 20) {
                    break
                }
                if (b == 30) {
                    assert(false, "break at b==20 must skip b==30")
                }
            }
        }
    }
}
# per (i1, a, i2) combination the innermost loop visits b=10 and b=20, then
# break: 2 visits x (2 x 3 x 2) combos = 24
assert(count5 == 2 * 3 * 2 * 2, "5-level break count, got " + str(count5))

# continue at depth 3 inside depth-1 for
total = 0
for x : [1, 2, 3] {
    j = 0
    while (j < 3) {
        j += 1
        if (j == 2) {
            continue
        }
        if (x == 2 && j == 3) {
            break
        }
        total += x * j
    }
}
# x=1: j=1,3 -> 1+3 ; x=2: j=1 then break at j=3 -> 2 ; x=3: j=1,3 -> 3+9
assert(total == 18, "layered continue/break total, got " + str(total))

# flag-based multi-level exit from 4-deep nesting
found = false
i1 = 0
while (i1 < 5 && !found) {
    i1 += 1
    for a : [1, 2, 3] {
        if (a == 2 && i1 == 3) {
            found = true
            break
        }
        for b : [1] {
            if (found) {
                break
            }
        }
    }
}
assert(found, "flag-based exit reached")
assert(i1 == 3, "exit happened at i1==3, got " + str(i1))

# return from inside 4-deep nesting unwinds everything
function DeepFind(target) {
    for a : [1, 2, 3] {
        i = 0
        while (i < 10) {
            i += 1
            for b : [5, 6, 7] {
                if (a * 100 + i * 10 + b == target) {
                    return "found:" + str(target)
                }
            }
        }
    }
    return "none"
}
assert(DeepFind(126) == "found:126", "return from 3-deep nesting")
assert(DeepFind(999999) == "none", "fall-through after full search")

<: "PASS: deep nested loop patching"
