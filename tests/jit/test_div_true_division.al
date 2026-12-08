#!al
# JIT: '/' is true division everywhere - hot loops over divided locals
# (fused DivLocalFloat since strict annotations, stack BinaryDiv) must match
# the interpreter bit-for-bit. The divided locals carry float annotations:
# strict annotation checking rejects an int-annotated local receiving the
# float result of a true division.
#
# Regressions covered:
# - The fused interpreter handler (InstDivLocalInt/Float) stored the float
#   result of the first division into the local, then the second iteration
#   called GetInt() on a float slot and compounded NaN-boxed raw-bit garbage
#   (1000000/3 eight times printed -41313838269639).
# - The recorder shaped fused divs as IR_DIV_INT with an IR_FLOAT result type;
#   the compiler allocated the result in a GP register while the store read it
#   from the FP register map -> abort() at trace compile time.
# - Stack BinaryDiv int/int recorded IR_DIV_INT and compiled to raw sdiv, so a
#   traced loop computed the integer quotient (428) where the interpreter
#   produces the true quotient (428.42857142857144).

function DivLocal(iters) {
    x : float = 1000000.0
    i = 0
    while i < iters {
        x = x / 3
        i += 1
    }
    return x
}

function StackDiv(iters) {
    total = 0
    i = 0
    n = 7
    while i < iters {
        total = i / n
        i += 1
    }
    return total
}

# Fused DivLocalInt: 8 iterations stay in double range; 2000 iterations
# underflow to exactly 0.0 (both modes must agree).
assert(DivLocal(8) == 152.41579027587258)
assert(DivLocal(2000) == 0)

# Stack BinaryDiv int/int must produce the interpreter's true quotient.
assert(StackDiv(3000) == 428.42857142857144)

# Module-level fused shape (module frames are not traced, but the fused
# interpreter handler must stay correct).
mx : float = 1000000.0
j = 0
while j < 8 {
    mx = mx / 3
    j += 1
}
assert(mx == 152.41579027587258)

<: "div true-division tests passed"
