#!al
# A1/A2: loop-body and for-in element bindings captured by nested functions.
# The exit clears must not release captured slots, and closures capture the
# binding that is in scope where the closure is created (the per-iteration
# element, not a shadowed parameter or an outer same-name binding).

# A1 (from the repro): a loop-body binding inside a nested function's own
# loop; the function's own body survives its loop's exit clears, and the
# caller's bindings survive the outer loop's iterations.
function Outer3() {
    a = 11
    b = 22
    c = 33
    d = 44
    e = 55
    n = 2
    innerResult = void
    while n > 0 {
        f = function() {
            acc = 0
            for j : [1, 2] {
                tmp = j
                acc += tmp
            }
            return acc
        }
        innerResult = f()
        n = n - 1
    }
    assert(innerResult == 3, "the nested function's own loop works across iterations")
    return e
}
assert(Outer3() == 55, "outer bindings survive the nested function loop")

# A2 form 1: a for-in element shadows a same-name parameter during the loop;
# closures created in the body capture the element, not the parameter.
function N4(scale) {
    fns = []
    for scale : [7, 8] {
        fns.append(function() { return scale })
    }
    assert(scale == 2, "the parameter keeps its pre-loop value")
    return fns
}
r1 = N4(2)
assert(r1[0]() == 7, "closure captures the first element value")
assert(r1[1]() == 8, "closure captures the second element value")

# A2 form 2: same-name nested loop elements; the inner closures capture the
# inner element, the outer closures the outer element.
function K() {
    fns = []
    for x : [1, 2] {
        fns.append(function() { return x })
        for x : [10, 20] {
            fns.append(function() { return x })
        }
    }
    return fns
}
r2 = K()
assert(r2.len == 6, "one outer closure plus two inner closures per round")
assert(r2[0]() == 1 && r2[3]() == 2, "outer closures capture the outer element")
assert(r2[1]() == 10 && r2[2]() == 20, "inner closures capture the inner element")
assert(r2[4]() == 10 && r2[5]() == 20, "second round inner closures capture their own values")

# A2 form 3: two sequential loops with the same element name; the second
# loop's closures capture the second loop's elements.
function N2() {
    fns = []
    for i : [1, 2] { }
    for i : [3, 4] {
        fns.append(function() { return i })
    }
    return fns
}
r3 = N2()
assert(r3[0]() == 3, "the second loop's element is an independent binding")
assert(r3[1]() == 4, "the second loop's element is an independent binding")

<: "PASS closure capture shadowed binding"
