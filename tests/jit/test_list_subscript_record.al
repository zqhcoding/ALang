#!al
# List-subscript recording unlock: the compiled int/float load paths carry
# bounds (element address vs the vector end pointer) and element-type
# (NaN-box tag) guards, so an IR_PTR list entity records safely. Each
# scenario drives the record -> compile -> side-exit chain: steady int and
# float lists execute the compiled loads, a float->int flip and an
# int->object flip fire the type guard and resume in the interpreter, and a
# shrink fires the bounds guard into the interpreter's IndexError semantics.
class FlipBox {
    arr = [1.5, 2.5]
    function FlipToInt(n) {
        if n == 3000 { self.arr[1] = 7 }
    }
    function FlipToObj(n) {
        if n == 3000 { self.arr[1] = "s" }
    }
    function Shrink(n) {
        if n == 3000 { self.arr.pop() }
    }
    function Get() { return self.arr }
}

function SteadyInt() {
    lst = [1, 2]
    s = 0
    i = 0
    while i < 60000 {
        s = s + lst[0] + lst[1]
        i += 1
    }
    return s
}

function SteadyFloat() {
    lst = [1.5, 2.5]
    s = 0.0
    i = 0
    while i < 60000 {
        s = s + lst[0] + lst[1]
        i += 1
    }
    return s
}

function FlipToInt() {
    ab = FlipBox()
    lst = ab.Get()
    s = 0.0
    i = 0
    while i < 60000 {
        ab.FlipToInt(i)
        s = s + lst[1]
        i += 1
    }
    return s
}

function FlipToObj() {
    ab = FlipBox()
    lst = ab.Get()
    hits = 0
    i = 0
    while i < 60000 {
        ab.FlipToObj(i)
        v = lst[1]
        if v == "s" {
            hits += 1
        }
        i += 1
    }
    return hits
}

function Shrink() {
    ab = FlipBox()
    lst = ab.Get()
    sum = 0.0
    errs = 0
    i = 0
    while i < 60000 {
        ab.Shrink(i)
        try {
            sum = sum + lst[1]
        } catch e {
            errs += 1
        }
        i += 1
    }
    return [sum, errs]
}

r1 = SteadyInt()
assert(r1 == 180000, %"steady int list sum wrong: {r1}")
r2 = SteadyFloat()
assert(r2 == 240000.0, %"steady float list sum wrong: {r2}")
r3 = FlipToInt()
assert(r3 == 406500.0, %"float->int flip sum wrong: {r3}")
r4 = FlipToObj()
assert(r4 == 57000, %"int->object flip hits wrong: {r4}")
r5 = Shrink()
assert(r5[0] == 7500.0, %"shrink sum wrong: {r5[0]}")
assert(r5[1] == 57000, %"shrink error count wrong: {r5[1]}")
<: "list subscript record test passed"
