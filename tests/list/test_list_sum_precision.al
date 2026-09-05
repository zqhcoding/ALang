#!al
# list.sum() must accumulate ints exactly (int64, mirroring the global
# sum() intrinsic) — the old double accumulator silently lost precision
# once partial sums exceeded 2^53 and its final double->int cast was UB
# past 2^63. Heap-boxed int64 elements (|v| > 2^47) exercise the full
# range; mixed int/float lists fall back to the double accumulator with a
# single int conversion at the end.

# ── precision past 2^53 (each element is far above the double boundary) ──
big = [9007199254740993, 1, 2]      # 2^53 + 1: invisible to a double accumulator
s = big.sum()
assert(s == 9007199254740996)
<: "s(2^53+1+1+2) = " + str(s)

# ── the classic failure shape: sum([2^60, 1]) must not collapse to 2^60 ──
pair = [1152921504606846976, 1]
assert(pair.sum() == 1152921504606846977)

# ── heap-boxed negative / wraparound ────────────────────────────────────
neg = [-9223372036854775807, -1]    # -(2^63-1) + -1 == INT64_MIN exactly
assert(neg.sum() == -9223372036854775808)
wrap = [-9223372036854775808, -9223372036854775808]  # INT64_MIN + INT64_MIN wraps
assert(wrap.sum() == 0)
<: "neg wrap sum = " + str(wrap.sum())

# ── small ints stay exact ───────────────────────────────────────────────
assert([1, 2, 3, 4, 5].sum() == 15)
assert([].sum() == 0)

# ── mixed int/float: ints converted once at the end ─────────────────────
mix = [9007199254740993, 1.5]
assert(mix.sum() == 9007199254740994.5)

# ── global sum() intrinsic agrees ────────────────────────────────────────
assert(sum(big) == big.sum())
assert(sum([1152921504606846976, 1]) == 1152921504606846977)

<: "list.sum precision tests passed"
