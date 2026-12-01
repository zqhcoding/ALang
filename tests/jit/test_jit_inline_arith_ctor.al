#!al
# Guard: JIT inline-method arithmetic and traced constructor argument
# binding must match the interpreter.
# 1. A method body whose int + / - / * are specialized or fused by the
#    compiler (BinaryAddInt/SubInt/MulInt, fused BinaryAddReturn) gets
#    inlined into the trace; the fused lowering mapped every non-add/sub/mul
#    name to IR_DIV - an inlined callee computed a*b as a division. The long
#    loop forces the trace to compile and execute, so a JIT-vs-interpreter
#    mismatch fails the assert; the .expected patterns (ADD_INT/MUL_INT/
#    SUB_INT) prove the inline path actually compiled.
# 2. A constructor called with arguments inside a hot loop: the traced
#    NewObject used to hand the runtime helper a null argv so every field
#    bound the class default instead of the supplied value. The trace now
#    spills the initializers (the .expected NEW_OBJECT pattern proves the
#    traced constructor compiled; the numeric assert proves the argv
#    binding matches the interpreter's initArgs binding).
class Point {
    x = 0
    y = 0

    function Sum() {
        return self.x + self.y
    }
    function Scale(k) {
        return self.x * k + self.y
    }
    function Shift(a, b) {
        return self.x + a - b
    }
}

function workInline(p) {
    total = 0
    i = 0
    while i < 3000 {
        total = total + p.Scale(3)
        total = p.Shift(2, 1) + total
        i += 1
    }
    return total
}

p0 = Point(10, 20)
r = workInline(p0)
# Interpreter reference for the same computation:
ref = 0
i = 0
while i < 3000 {
    ref = ref + p0.Scale(3)
    ref = p0.Shift(2, 1) + ref
    i += 1
}
assert(r == ref, %"inline arithmetic mismatch: jit={r} interpreter={ref}")

function workCtor(n) {
    acc = 0
    i = 0
    while i < 2000 {
        q = Point(i, i + 1)
        acc = acc + q.Sum()
        i += 1
    }
    return acc
}
rc = workCtor(2000)
refc = 0
i = 0
while i < 2000 {
    q = Point(i, i + 1)
    refc = refc + q.Sum()
    i += 1
}
assert(rc == refc, %"traced ctor args mismatch: jit={rc} interpreter={refc}")

# Defaults still apply when the constructor is called with no arguments
# inside a trace (the argv carries the pushed class-default literals).
function workDefault(n) {
    acc = 0
    i = 0
    while i < 1000 {
        d = Point()
        acc = acc + d.Sum()
        i += 1
    }
    return acc
}
rd = workDefault(1000)
assert(rd == 0, %"default ctor mismatch: jit={rd}")

<: "PASS: jit inline arithmetic and ctor args match interpreter"
