#!al
# JIT/interpreter equivalence for bitwise and shift operators in hot loops
# (SPEC 4.3): &, |, ^, ~, <<, >> recorded through fused and stack forms must
# match the interpreter bit-for-bit, including the 1<<63 wrap and arithmetic
# right shift sign extension.

function BitLoop(iters) {
    acc = 0
    i = 0
    while i < iters {
        acc = acc | 1
        acc = acc & 7
        acc = acc ^ 2
        acc = acc << 1
        acc = acc >> 1
        i += 1
    }
    return acc
}

function ShiftWrapLoop(iters) {
    v = 1
    i = 0
    while i < iters {
        v = 1 << 63
        v = v >> 63
        i += 1
    }
    return v
}

function TildeLoop(iters) {
    v = 0
    i = 0
    while i < iters {
        v = ~i
        i += 1
    }
    return v
}

r1 = BitLoop(2000)
# f(acc) = ((acc|1)&7)^2 oscillates 0 -> 3 -> 1 -> 3 -> ...; the <<1>>1 pair
# is the identity for these magnitudes. Even iteration count lands on 1,
# odd on 3.
assert(r1 == 1, "BitLoop even-iteration fixed point, got " + str(r1))
r1b = BitLoop(2001)
assert(r1b == 3, "BitLoop odd-iteration value, got " + str(r1b))
r2 = ShiftWrapLoop(2000)
assert(r2 == -1, "1<<63 >> 63 must be -1, got " + str(r2))
r3 = TildeLoop(2000)
assert(r3 == ~1999, "tilde loop must end at ~1999, got " + str(r3))

# single-shot edge agreement (both modes)
assert((6 & 3) == 2 && (6 | 3) == 7 && (6 ^ 3) == 5)
assert((1 << 63) == -9223372036854775808)
assert((-4 >> 1) == -2)
assert(~255 == -256)

<: "jit-equiv-bitops OK"
