#!al
# JIT: traced-loop int stores whose result exceeds the inline Int47 range
# must commit the heap-boxed value (kTagInt64Box) before the side exit
# resumes the interpreter. The store-overflow side exit's resume pc is the
# instruction AFTER the store, so a missing/broken commit silently drops the
# update (pre-fix behavior) and a fast-path-only pack silently truncates to
# 48 bits.
#
# Test design: every local read inside the traced loop must be inline
# (kTagInt) at trace entry (the prologue GUARD_TYPE requires exact 0xFFFC),
# so each loop overflows and then RESETS the target local. The `hits`
# counter observes the committed value through the interpreter after each
# side exit:
#   - commit correct (boxed 3e14 / 2e14): compare vs th succeeds -> hits == N
#   - commit lost (pre-fix bug): stale inline value < th -> hits == 0
#   - commit truncated to 48 bits: 3e14 & (2^48-1) ~= 1.1e14 < th -> hits == 0
#
# Loop bodies stay > kHotThreshold (1000 back-jumps) so traces form; every
# traced store overflows immediately, exercising the commit trampoline.

th = 140000000000000 : int  # ~2^47: values above this are heap-boxed

# ── Loop A: fused mul-store overflow (Inst_ArithMulLocal + store) ──
v = 100000000000000 : int  # 1e14, inline
hits = 0 : int
n = 0 : int
while n < 3500 {
    v = v * 3              # 3e14 > 2^47 -> store overflow -> boxed commit
    if v > th {
        hits = hits + 1
    }
    v = 100000000000000    # reset inline so the next trace entry passes
    n = n + 1
}
assert(hits == 3500)
assert(v == 100000000000000)

# ── Loop B: plain non-fused store overflow (BinaryAdd + Inst_StoreLocal) ──
v2 = 100000000000000 : int
hits2 = 0 : int
th2 = 140000000000000 : int
m = 0 : int
while m < 3500 {
    w = v2 + v2            # 2e14 > 2^47 -> plain store overflow -> boxed commit
    if w > th2 {
        hits2 = hits2 + 1
    }
    w = 0                  # reset inline
    m = m + 1
}
assert(hits2 == 3500)

# ── Loop C: Int47 boundary crossing via fused add (2^47-1 -> 2^47) ──
x = 140737488355327 : int  # 2^47 - 1, the last inline value
xhits = 0 : int
xth = 140737488355327 : int
k = 0 : int
while k < 3500 {
    x = x + 1              # 2^47 -> first store overflow right at the boundary
    if x > xth {
        xhits = xhits + 1
    }
    x = 140737488355327    # reset inline
    k = k + 1
}
assert(xhits == 3500)
assert(x == 140737488355327)

<: "store-overflow commit tests passed"
