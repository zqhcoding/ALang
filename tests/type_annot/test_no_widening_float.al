#!al
# Guard: annotation validation does NO numeric widening —
# strictly bidirectional. An int literal cannot initialize a float
# annotation (use 5.0); pinned here as the current, documented behavior.
x : float = 5
<: "unreachable"
