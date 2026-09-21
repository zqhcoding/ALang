# Second base for the layout-divergence coverage: C(B, A) orders B's
# attributes before A's, so the child's flat attribute layout differs from
# A's own (this.y must still resolve through the flat-index remap).

class B {
    m = 3
    n = 4
}
