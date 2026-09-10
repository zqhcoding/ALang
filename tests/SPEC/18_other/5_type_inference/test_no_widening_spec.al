#!al
# §18.5 (stage-4 ruling A): annotation validation does NO numeric
# widening, bidirectionally strict. Pinned via the compile error.
x : float = 5
<: "unreachable"
