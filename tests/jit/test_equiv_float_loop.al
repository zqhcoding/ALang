#!al
# JIT correctness: float loop. Existing jit tests only cover int locals;
# this exercises float type specialization (IR_ADD_FLOAT), float guards,
# and compares JIT-on vs JIT-off results exactly.

n = 2000 : int
sum = 0.0
i = 0 : int
while i < n {
    sum = sum + 0.5
    i = i + 1
}
assert(sum == 1000.0)
assert(sum == 2000 * 0.5)
<: sum